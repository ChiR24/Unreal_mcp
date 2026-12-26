import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

import { afterEach, describe, expect, it } from 'vitest';

import { buildDependencies, checkTiers, coreLoadGates } from '../../scripts/check-module-tiers.mjs';

const roots: string[] = [];

type Module = { name: string; type?: string; phase?: string; build: string; pack?: boolean; source?: string };

// A plugin of the given modules, and an engine whose Source has Core, Engine and ThirdParty's Eigen and whose Plugins
// has an optional Water plugin (module Water), a required Niagara (module Niagara) that enables Fluids (module Fluids),
// and Dmx (module Dmx), which EngineWire does not list.
function fixture(modules: Module[]): { pluginDir: string; engineRoot: string } {
  const root = mkdtempSync(join(tmpdir(), 'tiers-'));
  roots.push(root);
  const pluginDir = join(root, 'EngineWire');
  const uplugin = {
    Modules: modules.map((m) => ({ Name: m.name, Type: m.type ?? 'Editor', ...(m.phase ? { LoadingPhase: m.phase } : {}) })),
    Plugins: [{ Name: 'Niagara', Enabled: true }, { Name: 'Water', Enabled: true, Optional: true }],
  };
  mkdirSync(pluginDir, { recursive: true });
  writeFileSync(join(pluginDir, 'EngineWire.uplugin'), JSON.stringify(uplugin));
  for (const m of modules) {
    const dir = join(pluginDir, 'Source', m.name, 'Private');
    mkdirSync(dir, { recursive: true });
    writeFileSync(join(pluginDir, 'Source', m.name, `${m.name}.Build.cs`), m.build);
    writeFileSync(join(dir, `${m.name}Module.cpp`), m.source ?? (m.pack ? '#include "McpActionPack.h"\n' : '// core\n'));
  }
  const engineRoot = join(root, 'UE');
  for (const [dir, name] of [['Engine/Source/Runtime/Core', 'Core'], ['Engine/Source/Runtime/Engine', 'Engine'], ['Engine/Source/ThirdParty/Eigen', 'Eigen']]) {
    mkdirSync(join(engineRoot, dir), { recursive: true });
    writeFileSync(join(engineRoot, dir, `${name}.Build.cs`), '');
  }
  for (const name of ['Water', 'Niagara', 'Fluids', 'Dmx']) {
    const dir = join(engineRoot, 'Engine/Plugins/FX', name);
    mkdirSync(join(dir, 'Source', name), { recursive: true });
    writeFileSync(join(dir, `${name}.uplugin`), name === 'Niagara' ? JSON.stringify({ Plugins: [{ Name: 'Fluids', Enabled: true }] }) : '{}');
    writeFileSync(join(dir, 'Source', name, `${name}.build.cs`), '');
  }
  return { pluginDir, engineRoot };
}

const rules = (body: string) => `public class M : ModuleRules { public M(ReadOnlyTargetRules Target) : base(Target) { ${body} } }`;
const core: Module = { name: 'EngineWire', build: rules('PrivateDependencyModuleNames.AddRange(new string[] { "Core", "Engine" });') };
// The core, loading PackA only where Water's module loads, and PackB in every project.
const gatingCore: Module = { ...core, source: `void StartupModule() {
  if (FModuleManager::Get().ModuleExists(TEXT("PackA")) && McpLoadOptionalModule(TEXT("Water"))) { FModuleManager::Get().LoadModule(TEXT("PackA")); }
  for (const TCHAR* Pack : {TEXT("PackB")}) { FModuleManager::Get().LoadModule(Pack); }
}` };
const waterGuard = 'if (EngineWirePluginState.Enabled(Project, EngineDir, "Water")) { PrivateDependencyModuleNames.Add("Water"); }';

afterEach(() => {
  for (const root of roots.splice(0)) rmSync(root, { recursive: true, force: true });
});

describe('module tier rules', () => {
  it('reads guarded and unguarded dependencies, braces in calls not taken for blocks', () => {
    const deps = buildDependencies(rules(`
      PrivateDependencyModuleNames.AddRange(new string[] { "Core", "EngineWire" }); // "Commented"
      if (bWater) { PrivateDependencyModuleNames.Add("Water"); if (bMore) PrivateDependencyModuleNames.Add("WaterEditor"); }
      else PrivateDependencyModuleNames.Add("Fallback");
      if (Detect(Dir, "X")) PrivateDependencyModuleNames.Add("Inline");
      /* PrivateDependencyModuleNames.Add("Blocked"); */
      PublicDependencyModuleNames.Add("Late");`));
    expect(deps).toEqual([
      { name: 'Core', guarded: false, guard: '' }, { name: 'EngineWire', guarded: false, guard: '' },
      { name: 'Water', guarded: true, guard: 'bWater' }, { name: 'WaterEditor', guarded: true, guard: 'bWater && bMore' },
      { name: 'Fallback', guarded: true, guard: 'bWater' }, { name: 'Inline', guarded: true, guard: 'Detect(Dir, "X")' },
      { name: 'Late', guarded: false, guard: '' },
    ]);
  });

  it('holds for packs that link core, use required plugins, and link an optional one guarded and loaded only where it is', () => {
    const { pluginDir, engineRoot } = fixture([gatingCore,
      { name: 'PackA', pack: true, phase: 'None', build: rules(`PrivateDependencyModuleNames.AddRange(new string[] { "Core", "EngineWire", "Niagara", "Fluids", "Eigen" }); ${waterGuard}`) }]);
    const result = checkTiers({ pluginDir, engineRoot });
    expect(result.packs).toEqual(['PackA']);
    expect(result.violations).toEqual([]);
    expect(checkTiers({ pluginDir }).violations).toEqual([]);
  });

  it('classifies engine ThirdParty modules (Eigen) as engine modules', () => {
    const { pluginDir, engineRoot } = fixture([core,
      { name: 'PackA', pack: true, build: rules('PrivateDependencyModuleNames.AddRange(new string[] { "Core", "Eigen", "Missing" });') }]);
    expect(checkTiers({ pluginDir, engineRoot }).violations).toEqual(['PackA -> Missing: no such module in the engine']);
  });

  it('holds a module that is not a pack to the plugin rules too', () => {
    const { pluginDir, engineRoot } = fixture([core,
      { name: 'Reader', build: rules('PrivateDependencyModuleNames.AddRange(new string[] { "Core", "Water" }); if (bDmx) { PrivateDependencyModuleNames.Add("Dmx"); }') }]);
    const { packs, violations } = checkTiers({ pluginDir, engineRoot });
    expect(packs).toEqual([]);
    expect(violations).toEqual([
      'Reader -> Water: links the optional engine plugin Water unguarded (guard it in the Build.cs, or reach it by reflection)',
      'Reader -> Dmx: links the engine plugin Dmx, which EngineWire.uplugin does not list (UBT warns; move the actions into a bridge plugin that lists it)']);
  });

  it('takes as a guard only a check that the plugin or module is there, through the bool locals it sets', () => {
    const presence = [
      waterGuard,
      'bool bHas = Detect(EngineDir, "WATER_API"); bool bBoth = bHas && Target.bBuildEditor; if (bBoth) { PrivateDependencyModuleNames.Add("Water"); }',
      'if (Directory.Exists(Path.Combine(EngineDir, "Plugins", "Water"))) PrivateDependencyModuleNames.Add("Water");',
    ];
    for (const body of presence) {
      const { pluginDir, engineRoot } = fixture([gatingCore, { name: 'PackA', pack: true, phase: 'None', build: rules(body) }]);
      expect(checkTiers({ pluginDir, engineRoot }).violations, body).toEqual([]);
    }
    const { pluginDir, engineRoot } = fixture([gatingCore,
      { name: 'PackA', pack: true, phase: 'None', build: rules('bool bWater = Target.bBuildEditor; if (bWater) { PrivateDependencyModuleNames.Add("Water"); }') }]);
    expect(checkTiers({ pluginDir, engineRoot }).violations).toEqual([
      'PackA -> Water: links the optional engine plugin Water behind a guard that checks no plugin or module (bWater): guard it with EngineWirePluginState.Enabled or a FeatureDetection.json row']);
  });

  it('finds a guarded optional plugin in a module that loads in every project (a build-time guard only)', () => {
    const always = (name: string) => `${name} loads in every project, so a build made where it was on fails to load the module where it is off: load ${name} from the core only where a module of that plugin loads (as EngineWirePCG), move the code into a bridge plugin, or reach the plugin by reflection`;
    // PackB is loaded in the core's loop of packs, PackC by its own Default loading phase, PackD behind another plugin.
    const { pluginDir, engineRoot } = fixture([{ ...gatingCore, source: `${gatingCore.source}
void More() { if (McpLoadOptionalModule(TEXT("Niagara"))) { FModuleManager::Get().LoadModule(TEXT("PackD")); } }` },
    { name: 'PackB', pack: true, phase: 'None', build: rules(waterGuard) },
    { name: 'PackC', pack: true, build: rules(waterGuard) },
    { name: 'PackD', pack: true, phase: 'None', build: rules(waterGuard) }]);
    expect(checkTiers({ pluginDir, engineRoot }).violations).toEqual(['PackB', 'PackC', 'PackD'].map((name) =>
      `${name} -> Water: links the optional engine plugin Water behind a build-time guard only; ${always(name)}`));
    expect(checkTiers({ pluginDir }).violations).toEqual(['PackB', 'PackC', 'PackD'].map((name) =>
      `${name} -> Water: linked behind a build-time check of the optional engine plugin Water only; ${always(name)}`));
  });

  it('lets a module loaded only where the plugin\'s module loads link it unguarded', () => {
    const { pluginDir, engineRoot } = fixture([gatingCore,
      { name: 'PackA', phase: 'None', build: rules('PrivateDependencyModuleNames.AddRange(new string[] { "Core", "Water" });') }]);
    expect(checkTiers({ pluginDir, engineRoot }).violations).toEqual([]);
    const withoutEngine = checkTiers({ pluginDir });
    expect(withoutEngine.violations).toEqual([]);
    expect(withoutEngine.unclassified).toEqual([]);
  });

  it('reads the core\'s load gates', () => {
    const gates = coreLoadGates([gatingCore.source ?? '', '// if (McpLoadOptionalModule(TEXT("Dmx"))) { LoadModule(TEXT("PackE")); }']);
    expect([...gates.get('PackA')?.gates ?? []]).toEqual(['Water']);
    expect(gates.get('PackA')?.ungated).toBe(false);
    expect(gates.get('PackB')?.ungated).toBe(true);
    expect(gates.has('PackE')).toBe(false);
  });

  it('finds an L3 pack depending on another, by module or include path, and core linking a pack', () => {
    const { pluginDir } = fixture([
      { ...core, build: rules('PrivateDependencyModuleNames.AddRange(new string[] { "Core", "PackB" });') },
      { name: 'PackA', pack: true, build: rules('PrivateDependencyModuleNames.Add("PackB"); PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "PackB", "Private"));') },
      { name: 'PackB', pack: true, build: rules('PrivateDependencyModuleNames.Add("Core");') }]);
    const { violations } = checkTiers({ pluginDir });
    expect(violations).toContain('PackA -> PackB: an L3 pack depends on another L3 pack');
    expect(violations).toContain('PackA -> PackB: includes another L3 pack\'s sources');
    expect(violations).toContain('EngineWire -> PackB: a core module links an L3 pack');
  });

  it('finds an optional plugin linked unguarded, only with an engine to tell plugin modules', () => {
    const { pluginDir, engineRoot } = fixture([core,
      { name: 'PackA', pack: true, build: rules('PrivateDependencyModuleNames.AddRange(new string[] { "Core", "Water" });') }]);
    expect(checkTiers({ pluginDir, engineRoot }).violations).toEqual([
      'PackA -> Water: links the optional engine plugin Water unguarded (guard it in the Build.cs, or reach it by reflection)']);
    const withoutEngine = checkTiers({ pluginDir });
    expect(withoutEngine.violations).toEqual([]);
    expect(withoutEngine.unclassified).toEqual(['PackA -> Water']);
  });

  it('finds a plugin EngineWire does not reach linked even guarded, and takes one a listed plugin brings in', () => {
    const { pluginDir, engineRoot } = fixture([core,
      { name: 'PackA', pack: true, build: rules('if (bFluids) { PrivateDependencyModuleNames.Add("Fluids"); } if (bDmx) { PrivateDependencyModuleNames.Add("Dmx"); }') }]);
    expect(checkTiers({ pluginDir, engineRoot }).violations).toEqual([
      'PackA -> Dmx: links the engine plugin Dmx, which EngineWire.uplugin does not list (UBT warns; move the actions into a bridge plugin that lists it)']);
    expect(checkTiers({ pluginDir }).violations).toEqual([]);
  });

  it('an unreachable dependency needs a mandatory reach check for that import and a matching load gate', () => {
    const reach = 'EngineWirePluginState.Brings(this, Target, "Dmx", "Dmx")';
    const gated = { ...core, source: 'if (Modules.IsModuleLoaded(TEXT("Dmx"))) { Modules.LoadModule(TEXT("PackA")); }' };
    for (const guard of [reach, `!${reach}`, `${reach} || bOther`, reach.replace('"Dmx"', '"Water"'), reach.replace('"Dmx")', '"Water")')]) {
      for (const owner of [gated, gatingCore]) {
        const build = rules(`bool bLinked = Detect(EngineDir, "API") && ${guard}; if (bLinked) { PrivateDependencyModuleNames.Add("Dmx"); }`);
        const { pluginDir, engineRoot } = fixture([owner, { name: 'PackA', phase: 'None', build }]);
        expect(checkTiers({ pluginDir, engineRoot }).violations.length, guard).toBe(guard === reach && owner === gated ? 0 : 1);
      }
    }
  });

  it('finds a plugin EngineWire.uplugin lists turned off, which the plugin manager turns on anyway', () => {
    const { pluginDir, engineRoot } = fixture([core]);
    const path = join(pluginDir, 'EngineWire.uplugin');
    const descriptor = JSON.parse(readFileSync(path, 'utf8'));
    descriptor.Plugins.push({ Name: 'Dmx', Enabled: false, Optional: true });
    writeFileSync(path, JSON.stringify(descriptor));
    expect(checkTiers({ pluginDir, engineRoot }).violations).toEqual([
      'EngineWire.uplugin -> Dmx: listed with "Enabled": false, which the plugin manager ignores, so it turns Dmx on wherever the engine was built with it (reach it from a bridge plugin)']);
  });

  it('holds a bridge plugin to its rules', () => {
    const { pluginDir, engineRoot } = fixture([core]);
    const bridge = (name: string, descriptor: object, build: string) => {
      const dir = join(pluginDir, '..', name);
      mkdirSync(join(dir, 'Source', name), { recursive: true });
      writeFileSync(join(dir, `${name}.uplugin`), JSON.stringify(descriptor));
      writeFileSync(join(dir, 'Source', name, `${name}.Build.cs`), build);
    };
    bridge('EngineWireDmx', { EnabledByDefault: false, Modules: [{ Name: 'EngineWireDmx', Type: 'Editor' }],
      Plugins: [{ Name: 'EngineWire', Enabled: true }, { Name: 'Dmx', Enabled: true }] }, rules('PrivateDependencyModuleNames.AddRange(new string[] { "EngineWire", "Dmx" });'));
    const good = checkTiers({ pluginDir, engineRoot });
    expect(good.bridges).toEqual(['EngineWireDmx']);
    expect(good.violations).toEqual([]);
    bridge('EngineWireDmx', { Modules: [{ Name: 'EngineWireDmx', Type: 'Runtime' }],
      Plugins: [{ Name: 'EngineWire', Enabled: true }] }, rules('PrivateDependencyModuleNames.AddRange(new string[] { "EngineWire", "Dmx" });'));
    expect(checkTiers({ pluginDir, engineRoot }).violations).toEqual([
      'EngineWireDmx: a bridge plugin must be off by default (EnabledByDefault false), or it turns its plugin on in every project',
      'EngineWireDmx: module type Runtime is built into game targets (Shipping); EngineWire modules are editor-only',
      'EngineWireDmx -> Dmx: links the engine plugin Dmx, which EngineWireDmx.uplugin does not list']);
  });

  it('finds a module built into game targets', () => {
    const { pluginDir } = fixture([{ ...core, type: 'Runtime' }]);
    expect(checkTiers({ pluginDir }).violations).toEqual(['EngineWire: module type Runtime is built into game targets (Shipping); EngineWire modules are editor-only']);
  });
});
