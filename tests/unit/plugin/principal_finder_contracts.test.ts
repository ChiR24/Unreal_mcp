/**
 * Source contracts for the actor finders a path-restricted principal goes through.
 *
 * Foundation's finders (FindActorByNameInWorldForMcp, FindActorOfClassForMcp) leave out an actor whose level lies
 * outside the caller's allowed prefixes. A domain that matched a label in a loop of its own, or found an actor by
 * FindObject anywhere in memory, let such a caller change actors of any level. Each site below either calls a shared
 * finder or asks McpCapabilityPrincipal::ActiveRequestPermitsObject itself, and its private loop is gone.
 */

import { readFileSync, readdirSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { isTestSource } from './plugin-contract-fixtures.js';

const plugins = resolve(process.cwd(), 'plugins');
const privateRoot = resolve(plugins, 'EngineWire/Source/EngineWire/Private');
const code = (file: string): string =>
  readFileSync(resolve(privateRoot, file), 'utf8')
    .replace(/\/\*[\s\S]*?\*\//gu, '')
    .replace(/^[ \t]*\/\/.*$/gmu, '');
const RULE = 'McpCapabilityPrincipal::ActiveRequestPermitsObject';

// The character pack's sources and the bridge plugins it drives (the modular rig, RigLogic and Texture Graph bridges),
// tests left out.
const CHARACTER_ROOTS = [
  'EngineWire/Source/EngineWireCharacter/',
  'EngineWire/Source/EngineWireModularRig/',
  'EngineWireRigLogic/Source/',
  'EngineWireTextureGraph/Source/',
];
const characterSources = (): string[] =>
  readdirSync(plugins, { recursive: true, encoding: 'utf8' })
    .map((file) => file.replaceAll('\\', '/'))
    .filter((file) => CHARACTER_ROOTS.some((root) => file.startsWith(root)))
    .filter((file) => /\.(cpp|h)$/u.test(file))
    .filter((file) => !/\/(Intermediate|Binaries|ThirdParty|Generated)\//u.test(file))
    .filter((file) => !isTestSource(file));
const stripAll = (source: string): string => source.replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');

// The loops a TActorIterator drives: each for header with its body (a braced block, or one statement), and the name of
// its iterator.
interface ActorLoop {
  loop: string;
  it: string;
}
const actorLoops = (text: string): ActorLoop[] => {
  const loops: ActorLoop[] = [];
  for (const found of text.matchAll(/for\s*\(\s*(?:const\s+)?TActorIterator<[^;]*?>\s+(\w+)\b/gu)) {
    let at = text.indexOf('(', found.index);
    for (let depth = 0; at < text.length; at++) {
      if (text[at] === '(') depth++;
      else if (text[at] === ')' && --depth === 0) break;
    }
    let end = at + 1;
    while (/\s/u.test(text[end] ?? '')) end++;
    const braced = text[end] === '{';
    for (let depth = 0; end < text.length; end++) {
      const c = text[end];
      if (c === '(' || c === '{') depth++;
      else if ((c === ')' || c === '}') && --depth === 0 && braced) break;
      else if (c === ';' && depth === 0 && !braced) break;
    }
    loops.push({ loop: text.slice(found.index, end + 1), it: found[1] ?? 'It' });
  }
  return loops;
};

// An actor matched by its label or name through the loop's iterator It: what a caller names it by.
const nameMatch = (it: string): RegExp =>
  new RegExp(
    [
      String.raw`(?:\b${it}->(?:GetActorLabel|GetActorNameOrLabel|GetName|GetFName|GetPathName)\(\)|LabelOf\(\*\*${it}\))\s*(?:==|!=|\.Equals\()`,
      String.raw`(?:==|!=)\s*\b${it}->(?:GetActorLabel|GetActorNameOrLabel|GetName|GetFName|GetPathName)\(\)`,
      String.raw`Contains\(\s*\b${it}->(?:GetActorLabel|GetActorNameOrLabel|GetName|GetFName)\(\)\s*\)`,
    ].join('|'),
    'u',
  );

// The rule's answer leaving the iterator's actor out before the loop picks it: `if (!Rule(*It)) continue;` (other
// conditions may follow, OR'ed), ahead of any name match. A call whose answer is ignored guards nothing.
const ruleSkips = (it: string): RegExp =>
  new RegExp(String.raw`if\s*\(\s*!\s*McpCapabilityPrincipal::ActiveRequestPermitsObject\(\s*\*${it}\s*\)\s*(?:\|\|[^;{]*)?\)\s*continue\s*;`, 'u');

// A loop that picks an actor by name without the rule's answer leaving out the actors the caller may not touch.
const unchecked = ({ loop, it }: ActorLoop): boolean => {
  const named = nameMatch(it).exec(loop);
  if (!named) return false;
  const guard = ruleSkips(it).exec(loop);
  return !guard || guard.index > named.index;
};

describe('actor finders keep a path-restricted caller inside its prefixes', () => {
  it('the character pack and its bridges match a named actor only through the finders or the rule', () => {
    // A loop over the world's actors that picks one by its label or name hands a caller an actor of any level, and
    // answers "not found" only for those missing from every level: the character pack and the bridge plugins it drives
    // are held to the shared finders (FindActorByNameInWorldForMcp, FindActorOfClassForMcp) as the core module is, or
    // ask the rule inside the loop.
    const raw: string[] = [];
    const files = characterSources();
    expect(files.length).toBeGreaterThan(100);
    for (const file of files) {
      const text = stripAll(readFileSync(join(plugins, file), 'utf8'));
      const open = actorLoops(text).filter(unchecked);
      if (open.length > 0) raw.push(`${file}: ${open.length}`);
    }
    expect(raw).toEqual([]);
  });

  it('the loop check refuses an unchecked loop whatever its iterator is called, and a rule call whose answer is ignored', () => {
    const verdicts = (source: string): boolean[] => actorLoops(source).map(unchecked);
    const pick = 'if (Actor->GetActorLabel() == Name) return *Actor;';
    expect(verdicts(`for (TActorIterator<AActor> Actor(World); Actor; ++Actor) { ${pick} }`)).toEqual([true]);
    expect(verdicts(`for (TActorIterator<AActor> It(World); It; ++It) { ${RULE}(*It); if (It->GetActorLabel() == Name) return *It; }`)).toEqual([true]);
    expect(verdicts(`for (TActorIterator<AActor> It(World); It; ++It) { if (It->GetActorLabel() == Name) { if (!${RULE}(*It)) continue; return *It; } }`)).toEqual([true]);
    expect(verdicts(`for (TActorIterator<AActor> Actor(World); Actor; ++Actor) { if (!${RULE}(*Actor)) continue; ${pick} }`)).toEqual([false]);
    expect(verdicts(`for (TActorIterator<AActor> It(World); It; ++It) { if (!${RULE}(*It) || !It->IsA(AStaticMeshActor::StaticClass())) continue; if (It->GetActorLabel() == Name) return *It; }`)).toEqual([false]);
    expect(verdicts('for (TActorIterator<AActor> It(World); It; ++It) Count++;')).toEqual([false]);
  });

  it('Geometry finds its actors through the shared class finder', () => {
    expect(code('Domains/Geometry/McpGeometryHandlers.h')).not.toContain('FindGeometryActor');
    for (const file of [
      'Domains/Geometry/Modeling/McpGeometryBooleans.cpp',
      'Domains/Geometry/Modeling/McpGeometryCurveBridge.cpp',
      'Domains/Geometry/Support/McpGeometryActorSupport.cpp',
      'Domains/Geometry/Support/McpGeometryUndo.cpp',
    ]) {
      expect(code(file), file).toContain('FindActorOfClassForMcp<');
    }
  });

  it('LOD settings ask the rule for the actor and for the mesh asset they save', () => {
    const lod = code('Domains/Geometry/Mesh/McpGeometryLodOperations.cpp');
    expect(lod).toContain(`${RULE}(*It)`);
    expect(lod).toContain(`${RULE}(Mesh)`);
    expect(lod).toContain('PATH_NOT_PERMITTED');
  });

  it('sites that walk the world for an unnamed or labelled target ask the rule', () => {
    for (const file of [
      'Domains/GameFramework/McpGameFrameworkPlayerFlow.cpp',
      'Domains/Landscape/McpLandscapeLookup.cpp',
      'Domains/Lighting/McpLightingSky.cpp',
      '../../EngineWirePCG/Private/McpPCGWorld.cpp',
      'Domains/Performance/Budget/McpFrameBudgetKnobs.cpp',
      'Domains/Render/McpRenderSupport.h',
      'Domains/Render/McpRenderReflectResolve.cpp',
      'Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.cpp',
      'Foundation/Render/McpPostProcessVolumeResolution.cpp',
    ]) {
      expect(code(file), file).toContain(RULE);
    }
  });

  it('the landscape lookups are one finder that never loads a level to look', () => {
    const lookup = code('Domains/Landscape/McpLandscapeLookup.cpp');
    expect(lookup).not.toContain('FindLandscapeForEdit');
    expect(lookup).not.toContain('StaticLoadObject');
  });

  it('no finder takes an actor from anywhere in memory by FindObject', () => {
    for (const file of [
      'Domains/Render/McpRenderSupport.h',
      'Domains/Performance/McpPerfActorMergeSupport.cpp',
      'Domains/Performance/McpPerfActorMerge.cpp',
    ]) {
      expect(code(file), file).not.toMatch(/FindObject<AActor>\(nullptr/u);
    }
  });

  it('describe and invoke of a reflected function pick their object through one principal-checked resolver', () => {
    const api = code('Domains/ControlEditor/McpEditorReflectedApi.cpp');
    expect(api).toContain('UObject* McpFindReflectedInstance(const FString& ClassName)');
    expect(api).toContain('!Candidate->IsTemplate()');
    expect(api).toContain(`${RULE}(Candidate)`);
    const invoke = code('Domains/ControlEditor/McpEditorReflectedInvoke.cpp');
    expect(invoke).toContain('McpFindReflectedInstance(ClassName)');
    expect(invoke).not.toContain('TObjectIterator');
  });

  it('nav links, nav areas, morph targets, volumes and merges go through the shared finders', () => {
    expect(code('Domains/Navigation/McpNavPrivate.h')).not.toContain('FindNavLinkProxyByName');
    expect(code('Domains/Navigation/McpNavLinks.cpp')).toContain('FindActorOfClassForMcp<ANavLinkProxy>');
    expect(code('Domains/Navigation/McpNavModifiers.cpp')).not.toContain('TActorIterator<AActor>');
    expect(code('Domains/Skeleton/MorphTargets/McpSkeletonMorphTargetQueries.cpp')).toContain('FindActorByNameInWorldForMcp(');
    const volumes = code('Domains/Volume/McpVolumeWorldResolve.cpp');
    expect(volumes).toContain('FindActorByNameInWorldForMcp(');
    expect(volumes).not.toContain('EndsWith(');
    expect(code('Domains/Performance/McpPerfActorMerge.cpp')).toContain('FindActorByNameInWorldForMcp(');
  });

  it('set_property turns an actor name into a path only for an actor the caller may see', () => {
    // McpActorAnsweringTo searches every level for every caller (spawn's name-taken check): resolved through it, a
    // refused write named the full path of an actor in a level outside the caller's prefixes.
    const refs = code('Domains/Property/McpPropActorRefs.cpp');
    expect(refs).toContain('FindActorByNameInWorldForMcp(');
    expect(refs).not.toContain('McpActorAnsweringTo(');
    // A list element the engine's text import resolves after the loader refused it is held to the same rule.
    expect(code('Foundation/BridgeHelpers/Properties/McpPropApplyArrays.h')).toContain(`${RULE}(Object)`);
  });
});
