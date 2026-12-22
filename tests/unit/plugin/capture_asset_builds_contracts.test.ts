// A picture taken while meshes or textures are still building shows them missing, coarse or as a stand-in. The reply
// counted shader jobs only: a level just loaded drew a ship's stacked containers as twisted tubes under
// shadersCompiling 0, with no word of it. Every reply that reports shader jobs now reports asset builds too.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const read = (path: string): string => readFileSync(path, 'utf8').replace(/\r\n/gu, '\n');
const capture = read('plugins/EngineWire/Source/EngineWire/Private/Foundation/Viewport/McpScreenshotResample.cpp');
const records = 'src/tools/catalog/capabilities/records';

describe('a picture taken while assets are still building', () => {
  const state = capture.slice(capture.indexOf('void McpAddShaderCompileState('), capture.indexOf('void McpWarnFrameStillBuilding('));

  it('says how many meshes and textures were building, and warns', () => {
    expect(state).toContain('const int32 Assets = McpAssetBuildsRemaining();');
    expect(state).toContain('Resp->SetNumberField(TEXT("assetsBuilding"), Assets);');
    expect(state).toContain('asset build(s) (meshes, textures) were still running');
  });

  // The shader compiler registers itself beside the asset compilers, so their own total held its jobs: while only shaders
  // compiled, a reply gave their count twice and warned of meshes still building.
  it('counts no shader job among them', () => {
    expect(capture).toMatch(/GetRegisteredManagers\(\)\) \{\s*if \(Manager && Manager->GetAssetTypeName\(\) != FShaderCompilingManager::GetStaticAssetTypeName\(\)\)/u);
    expect(capture).toContain('Wait->SetNumberField(TEXT("assetsLeft"), McpAssetBuildsRemaining());');
  });

  it('adds nothing when none is building', () => {
    expect(state).toMatch(/if \(Assets > 0\) \{\s*Resp->SetNumberField\(TEXT\("assetsBuilding"\)/u);
  });

  it('is declared by each capability that reports shader jobs', () => {
    for (const [file, count] of [['control-editor/screenshot.ts', 1], ['inspect/global.data.ts', 1], ['manage-blueprint/widget-lifecycle.ts', 2]] as const) {
      const source = read(`${records}/${file}`);
      expect(source.split('  shadersCompiling: {').length - 1).toBe(count);
      expect(source.split('  assetsBuilding: {').length - 1).toBe(count);
    }
  });
});
