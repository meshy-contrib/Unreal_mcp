// A sample extension that makes a 3D model from text with the Meshy API (https://docs.meshy.ai). start_model creates a
// task and answers with its id; fetch_model asks once how it is doing and, when it has succeeded, saves the GLB under
// Saved/Imports/Meshy for asset.import. Neither call waits for the generation, and both answer from the HTTP callback,
// so the game thread is never blocked. The key is the editor's MESHY_API_KEY environment variable, sent only to
// api.meshy.ai.

#include "IEngineWireCapabilityProvider.h"
#include "Dom/JsonObject.h"
#include "Features/IModularFeatures.h"
#include "HAL/PlatformMisc.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
const TCHAR* const MeshyRecords = TEXT(R"json([{"record":{
  "id":"ext_enginewiremeshy.start_model",
  "aliases":[],
  "legacyIds":[{"tool":"ext_enginewiremeshy","action":"start_model"}],
  "discovery":{"domain":"extension","family":"meshy","intent":"asset.compile","topics":["meshy","text to 3d","generate 3d model"],
    "summary":"Start a Meshy text-to-3D task from a prompt. It spends Meshy credits and answers with a taskId for fetch_model.",
    "whenToUse":["A new 3D model has to be generated from a description."],
    "whenNotToUse":["The model file is already in the project (use asset.import)."]},
  "schemas":{
    "input":{"$schema":"https://json-schema.org/draft/2020-12/schema","type":"object","properties":{
      "prompt":{"type":"string","maxLength":800,"description":"What to generate."},
      "shouldTexture":{"type":"boolean","default":true,"description":"false makes the untextured mesh only, which costs fewer credits."}},
      "required":["prompt"],"additionalProperties":false},
    "output":{"$schema":"https://json-schema.org/draft/2020-12/schema","type":"object","properties":{"success":{"type":"boolean"},"message":{"type":"string"},
      "taskId":{"type":"string","description":"The Meshy task to pass to fetch_model."}},"required":["success"],"additionalProperties":false}},
  "examples":[{"title":"Generate a crate","input":{"action":"start_model","prompt":"a low wooden supply crate"},"output":{"success":true,"message":"Meshy task started.","taskId":"018f3c1e-7b2a-7c3d-9e4f-5a6b7c8d9e0f"}}],
  "availability":{"requiredPlugins":[],"editorStates":["edit","pie","simulate"]},
  "behavior":{"effect":"write","idempotency":"non-idempotent","longRunning":false,"safeToRetry":false},
  "policy":{"requiredScope":"write","consent":"explicit","dataAccess":"none"},
  "cost":{"latency":"interactive","resources":"low"},
  "routing":{"parentTool":"ext_enginewiremeshy","dispatchAction":"start_model"},
  "hashes":{"algorithm":"sha256","schema":"sample","content":"sample"}
}},{"record":{
  "id":"ext_enginewiremeshy.fetch_model",
  "aliases":[],
  "legacyIds":[{"tool":"ext_enginewiremeshy","action":"fetch_model"}],
  "discovery":{"domain":"extension","family":"meshy","intent":"job.poll","topics":["meshy","text to 3d","download glb"],
    "summary":"Check a Meshy task once; when it has succeeded, download its GLB into Saved/Imports/Meshy and answer with the sourcePath for asset.import.",
    "whenToUse":["After start_model, again after retryAfterSeconds until the answer holds a sourcePath."],
    "whenNotToUse":["No task has been started."]},
  "schemas":{
    "input":{"$schema":"https://json-schema.org/draft/2020-12/schema","type":"object","properties":{
      "taskId":{"type":"string","maxLength":36,"description":"The taskId start_model answered with."}},
      "required":["taskId"],"additionalProperties":false},
    "output":{"$schema":"https://json-schema.org/draft/2020-12/schema","type":"object","properties":{"success":{"type":"boolean"},"message":{"type":"string"},
      "taskId":{"type":"string","description":"The Meshy task."},"status":{"type":"string","description":"PENDING, IN_PROGRESS, SUCCEEDED, FAILED or CANCELED."},
      "progress":{"type":"number","description":"Percent done."},"retryAfterSeconds":{"type":"number","description":"Unfinished tasks: how long to wait before the next call."},
      "consumedCredits":{"type":"number","description":"Credits the finished task cost."},
      "sourcePath":{"type":"string","description":"The downloaded GLB, relative to the project."}},"required":["success"],"additionalProperties":false}},
  "examples":[{"title":"Fetch a finished model","input":{"action":"fetch_model","taskId":"018f3c1e-7b2a-7c3d-9e4f-5a6b7c8d9e0f"},"output":{"success":true,"message":"Model downloaded. Import it with asset.import.","taskId":"018f3c1e-7b2a-7c3d-9e4f-5a6b7c8d9e0f","status":"SUCCEEDED","progress":100,"consumedCredits":30,"sourcePath":"Saved/Imports/Meshy/018f3c1e-7b2a-7c3d-9e4f-5a6b7c8d9e0f.glb"}}],
  "availability":{"requiredPlugins":[],"editorStates":["edit","pie","simulate"]},
  "behavior":{"effect":"write","idempotency":"idempotent","longRunning":false,"safeToRetry":true},
  "policy":{"requiredScope":"write","consent":"none","dataAccess":"project-write"},
  "cost":{"latency":"interactive","resources":"low"},
  "routing":{"parentTool":"ext_enginewiremeshy","dispatchAction":"fetch_model"},
  "hashes":{"algorithm":"sha256","schema":"sample","content":"sample"}
}}])json");

using FAnswer = decltype(FMcpExtensionCall::Answer);
using FHttpRef = TSharedRef<IHttpRequest, ESPMode::ThreadSafe>;

const TCHAR* const ApiBase = TEXT("https://api.meshy.ai/openapi/v2");
const TCHAR* const UserAgent = TEXT("Unreal_mcp/1.0");

void Fail(const FAnswer& Answer, const TCHAR* Code, const FString& Message)
{
    Answer(false, Message, nullptr, Code);
}

FHttpRef NewRequest(const FString& Verb, const FString& Url)
{
    const FHttpRef Request = FHttpModule::Get().CreateRequest();
    Request->SetVerb(Verb);
    Request->SetURL(Url);
    Request->SetHeader(TEXT("User-Agent"), UserAgent);
    // Below the 300 s a tool call waits by default, so a stalled transfer is answered here.
    Request->SetTimeout(240.0f);
    return Request;
}

// The reply's JSON object, else null after answering with what went wrong.
TSharedPtr<FJsonObject> ReadReply(const FAnswer& Answer, const FHttpResponsePtr& Response, bool bConnected)
{
    if (!bConnected || !Response.IsValid())
    {
        Fail(Answer, TEXT("MESHY_REQUEST_FAILED"), TEXT("Could not reach api.meshy.ai."));
        return nullptr;
    }
    TSharedPtr<FJsonObject> Json;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Json);
    const int32 Status = Response->GetResponseCode();
    if (Status < 200 || Status >= 300 || !Json.IsValid())
    {
        FString Detail;
        if (Json.IsValid())
        {
            Json->TryGetStringField(TEXT("message"), Detail);
        }
        const FString RetryAfter = Response->GetHeader(TEXT("Retry-After"));
        Fail(Answer, TEXT("MESHY_REQUEST_FAILED"), FString::Printf(TEXT("Meshy answered HTTP %d. %s%s"), Status, *Detail,
            RetryAfter.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" Retry after %s s."), *RetryAfter)));
        return nullptr;
    }
    return Json;
}

void StartModel(const FString& Key, const FString& Prompt, bool bShouldTexture, const FAnswer& Answer)
{
    // One call makes the textured model; a textured request has to name its texture_model.
    const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("prompt"), Prompt);
    Body->SetStringField(TEXT("ai_model"), TEXT("latest"));
    if (bShouldTexture)
    {
        Body->SetStringField(TEXT("texture_model"), TEXT("meshy-7"));
    }
    else
    {
        Body->SetBoolField(TEXT("should_texture"), false);
    }
    Body->SetArrayField(TEXT("target_formats"), {MakeShared<FJsonValueString>(TEXT("glb"))});
    FString Content;
    FJsonSerializer::Serialize(Body, TJsonWriterFactory<>::Create(&Content));

    const FHttpRef Request = NewRequest(TEXT("POST"), FString::Printf(TEXT("%s/text-to-3d"), ApiBase));
    Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Key);
    Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
    Request->SetContentAsString(Content);
    Request->OnProcessRequestComplete().BindLambda([Answer](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
    {
        const TSharedPtr<FJsonObject> Json = ReadReply(Answer, Response, bConnected);
        if (!Json.IsValid())
        {
            return;
        }
        FString TaskId;
        if (!Json->TryGetStringField(TEXT("id"), TaskId))
        {
            Fail(Answer, TEXT("MESHY_REQUEST_FAILED"), TEXT("Meshy's reply holds no task id."));
            return;
        }
        const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
        Data->SetStringField(TEXT("taskId"), TaskId);
        Answer(true, TEXT("Meshy task started. Call fetch_model with this taskId."), Data, FString());
    });
    Request->ProcessRequest();
}

void DownloadModel(const FString& Url, const FString& TaskId, const TSharedPtr<FJsonObject>& Data, const FAnswer& Answer)
{
    // A signed asset URL: it takes no key.
    const FHttpRef Request = NewRequest(TEXT("GET"), Url);
    Request->OnProcessRequestComplete().BindLambda([Answer, TaskId, Data](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
    {
        if (!bConnected || !Response.IsValid() || Response->GetResponseCode() != 200)
        {
            Fail(Answer, TEXT("MESHY_REQUEST_FAILED"), TEXT("The model could not be downloaded. Call fetch_model again."));
            return;
        }
        const FString File = TEXT("Imports/Meshy/") + TaskId + TEXT(".glb");
        if (!FFileHelper::SaveArrayToFile(Response->GetContent(), *(FPaths::ProjectSavedDir() / File)))
        {
            Fail(Answer, TEXT("WRITE_FAILED"), TEXT("The model could not be written under the project's Saved folder."));
            return;
        }
        Data->SetStringField(TEXT("sourcePath"), TEXT("Saved/") + File);
        Answer(true, TEXT("Model downloaded. Import it with asset.import."), Data, FString());
    });
    Request->ProcessRequest();
}

void FetchModel(const FString& Key, const FString& TaskId, const FAnswer& Answer)
{
    const FHttpRef Request = NewRequest(TEXT("GET"), FString::Printf(TEXT("%s/tasks/%s"), ApiBase, *TaskId));
    Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Key);
    Request->OnProcessRequestComplete().BindLambda([Answer, TaskId](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
    {
        const TSharedPtr<FJsonObject> Task = ReadReply(Answer, Response, bConnected);
        if (!Task.IsValid())
        {
            return;
        }
        FString Status;
        Task->TryGetStringField(TEXT("status"), Status);
        const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
        Data->SetStringField(TEXT("taskId"), TaskId);
        Data->SetStringField(TEXT("status"), Status);
        double Number = 0;
        if (Task->TryGetNumberField(TEXT("progress"), Number))
        {
            Data->SetNumberField(TEXT("progress"), Number);
        }
        if (Status == TEXT("PENDING") || Status == TEXT("IN_PROGRESS"))
        {
            const int32 Wait = FCString::Atoi(*Response->GetHeader(TEXT("Retry-After")));
            Data->SetNumberField(TEXT("retryAfterSeconds"), Wait > 0 ? Wait : 5);
            Answer(true, TEXT("The model is not ready yet. Call fetch_model again."), Data, FString());
            return;
        }
        if (Status != TEXT("SUCCEEDED"))
        {
            FString Reason;
            const TSharedPtr<FJsonObject>* Error = nullptr;
            if (Task->TryGetObjectField(TEXT("task_error"), Error))
            {
                (*Error)->TryGetStringField(TEXT("message"), Reason);
            }
            Answer(false, FString::Printf(TEXT("The Meshy task ended as %s. %s"), *Status, *Reason), Data, TEXT("MESHY_TASK_FAILED"));
            return;
        }
        if (Task->TryGetNumberField(TEXT("consumed_credits"), Number))
        {
            Data->SetNumberField(TEXT("consumedCredits"), Number);
        }
        const TSharedPtr<FJsonObject>* Output = nullptr;
        const TSharedPtr<FJsonObject>* Urls = nullptr;
        FString Url;
        if (!Task->TryGetObjectField(TEXT("output"), Output) || !(*Output)->TryGetObjectField(TEXT("model_urls"), Urls) ||
            !(*Urls)->TryGetStringField(TEXT("glb"), Url))
        {
            Fail(Answer, TEXT("MESHY_REQUEST_FAILED"), TEXT("The finished task holds no GLB."));
            return;
        }
        DownloadModel(Url, TaskId, Data, Answer);
    });
    Request->ProcessRequest();
}

class FMeshyProvider final : public IEngineWireCapabilityProvider
{
public:
    virtual FName ProviderName() const override { return TEXT("EngineWireMeshy"); }
    virtual int32 ApiVersion() const override { return CurrentApiVersion; }
    virtual FString RecordsJson() const override { return MeshyRecords; }

    virtual void Execute(const FMcpExtensionCall& Call) override
    {
        const FString Key = FPlatformMisc::GetEnvironmentVariable(TEXT("MESHY_API_KEY"));
        if (Key.IsEmpty())
        {
            Fail(Call.Answer, TEXT("MESHY_API_KEY_MISSING"),
                TEXT("Set the MESHY_API_KEY environment variable (https://www.meshy.ai/settings/api) and restart the editor."));
            return;
        }
        if (Call.Action == TEXT("start_model"))
        {
            FString Prompt;
            bool bShouldTexture = true;
            if (Call.Params.IsValid())
            {
                Call.Params->TryGetStringField(TEXT("prompt"), Prompt);
                Call.Params->TryGetBoolField(TEXT("shouldTexture"), bShouldTexture);
            }
            if (Prompt.TrimStartAndEnd().IsEmpty())
            {
                Fail(Call.Answer, TEXT("INVALID_ARGUMENT"), TEXT("prompt is empty."));
                return;
            }
            StartModel(Key, Prompt, bShouldTexture, Call.Answer);
            return;
        }
        FString TaskId;
        if (Call.Params.IsValid())
        {
            Call.Params->TryGetStringField(TEXT("taskId"), TaskId);
        }
        // The id goes into a URL and a file name, so nothing but a UUID is taken.
        FGuid Guid;
        if (!FGuid::ParseExact(TaskId, EGuidFormats::DigitsWithHyphens, Guid))
        {
            Fail(Call.Answer, TEXT("INVALID_ARGUMENT"), TEXT("taskId is not a Meshy task id."));
            return;
        }
        FetchModel(Key, TaskId, Call.Answer);
    }
};

class FEngineWireMeshyModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        IModularFeatures::Get().RegisterModularFeature(IEngineWireCapabilityProvider::FeatureName(), &Provider);
    }
    virtual void ShutdownModule() override
    {
        IModularFeatures::Get().UnregisterModularFeature(IEngineWireCapabilityProvider::FeatureName(), &Provider);
    }

private:
    FMeshyProvider Provider;
};
} // namespace

IMPLEMENT_MODULE(FEngineWireMeshyModule, EngineWireMeshy)
