// The Meshy sample extension (samples/extension-provider/EngineWireMeshy) is built by nobody but its user, so this
// holds its records to the published shape, and its source to what it sends and where the key comes from.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';
import { z } from 'zod';

import { validateAgainstCapabilitySchema } from '../support/schema-validate.js';

const FILE = join('samples', 'extension-provider', 'EngineWireMeshy', 'Source', 'EngineWireMeshy', 'Private', 'EngineWireMeshyModule.cpp');
const source = readFileSync(FILE, 'utf8').replace(/\r\n/gu, '\n');

interface SampleRecord {
  id: string;
  behavior: { effect: string; safeToRetry: boolean };
  policy: { requiredScope: string; consent: string };
  schemas: { input: { properties: Record<string, unknown> }; output: unknown };
  examples: { input: Record<string, unknown>; output: unknown }[];
  routing: { parentTool: string; dispatchAction: string };
}

const entries = JSON.parse(/R"json\(([\s\S]*?)\)json"/u.exec(source)?.[1] ?? '') as { record: SampleRecord }[];
const records = entries.map((entry) => entry.record);

describe('Meshy sample extension', () => {
  it('hands over records in the published extension shape', () => {
    const published = JSON.parse(readFileSync(join('docs', 'extension-records.schema.generated.json'), 'utf8')) as Parameters<typeof z.fromJSONSchema>[0];
    expect(() => z.fromJSONSchema(published).parse(entries)).not.toThrow();
  });

  it('puts both capabilities on its own parent tool, with consent for the one that spends credits', () => {
    expect(records.map((record) => record.id)).toEqual(['ext_enginewiremeshy.start_model', 'ext_enginewiremeshy.fetch_model']);
    for (const record of records) {
      expect(record.routing.parentTool).toBe('ext_enginewiremeshy');
      expect(record.id).toBe(`${record.routing.parentTool}.${record.routing.dispatchAction}`);
      expect(record.policy.requiredScope).toBe('write');
    }
    expect(records[0]?.policy.consent).toBe('explicit');
    expect(records[0]?.behavior.safeToRetry).toBe(false);
    expect(source).toContain('return TEXT("EngineWireMeshy");');
  });

  it('has examples its own schemas accept', () => {
    for (const record of records) {
      for (const example of record.examples) {
        const { action: _action, ...params } = example.input;
        expect(validateAgainstCapabilitySchema(params, record.schemas.input)).toBeUndefined();
        expect(validateAgainstCapabilitySchema(example.output, record.schemas.output)).toBeUndefined();
      }
    }
  });

  it('asks for the latest model, a current texture model and a GLB', () => {
    expect(source).toContain('TEXT("https://api.meshy.ai/openapi/v2")');
    expect(source).toContain('SetStringField(TEXT("ai_model"), TEXT("latest"))');
    expect(source).toContain('SetStringField(TEXT("texture_model"), TEXT("meshy-7"))');
    expect(source).toContain('MakeShared<FJsonValueString>(TEXT("glb"))');
    expect(source).not.toContain('TEXT("mode")');
    expect(source).toContain('TEXT("Unreal_mcp/1.0")');
  });

  it('takes the key from the environment alone and never sends it to the asset host', () => {
    expect(source).toContain('GetEnvironmentVariable(TEXT("MESHY_API_KEY"))');
    for (const record of records) {
      expect(Object.keys(record.schemas.input.properties).join(' ')).not.toMatch(/key|token/iu);
    }
    expect(source.match(/TEXT\("Authorization"\)/gu)).toHaveLength(2);
    const download = source.slice(source.indexOf('void DownloadModel('), source.indexOf('void FetchModel('));
    expect(download).not.toContain('Authorization');
    expect(source).not.toContain('UE_LOG');
  });

  it('takes only a UUID as a task id, before it reaches a URL or a file name', () => {
    const check = source.indexOf('FGuid::ParseExact(TaskId, EGuidFormats::DigitsWithHyphens, Guid)');
    expect(check).toBeGreaterThan(-1);
    expect(check).toBeLessThan(source.indexOf('FetchModel(Key, TaskId, Call.Answer)'));
  });
});
