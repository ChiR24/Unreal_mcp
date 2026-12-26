// The v2 module rules, checked over the plugin's sources:
//
//   node scripts/check-module-tiers.mjs [--engine <UnrealEngineRoot>]
//
// 1. No L3 to L3 dependencies: an L3 domain pack (a module whose sources use McpActionPack.h or McpDomainPack.h)
//    names no other L3 pack as a dependency module or include path, and the core modules name none at all (core loads
//    the packs through the module manager; it never links one).
// 2. No hard dependency on optional engine plugins: a module other than the core links a module of an engine plugin
//    EngineWire.uplugin does not require (listed Enabled and not Optional, or required by one so listed) only behind a
//    Build.cs guard that checks the plugin or module is there (EngineWirePluginState.Enabled, a FeatureDetection.json row
//    through Detect, ModuleExists or a file test, directly or through the bool locals it sets), and only when the module
//    also loads at run time only where that plugin's module does: LoadingPhase None in EngineWire.uplugin and loaded from
//    the core's *Module.cpp inside an if that loads or finds a module of that plugin (as EngineWirePCG behind PCG). A
//    module so gated may also link the plugin unguarded (EngineWireValidation). A build-time guard alone lets a build
//    made where the plugin was on fail to load the whole module where it is off. Otherwise the code goes in a bridge
//    plugin, or reaches the plugin by reflection. And no plugin EngineWire does not declare: every engine plugin a module
//    links, guarded or not, is one EngineWire.uplugin reaches as UBT counts it (listed, or brought in by a listed
//    plugin's own references), or UBT warns that the plugin does not list it; such actions go in a bridge plugin. Telling
//    a plugin's module from an engine module needs the engine: with --engine (or UNREAL_ENGINE_ROOT) every dependency is
//    classified (Source and Plugins, ThirdParty modules included); without one, those the core links unguarded too are
//    known safe, a guard naming its plugin (EngineWirePluginState.Enabled(..., "Name")) is held to the run-time rule, and
//    the rest of a module that loads in every project are listed as unclassified (not a failure).
// 3. No EngineWire code in Shipping builds: every module is of an editor-only type.
// 4. Bridge plugins (plugins/EngineWire<Name> beside EngineWire, needing it): off by default, editor-only modules, not
//    referenced by EngineWire.uplugin (that would turn the bridge and its plugin on everywhere), and every engine
//    plugin they link reached by their own descriptor.
// 5. No plugin reference turned off: EngineWire.uplugin lists no plugin with "Enabled": false. The plugin manager never
//    reads a dependency's Enabled flag (only Optional, against the plugins the target was built with), so such an entry
//    turns the plugin on at run time wherever the engine was built with it; a plugin EngineWire must not turn on is
//    reached by a bridge plugin instead.
//
// Exits 1 on any violation.

import { existsSync, readdirSync, readFileSync } from 'node:fs';
import { basename, dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const PLUGIN_DIR = join(ROOT, 'plugins', 'EngineWire');
const CORE = 'EngineWire';
// Types UBT never builds into a game target, so never into Shipping.
const EDITOR_ONLY = new Set(['Editor', 'EditorNoCommandlet', 'EditorAndProgram', 'UncookedOnly']);
const PACK_MARKER = /#include\s+"(McpActionPack|McpDomainPack)\.h"|:\s*public\s+IMcpDomainPack\b/;

const SKIPPED = ['Intermediate', 'Binaries', 'Content', 'Resources', 'ThirdParty', 'Saved'];

function walk(dir, visit, depth = 0, maxDepth = 12, skipped = SKIPPED) {
  let entries;
  try {
    entries = readdirSync(dir, { withFileTypes: true });
  } catch {
    return;
  }
  for (const entry of entries) {
    const path = join(dir, entry.name);
    if (entry.isDirectory()) {
      if (depth < maxDepth && !skipped.includes(entry.name)) walk(path, visit, depth + 1, maxDepth, skipped);
    } else visit(path, entry.name);
  }
}

/** C# source with comments blanked out (strings kept: module names live in them). */
function stripComments(text) {
  return text.replace(/\/\*[\s\S]*?\*\//g, (m) => m.replace(/[^\n]/g, ' ')).replace(/\/\/[^\n]*/g, (m) => ' '.repeat(m.length));
}

/** The text inside the parentheses of the if a statement opens with (`if (A && (B))` -> `A && (B)`). */
function ifCondition(segment) {
  const open = segment.indexOf('(', segment.search(/\bif\s*\(/));
  let depth = 0;
  for (let i = open; i < segment.length; i++) {
    if (segment[i] === '(') depth++;
    else if (segment[i] === ')' && --depth === 0) return segment.slice(open + 1, i).trim();
  }
  return segment.slice(open + 1).trim();
}

/**
 * Each dependency a Build.cs adds: { name, guarded, guard }. A dependency is guarded when its statement, or a block
 * around it, is an if or else; the statement's own text since the last ; { or } says so for brace-less ifs. guard is
 * the conditions of those ifs (an else carries its if's), joined with " && ".
 */
export function buildDependencies(text) {
  const src = stripComments(text);
  const deps = [];
  const blocks = []; // per open brace: the condition it is guarded by, or null
  const lastIf = []; // per depth: the condition of the last if, for its else
  let segmentStart = 0;
  let parens = 0; // braces inside a call (new string[] { ... }) are not blocks
  const call = /(Public|Private)DependencyModuleNames\s*\.\s*(Add|AddRange)\s*\(/g;
  const conditionOf = (segment) => {
    const isElse = /^\s*else\b/.test(segment) || /\belse\s*$/.test(segment);
    const isIf = /^\s*(else\s+)?if\s*\(/.test(segment);
    if (!isIf && !isElse) return null;
    const before = isElse ? lastIf[blocks.length] ?? '' : '';
    const own = isIf ? ifCondition(segment) : '';
    if (isIf) lastIf[blocks.length] = [before, own].filter(Boolean).join(' && ');
    return [before, own].filter(Boolean).join(' && ') || 'else';
  };
  for (let i = 0; i < src.length; i++) {
    const c = src[i];
    if (c === '"') {
      const end = src.indexOf('"', i + 1);
      i = end < 0 ? src.length : end;
      continue;
    }
    if (c === '(') parens++;
    else if (c === ')') parens = Math.max(0, parens - 1);
    if (parens > 0 || (c !== '{' && c !== '}' && c !== ';')) continue;
    const segment = src.slice(segmentStart, i);
    if (c === '{') {
      blocks.push(conditionOf(segment));
    } else {
      const inline = conditionOf(segment);
      const conditions = [...blocks, inline].filter((condition) => condition !== null);
      call.lastIndex = 0;
      for (let m = call.exec(segment); m; m = call.exec(segment)) {
        const rest = segment.slice(m.index + m[0].length);
        const close = rest.indexOf(')') < 0 ? rest.length : rest.lastIndexOf(')');
        for (const name of rest.slice(0, close).matchAll(/"([^"]+)"/g)) {
          deps.push({ name: name[1], guarded: conditions.length > 0, guard: conditions.join(' && ') });
        }
      }
      if (c === '}') {
        blocks.pop();
        lastIf.length = blocks.length + 1;
      }
    }
    segmentStart = i + 1;
  }
  return deps;
}

// A guard that checks a plugin or module is there: the project's plugin state, a FeatureDetection.json row, the
// module manager or the module's files.
const PRESENCE = /\bEngineWirePluginState\s*\.\s*Enabled\s*\(|\bEnabled\s*\(\s*Project\b|\bDetect\s*\(|\bModuleExists\s*\(|\b(?:Directory|File)\s*\.\s*Exists\s*\(/;

/** A guard with each bool local of the Build.cs it reads replaced by what the file assigns it, a few levels deep. */
function expandGuard(guard, text) {
  const src = stripComments(text);
  const bools = new Set([...src.matchAll(/\bbool\s+([A-Za-z_]\w*)\s*=/g)].map((m) => m[1]));
  const assigned = new Map();
  for (const m of src.matchAll(/\b([A-Za-z_]\w*)\s*=(?!=)\s*([^;]+);/g)) {
    if (bools.has(m[1])) assigned.set(m[1], [assigned.get(m[1]), m[2]].filter(Boolean).join(' || '));
  }
  let expanded = guard;
  for (let round = 0; round < 4; round++) {
    expanded = expanded.replace(/\b[A-Za-z_]\w*\b(?!\s*\()/g, (word) => (assigned.has(word) ? `(${assigned.get(word)})` : word));
  }
  return expanded;
}

/** The plugins a guard checks by name through EngineWirePluginState.Enabled (or a forwarder taking the Project). */
function guardPlugins(guard) {
  return [...guard.matchAll(/\bEnabled\s*\(\s*Project\s*,[^,()]*,\s*"([^"]+)"/g)].map((m) => m[1]);
}

// A positive, mandatory Brings guard excludes this import on engines without the dependency chain. It must
// name both the plugin and the imported module; an unrelated or conditional check does not count.
function guardedByReach(guard, plugin, module) {
  if (/[!|?:]/.test(guard)) return false;
  const reach = /(?:^|&&)\s*\(*\s*EngineWirePluginState\.Brings\(\s*this\s*,\s*Target\s*,\s*"(\w+)"\s*,\s*"(\w+)"\s*\)\s*\)*(?=\s*(?:&&|$))/g;
  return [...guard.matchAll(reach)].some((match) => match[1] === plugin && match[2] === module);
}

/**
 * How the core's *Module.cpp files load each module: module -> { gates, ungated }. gates holds the modules and plugins
 * named in the if around a LoadModule(TEXT("Module")) (McpLoadOptionalModule, ModuleExists, IsModuleLoaded,
 * FindPlugin); ungated is true when the name appears anywhere else in those files (a list of packs loaded in a loop).
 */
export function coreLoadGates(sources) {
  const result = new Map();
  const entry = (name) => result.get(name) ?? result.set(name, { gates: new Set(), ungated: false }).get(name);
  const gate = /\bif\s*\(((?:[^()]|\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\))*)\)\s*\{[^{}]*?\bLoadModule\s*\(\s*TEXT\s*\(\s*"(\w+)"\s*\)\s*\)/g;
  for (const text of sources) {
    const src = stripComments(text);
    const spans = [];
    for (const m of src.matchAll(gate)) {
      const names = [...m[1].matchAll(/\b(?:McpLoadOptionalModule|ModuleExists|IsModuleLoaded|LoadModulePtr|FindPlugin)\s*\(\s*TEXT\s*\(\s*"(\w+)"/g)]
        .map((n) => n[1]).filter((name) => name !== m[2]);
      for (const name of names) entry(m[2]).gates.add(name);
      if (!names.length) entry(m[2]).ungated = true;
      spans.push([m.index, m.index + m[0].length]);
    }
    for (const m of src.matchAll(/TEXT\s*\(\s*"(\w+)"\s*\)/g)) {
      if (!spans.some(([start, end]) => m.index >= start && m.index < end)) entry(m[1]).ungated = true;
    }
  }
  return result;
}

/**
 * Module name -> { kind: 'engine' } | { kind: 'plugin', plugin } from an engine's Source and Plugins trees, and each
 * engine plugin's references (plugin name -> its descriptor's Plugins).
 */
function engineModules(engineRoot) {
  const engine = existsSync(join(engineRoot, 'Engine')) ? join(engineRoot, 'Engine') : engineRoot;
  const modules = new Map();
  const references = new Map();
  walk(join(engine, 'Plugins'), (path, name) => {
    if (!name.endsWith('.uplugin')) return;
    let refs;
    try {
      refs = JSON.parse(readFileSync(path, 'utf8').replace(/^\uFEFF/, '')).Plugins ?? [];
    } catch {
      refs = [];
    }
    references.set(basename(name, '.uplugin'), refs);
  });
  const moduleOf = (name) => (/\.build\.cs$/i.test(name) ? name.slice(0, -'.Build.cs'.length) : null); // some are .build.cs
  // ThirdParty holds modules too (Eigen, ICU, ...), named by Build.cs like any other.
  const withThirdParty = SKIPPED.filter((name) => name !== 'ThirdParty');
  walk(join(engine, 'Source'), (path, name) => {
    if (moduleOf(name)) modules.set(moduleOf(name), { kind: 'engine' });
  }, 0, 12, withThirdParty);
  walk(join(engine, 'Plugins'), (path, name) => {
    if (!moduleOf(name)) return;
    let dir = dirname(path);
    while (dir.startsWith(engine) && dir !== engine) {
      const uplugin = readdirSync(dir).find((f) => f.endsWith('.uplugin'));
      if (uplugin) {
        modules.set(moduleOf(name), { kind: 'plugin', plugin: basename(uplugin, '.uplugin') });
        return;
      }
      dir = dirname(dir);
    }
  }, 0, 12, withThirdParty);
  modules.references = references;
  return modules;
}

/**
 * The plugins a descriptor's references reach as UBT counts them for its "does not list plugin" warning: each listed
 * one (an Optional listing counts as declared), and through each enabled one its own enabled references.
 */
function reachedPlugins(refs, references, follow = (ref) => ref.Enabled) {
  const reached = new Set();
  const queue = [...refs];
  while (queue.length) {
    const ref = queue.shift();
    if (!ref?.Name || reached.has(ref.Name)) continue;
    reached.add(ref.Name);
    if (follow(ref)) queue.push(...(references?.get(ref.Name) ?? []).filter(follow));
  }
  return reached;
}

/**
 * @param {{ pluginDir?: string, engineRoot?: string }} [options]
 * @returns {{ packs: string[], bridges: string[], violations: string[], unclassified: string[] }}
 */
export function checkTiers({ pluginDir = PLUGIN_DIR, engineRoot } = {}) {
  const pluginsRoot = dirname(pluginDir);
  const source = join(pluginDir, 'Source');
  const descriptor = JSON.parse(readFileSync(join(pluginDir, 'EngineWire.uplugin'), 'utf8'));
  const names = descriptor.Modules.map((m) => m.Name);
  const packs = new Set(names.filter((name) => {
    if (name === CORE) return false;
    let found = false;
    walk(join(source, name), (path) => {
      if (!found && /\.(h|cpp)$/.test(path) && PACK_MARKER.test(readFileSync(path, 'utf8'))) found = true;
    });
    return found;
  }));
  const violations = [];
  const unclassified = [];
  const buildText = (name) => readFileSync(join(source, name, `${name}.Build.cs`), 'utf8');
  const coreLinks = new Set(buildDependencies(buildText(CORE)).filter((d) => !d.guarded).map((d) => d.name));
  const modules = engineRoot ? engineModules(engineRoot) : null;
  const reached = reachedPlugins(descriptor.Plugins ?? [], modules?.references);
  // On wherever EngineWire is: listed Enabled and not Optional, and what those require in turn.
  const isRequired = (ref) => ref.Enabled && !ref.Optional;
  const required = reachedPlugins((descriptor.Plugins ?? []).filter(isRequired), modules?.references, isRequired);
  const coreSources = [];
  walk(join(source, CORE), (path, file) => {
    if (file.endsWith('Module.cpp')) coreSources.push(readFileSync(path, 'utf8'));
  });
  const loads = coreLoadGates(coreSources);
  for (const ref of descriptor.Plugins ?? []) {
    if (ref.Enabled === false) violations.push(`EngineWire.uplugin -> ${ref.Name}: listed with "Enabled": false, which the plugin manager ignores, so it turns ${ref.Name} on wherever the engine was built with it (reach it from a bridge plugin)`);
  }

  for (const module of descriptor.Modules) {
    if (!EDITOR_ONLY.has(module.Type)) violations.push(`${module.Name}: module type ${module.Type} is built into game targets (Shipping); EngineWire modules are editor-only`);
  }
  for (const name of names) {
    const text = buildText(name);
    const deps = buildDependencies(text);
    const isPack = packs.has(name);
    for (const dep of deps) {
      if (packs.has(dep.name) && dep.name !== name) {
        violations.push(isPack ? `${name} -> ${dep.name}: an L3 pack depends on another L3 pack` : `${name} -> ${dep.name}: a core module links an L3 pack`);
      }
    }
    for (const other of packs) {
      if (other !== name && new RegExp(`IncludePaths\\s*\\.\\s*Add[^;]*"${other}"`).test(stripComments(text))) {
        violations.push(`${name} -> ${other}: includes another L3 pack's sources`);
      }
    }
    if (name === CORE) continue;
    // The modules and plugins whose presence gates this module's load at run time; null when it loads in every project.
    const load = loads.get(name);
    const phase = descriptor.Modules.find((m) => m.Name === name)?.LoadingPhase ?? 'Default';
    const gates = phase === 'None' && load && !load.ungated && load.gates.size ? load.gates : null;
    const gatedOn = (plugin, dep) => !!gates && [...gates].some((gate) => gate === plugin || gate === dep
      || (modules?.get(gate)?.kind === 'plugin' && modules.get(gate).plugin === plugin));
    const loadsAlways = `${name} loads in every project, so a build made where it was on fails to load the module where it is off: load ${name} from the core only where a module of that plugin loads (as EngineWirePCG), move the code into a bridge plugin, or reach the plugin by reflection`;
    for (const dep of deps) {
      if (names.includes(dep.name) || coreLinks.has(dep.name)) continue;
      const guard = dep.guarded ? expandGuard(dep.guard, text) : '';
      const found = modules?.get(dep.name);
      if (!modules) {
        const named = guardPlugins(guard).filter((plugin) => !required.has(plugin));
        if (!dep.guarded) {
          if (!gates) unclassified.push(`${name} -> ${dep.name}`);
        } else if (named.length && !named.some((plugin) => gatedOn(plugin, dep.name))) {
          violations.push(`${name} -> ${dep.name}: linked behind a build-time check of the optional engine plugin ${named.join(' or ')} only; ${loadsAlways}`);
        } else if (!named.length && !gates) unclassified.push(`${name} -> ${dep.name} (guarded)`);
      } else if (!found) {
        if (!dep.guarded) violations.push(`${name} -> ${dep.name}: no such module in the engine`);
      } else if (found.kind === 'plugin' && !reached.has(found.plugin) && !guardedByReach(guard, found.plugin, dep.name)) {
        violations.push(`${name} -> ${dep.name}: links the engine plugin ${found.plugin}, which EngineWire.uplugin does not list (UBT warns; move the actions into a bridge plugin that lists it)`);
      } else if (found.kind === 'plugin' && !required.has(found.plugin)) {
        // A module loaded only where the plugin's module loads may link it outright (EngineWireValidation, whose
        // validator class UHT cannot compile out).
        if (!dep.guarded && gatedOn(found.plugin, dep.name)) continue;
        if (!dep.guarded) violations.push(`${name} -> ${dep.name}: links the optional engine plugin ${found.plugin} unguarded (guard it in the Build.cs, or reach it by reflection)`);
        else if (!PRESENCE.test(guard)) violations.push(`${name} -> ${dep.name}: links the optional engine plugin ${found.plugin} behind a guard that checks no plugin or module (${dep.guard}): guard it with EngineWirePluginState.Enabled or a FeatureDetection.json row`);
        else if (!gatedOn(found.plugin, dep.name)) violations.push(`${name} -> ${dep.name}: links the optional engine plugin ${found.plugin} behind a build-time guard only; ${loadsAlways}`);
      }
    }
  }

  const bridges = existsSync(pluginsRoot) ? readdirSync(pluginsRoot, { withFileTypes: true })
    .filter((entry) => entry.isDirectory() && entry.name.startsWith(CORE) && entry.name !== CORE && existsSync(join(pluginsRoot, entry.name, `${entry.name}.uplugin`)))
    .map((entry) => ({ name: entry.name, descriptor: JSON.parse(readFileSync(join(pluginsRoot, entry.name, `${entry.name}.uplugin`), 'utf8')) }))
    .filter((bridge) => (bridge.descriptor.Plugins ?? []).some((ref) => ref.Name === CORE)) : [];
  for (const { name, descriptor: bridge } of bridges) {
    if (bridge.EnabledByDefault !== false) violations.push(`${name}: a bridge plugin must be off by default (EnabledByDefault false), or it turns its plugin on in every project`);
    if ((descriptor.Plugins ?? []).some((ref) => ref.Name === name)) violations.push(`${name}: EngineWire.uplugin references its bridge plugin, which turns it and its plugin on everywhere`);
    const bridgeReached = new Set([...reached, ...reachedPlugins(bridge.Plugins ?? [], modules?.references)]);
    for (const module of bridge.Modules ?? []) {
      if (!EDITOR_ONLY.has(module.Type)) violations.push(`${module.Name}: module type ${module.Type} is built into game targets (Shipping); EngineWire modules are editor-only`);
      const build = join(pluginsRoot, name, 'Source', module.Name, `${module.Name}.Build.cs`);
      if (!modules || !existsSync(build)) continue;
      for (const dep of buildDependencies(readFileSync(build, 'utf8'))) {
        const found = modules.get(dep.name);
        if (found?.kind === 'plugin' && !bridgeReached.has(found.plugin)) {
          violations.push(`${module.Name} -> ${dep.name}: links the engine plugin ${found.plugin}, which ${name}.uplugin does not list`);
        }
      }
    }
  }
  return { packs: [...packs].sort(), bridges: bridges.map((bridge) => bridge.name), violations, unclassified };
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const at = process.argv.indexOf('--engine');
  const engineRoot = at > 0 ? process.argv[at + 1] : process.env.UNREAL_ENGINE_ROOT || undefined;
  const { packs, bridges, violations, unclassified } = checkTiers({ engineRoot });
  console.log(`L3 packs: ${packs.join(', ')}`);
  console.log(`Bridge plugins: ${bridges.join(', ') || 'none'}`);
  if (unclassified.length) console.log(`Not classified without an engine (pass --engine): ${unclassified.join(', ')}`);
  for (const violation of violations) console.error(`::error::${violation}`);
  console.log(violations.length ? `${violations.length} module rule violation(s).` : 'Module rules hold.');
  process.exit(violations.length ? 1 : 0);
}
