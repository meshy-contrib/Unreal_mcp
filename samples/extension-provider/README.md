# Sample: a plugin that adds a capability to EngineWire

`EngineWireSample/` is a complete editor plugin that adds one capability, `ext_enginewiresample.echo`, to EngineWire's
`unreal` tool through `IEngineWireCapabilityProvider` (see [Extending the EngineWire plugin](../../docs/editor-plugin-extension.md#capabilities-from-another-plugin)).

To try it:

1. Copy `EngineWireSample/` into your project's `Plugins/` folder beside `EngineWire/` and build the project.
2. In Project Settings > EngineWire > Trusted Extension Providers, add `EngineWireSample`, then restart the editor.
3. Check `manage_tools list_extensions` for the provider, then describe `ext_enginewiresample.echo`. Send these arguments to the `unreal` tool:

```json
{
  "operation": "execute",
  "capability": "ext_enginewiresample.echo",
  "params": { "text": "hello" }
}
```

The sample returns `Echoed 5 character(s).`, the text and its length. The input is required and limited to 200 characters.

Without step 2 the provider is listed as not trusted and adds nothing.

## Meshy: generate a model from text

`EngineWireMeshy/` is a second sample that calls a web service: the [Meshy API](https://docs.meshy.ai) makes a 3D model
from a prompt with your own API key. Meshy charges credits for each task.

1. Copy `EngineWireMeshy/` into your project's `Plugins/` folder beside `EngineWire/` and build the project.
2. Set the `MESHY_API_KEY` environment variable to a key from [meshy.ai/settings/api](https://www.meshy.ai/settings/api) before starting the editor. The key is read from there only; no call takes it as a parameter.
3. In Project Settings > EngineWire > Trusted Extension Providers, add `EngineWireMeshy`, then restart the editor.

Three calls of the `unreal` tool take a prompt to an asset:

| Capability | Params | Answer |
| --- | --- | --- |
| `ext_enginewiremeshy.start_model` | `prompt`; `shouldTexture` (default true) | `taskId`. Spends credits, so it needs consent |
| `ext_enginewiremeshy.fetch_model` | `taskId` | `status` and `retryAfterSeconds` while the task runs, then `sourcePath` of the GLB saved in `Saved/Imports/Meshy/` |
| `asset.import` | `sourcePath`, `destinationPath` | the imported asset |

The model is generated with `ai_model: "latest"`, and textured with `texture_model: "meshy-7"`.
