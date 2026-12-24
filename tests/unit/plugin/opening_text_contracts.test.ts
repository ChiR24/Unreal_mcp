// tests/unit/plugin/opening_text_contracts.test.ts
// What a model reads before its first call: the server instructions (Resources/MCP/server-info.json) and the `unreal`
// tool's description (McpNativeGatewayDefinition.cpp). A client may cut either without a word: one cuts both at 2,048
// characters, another was seen to cut the instructions at 4,096, and some show a model only one of the two. A rule past
// the cut does not exist for the model, and an area neither text names is one it takes for missing and works round in
// Python. So both arrive whole, and between them no area of the catalogue goes unnamed.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { AFTER_INSTRUCTIONS } from '../../../src/proxy/native-proxy.js';
import { capabilityIndex, resolveCapability, resolveLegacyPair } from '../support/capability-index.js';
import { sliceBetween } from './plugin-contract-fixtures.js';

const PLUGIN = join('plugins', 'EngineWire');
const instructions = (JSON.parse(readFileSync(join(PLUGIN, 'Resources', 'MCP', 'server-info.json'), 'utf8')) as { instructions: string }).instructions;
const definition = readFileSync(join(PLUGIN, 'Source', 'EngineWire', 'Private', 'MCP', 'Gateway', 'McpNativeGatewayDefinition.cpp'), 'utf8');
const description = [...sliceBetween(definition, 'Tool->SetStringField(TEXT("description")', 'Tool->SetStringField(TEXT("category")')
  .matchAll(/"((?:[^"\\]|\\.)*)"/gu)].slice(1).map((match) => match[1]).join('');

/** The words of the instructions' second paragraph that name a domain of the catalogue. */
const NAMED: Readonly<Record<string, string>> = {
  actor: 'actors', 'animation physics': 'animation', asset: 'assets', audio: 'sound', blueprint: 'Blueprints', build: 'builds',
  cinematics: 'Sequencer', console: 'console', datatable: 'data tables', editor: 'Play testing', enum: 'enums', environment: 'landscape',
  insights: 'Insights traces', inspect: "any object's properties", level: 'levels', logs: 'logs', 'manage ai': 'AI',
  'manage character': 'characters', 'manage combat': 'combat', 'manage effect': 'Niagara effects', 'manage gas': 'gameplay abilities',
  'manage interaction': 'interaction', 'manage inventory': 'inventory', 'manage sequence': 'cameras', material: 'materials', media: 'media',
  movie_render: 'movie renders', networking: 'networking', performance: 'performance', project: 'project settings', render: 'post process',
  replay: 'replays', sequence: 'Sequencer', struct: 'structs', system: 'scripts, recipes', take_recorder: 'Sequencer', texture: 'textures',
  viewport: 'screenshots', widget: 'widgets', world: 'dungeons'
};
/** The server's own housekeeping, and Python, which the first paragraph names as the last resort. */
const NOT_AREAS = new Set(['diagnostics', 'python', 'security', 'tools']);

/** The word of the tool description that names each parent tool's area; manage_tools and inspect are no area of the editor. */
const DESCRIBED: Readonly<Record<string, string>> = {
  animation_physics: 'animation', build_environment: 'landscape', control_actor: 'actors', control_editor: 'Play tests', manage_ai: 'AI',
  manage_asset: 'materials', manage_audio: 'audio', manage_blueprint: 'Blueprints', manage_character: 'characters', manage_combat: 'combat',
  manage_effect: 'Niagara', manage_gas: 'gameplay abilities', manage_geometry: 'meshes', manage_interaction: 'interaction',
  manage_inventory: 'inventory', manage_level: 'levels', manage_level_structure: 'levels', manage_networking: 'networking', manage_pcg: 'PCG',
  manage_sequence: 'Sequencer', system_control: 'builds'
};

describe('what a model reads before its first call', () => {
  const index = capabilityIndex();

  it('arrives whole in a client that cuts at 2,048 characters', () => {
    // The stdio proxy adds its own line after the editor's text.
    expect(`${instructions}\n\n${AFTER_INSTRUCTIONS}`.length).toBeLessThanOrEqual(2048);
    expect(description.length).toBeGreaterThan(1000);
    expect(description.length).toBeLessThanOrEqual(2048);
  });

  it('closes with its rules, ahead of which the transport puts the project\'s own instructions', () => {
    const transport = readFileSync(join(PLUGIN, 'Source', 'EngineWire', 'Private', 'MCP', 'Transport', 'Methods', 'McpNativeTransportToolDiscovery.cpp'), 'utf8');
    expect(transport).toContain('BaseInstructions.Find(TEXT("\\n\\n- ")');
    expect(instructions.split('\n\n').map((paragraph) => paragraph.startsWith('- '))).toEqual([false, false, true]);
  });

  it('says in the first 512 characters what it is and to search before calling a job missing', () => {
    const opening = instructions.slice(0, 512);
    expect(opening).toContain('`unreal`');
    expect(opening).toContain('search for it before you say so or write Python');
  });

  it('names every area of the catalogue in the instructions', () => {
    const map = instructions.split('\n\n')[1] ?? '';
    const missing = index.domains.filter((domain) => !NOT_AREAS.has(domain) && !(NAMED[domain] && map.includes(NAMED[domain])));
    expect(missing, 'domains no word of the map names: add the word to server-info.json, then here').toEqual([]);
    expect(Object.keys(NAMED).filter((domain) => !index.domains.includes(domain)), 'domains the catalogue no longer has').toEqual([]);
  });

  it('names every parent tool\'s area in the tool description', () => {
    const areas = description.slice(0, description.indexOf('one tool, four operations'));
    const parents = [...index.byParentTool.keys()].filter((tool) => tool !== 'manage_tools' && tool !== 'inspect');
    expect(parents.filter((tool) => !(DESCRIBED[tool] && areas.includes(DESCRIBED[tool])))).toEqual([]);
  });

  it('keeps workflow and playbook steps on matching capabilities, actions and readable resources', () => {
    const root = join(PLUGIN, 'Source', 'EngineWire', 'Private', 'MCP');
    const catalog = readFileSync(join(root, 'Resources', 'McpResourceCatalog.h'), 'utf8');
    const listed = sliceBetween(catalog, 'AllListedResources()', 'return Defs;');
    const resources = new Set([...listed.matchAll(/TEXT\("(ue:\/\/[^"{}]+)"\)/gu)].map((m) => m[1]));
    for (const [, name, uri] of catalog.matchAll(/const FString& (\w+Uri)\(\)\s*\{\s*static const FString Uri = TEXT\("([^"]+)"\)/gu)) {
      if (listed.includes(`${name}()`)) resources.add(uri);
    }
    for (const file of ['McpPromptCatalog.cpp', 'McpPromptPlaybooks.cpp']) {
      const source = readFileSync(join(root, 'Primitives', file), 'utf8');
      // Each prompt has one array of six-string FMcpPromptStep rows. Match that structure,
      // not the spelling of a capability ID: a missing namespace must still reach the resolver.
      const strings: string[] = [];
      const data = source.replace(/TEXT\("((?:[^"\\]|\\.)*)"\)/gu, (_, text: string) => String(strings.push(text) - 1))
        .replace(/\s+/gu, '');
      const groups = [...data.matchAll(/\{((?:\{\d+(?:,\d+){5}\},?)+)\}/gu)];
      expect(groups.length, file).toBeGreaterThan(0);
      expect(groups.length, file).toBe([...data.matchAll(/FMcpWorkflowPrompt\{/gu)].length);
      const steps = groups.flatMap(([, group]) => [...group.matchAll(/\{([\d,]+)\}/gu)]
        .map(([, row]) => row.split(',').map((index) => strings[Number(index)])));
      for (const [, id, tool, action, uri] of steps) {
        const target = resolveCapability(id);
        const pair = resolveLegacyPair(tool, action);
        expect(target.kind, id).not.toBe('unknown');
        expect(pair.kind, `${tool}.${action}`).not.toBe('unknown');
        if (target.kind !== 'unknown' && pair.kind !== 'unknown') {
          expect(target.record.id, id).toBe(pair.record.id);
          const { legacyIds } = target.record;
          const named = legacyIds.find((p) => p.aliases?.some((alias) => alias === id))
            ?? legacyIds.find((p) => id.endsWith(`.${p.action}`)) ?? legacyIds[0];
          expect(named.action, id).toBe(action);
        }
        if (uri) expect(resources.has(uri), `${id}: ${uri}`).toBe(true);
      }
    }
  });

  it('names only capabilities the catalogue has', () => {
    const called = [...instructions.matchAll(/\b(control_actor|control_editor) ([a-z_]+)(?: or ([a-z_]+))?/gu)]
      .flatMap(([, tool, first, second]) => [first, second].flatMap((action) => (tool && action ? [[tool, action] as const] : [])));
    expect(called.length).toBeGreaterThan(0);
    expect(called.filter(([tool, action]) => resolveLegacyPair(tool, action).kind === 'unknown' && resolveCapability(`${tool}.${action}`).kind === 'unknown')).toEqual([]);
  });
});
