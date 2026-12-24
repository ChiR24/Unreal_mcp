/**
 * Mutable records: verify_customizable_object (a customizable object compiled and its instances generated for the
 * default, every option and pairs of options) and make_customizable_object (a customizable object authored from a
 * skeletal mesh with a mesh parameter and a look switching materials), answered by the EngineWireCharacter domain pack
 * (plugins/EngineWire/Source/EngineWireCharacter/Private/Mutable/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'mutable';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });

const SWEEP: Record<string, JsonObject> = {
  maxInstances: { type: 'integer', minimum: 1, maximum: 1024, description: 'At most this many instances: the default, each option alone, then option pairs (default 64).' },
  maxTriangles: { type: 'integer', minimum: 0, description: 'An instance over this many triangles (LOD 0, all components) is over_budget (default 0: no limit).' },
  maxBones: { type: 'integer', minimum: 0, description: 'An instance over this many bones is over_budget (default 0: no limit).' },
  maxMaterials: { type: 'integer', minimum: 0, description: 'An instance over this many material sections is over_budget (default 0: no limit).' },
  slowMs: { type: 'number', minimum: 1, description: 'An instance that takes longer to generate is noted slow_update (default 2000).' },
  timeoutSeconds: { type: 'number', minimum: 5, maximum: 1800, description: 'Stop generating after this long and answer with what was made (default 120).' },
};

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'partial', 'problems'], description: 'ok: no problem found (notes may remain). partial: none among the instances generated, but some option pairs were not (pairs_not_covered: raise maxInstances or timeoutSeconds).' },
  problems: ROWS('Each problem: check (compile_failed, generation_failed, empty_mesh, dead_option, over_budget), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: compile_warnings, slow_update, unswept (parameters with no options to step), pairs_not_covered; check, count, text, at.'),
  objectPath: STR('The customizable object.'),
  choices: ROWS('One per enum or bool parameter: parameter, type, options, default.'),
  instances: NUM('Instances generated.'),
  optionPairs: NUM('Pairs of options of two choices.'),
  pairsCovered: NUM('Pairs generated together.'),
  rows: ROWS('One per instance: instance (the options picked), result (Success, Warning or the engine\'s error), triangles, vertices, bones, materials, ms, and look (per component: triangles/vertices and the materials drawn, overrides and overlay), the fingerprint dead_option compares.'),
};

export const MUTABLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_customizable_object`, action: 'verify_customizable_object', family: F,
    topics: ['check mutable character', 'customizable object options', 'character customization test', 'mutable instance fails', 'customization option does nothing'],
    summary: 'Check a Mutable customizable object as players meet it: compiled now (compile_failed with the compiler\'s errors; its warnings are notes), then instances generated for the default, for every option of every enum and bool parameter alone, and for pairs of options of two parameters not yet seen together, up to maxInstances (pairs_not_covered notes the rest). An instance Mutable fails to generate (generation_failed), one with no triangles (empty_mesh), an option whose instance looks exactly like the default (same meshes, sizes and materials: dead_option) and an instance over maxTriangles, maxBones or maxMaterials (over_budget) are problems; slow instances and parameters with nothing to step through (floats, colours, textures, meshes: unswept) are notes. One row per instance.',
    whenToUse: ['A character customization should be checked before it ships: broken or invisible combinations, options that do nothing, budgets.'],
    whenNotToUse: ['A customizable object should be made (make_customizable_object).'],
    inputProps: { objectPath: STR('The customizable object.'), ...SWEEP },
    required: ['objectPath'],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'long-running', resources: 'high', editorStates: ['edit'], plugins: ['Mutable'], behavior: { longRunning: true },
    exampleInput: { action: 'verify_customizable_object', objectPath: '/Game/Characters/CO_Hero', maxTriangles: 60000 },
    exampleOutput: { success: true, message: 'CO_Hero: 24 instances of 4 choices; problems.', verdict: 'problems', problems: [{ check: 'dead_option', count: 1, text: 'Options that change nothing from the default: the choice is offered but does nothing.', at: ['Gloves=Leather looks the same as Gloves=None'] }], instances: 24 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_customizable_object`, action: 'make_customizable_object', family: F,
    topics: ['make mutable character', 'create customizable object', 'character customization from mesh', 'mutable material options'],
    summary: 'Make a Mutable customizable object from a skeletal mesh, authored on its graph as the Customizable Object editor does it: a skeletal mesh component (componentName, default Body) whose mesh Mutable builds from the sections of a skeletal mesh parameter (meshParameter, default BodyMesh, the mesh by default), each section drawn with the mesh\'s own material (the engine default where it has none) or, with looks, switched by an enum parameter (lookParameter, default Look) between copies drawn with each look\'s material. The object is saved at objectPath (default the mesh\'s path plus _CO, made unique if taken), compiled and swept as verify_customizable_object sweeps, and answers with that verdict. Refused with ASSET_NOT_FOUND, INVALID_ARGUMENT, BUILD_FAILED (this engine\'s Mutable editor lacks a node or refuses a wire), PIE_ACTIVE, MUTABLE_NOT_BUILT (the EngineWireMutable bridge plugin is off: enable_plugin Mutable turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s Mutable predates the API the pack builds on).',
    whenToUse: ['A character should get customization options to build on, or a customization pipeline should be tested end to end.'],
    whenNotToUse: ['An existing customizable object should be checked (verify_customizable_object).'],
    inputProps: {
      meshPath: STR('The skeletal mesh the character is made of.'),
      objectPath: STR('Where to save the customizable object (/Game/...).'),
      componentName: STR('The component\'s name (default Body).'),
      meshParameter: STR('The skeletal mesh parameter\'s name (default BodyMesh).'),
      lookParameter: STR('The look parameter\'s name (default Look).'),
      looks: { type: 'array', items: { type: 'object', additionalProperties: false, properties: { name: { type: 'string' }, material: { type: 'string' } }, required: ['name', 'material'] }, description: 'The look options in order (the first is the default), each a name and the material every section is drawn with.' },
      ...SWEEP,
    },
    required: ['meshPath'],
    outputProps: { ...CHECKS, saved: { type: 'boolean', description: 'The object was saved.' } },
    outputRequired: ['verdict', 'objectPath'],
    effect: 'write', latency: 'long-running', resources: 'high', editorStates: ['edit'], plugins: ['Mutable'], behavior: { idempotency: 'non-idempotent', longRunning: true },
    exampleInput: { action: 'make_customizable_object', meshPath: '/Game/Hero/SK_Hero', looks: [{ name: 'Plain', material: '/Game/Hero/M_Plain' }, { name: 'Gold', material: '/Game/Hero/M_Gold' }] },
    exampleOutput: { success: true, message: 'SK_Hero_CO: 2 instances of 1 choices; ok.', verdict: 'ok', objectPath: '/Game/Hero/SK_Hero_CO.SK_Hero_CO', instances: 2, saved: true },
  }),
];
