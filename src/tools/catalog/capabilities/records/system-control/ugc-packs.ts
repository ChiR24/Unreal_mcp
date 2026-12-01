/**
 * UGC pack records (2 actions), answered by the EngineWireOnline domain pack
 * (plugins/EngineWire/Source/EngineWireOnline/Private/Ugc/): verify_ugc_pack, make_ugc_pack.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const PT = 'system_control';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const STRINGS = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const str = (description: string): JsonObject => ({ type: 'string', description });

const PROBLEMS = 'not_project_plugin, not_content_plugin, code_module, engine_mismatch, dependency_not_in_game, undeclared_dependency, editor_only_content, broken_reference, game_references_pack, redirector, game_feature_data_missing, empty_pack';
const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: the pack cooks on its own and the shipped game can mount and load it.' },
  problems: ROWS(`Each problem: check (${PROBLEMS}), count, text, at (packages or plugins).`),
  notes: ROWS('Worth knowing: unsaved_assets, no_release_base; check, count, text, at.'),
  pluginName: str('The pack.'),
  mountedContentPath: str('Its content root (/Name/).'),
  gameFeature: { type: 'boolean', description: 'A game feature pack (activated by the Game Features subsystem).' },
  packages: { type: 'number', description: 'Packages in the pack.' },
  dependencies: STRINGS('Plugins its descriptor lists.'),
  pluginsUsed: STRINGS('Plugins its content uses.'),
  release: str('The game release the pack cooks against (the newest in Releases/, else the pack\'s version).'),
  packageWith: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The DLC cook of the pack: system_control package_project arguments (dlcName, basedOnReleaseVersion).' },
  releaseWith: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'When Releases/ has none: the package_project arguments of the game release the pack is cooked against (releaseVersion).' },
};

export const UGC_PACK_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: PT, action: 'verify_ugc_pack', domain: 'project', family: 'plugin',
    topics: ['mod pack check', 'ugc pack', 'dlc plugin', 'modding content plugin', 'can this plugin ship as a mod', 'game feature mod'],
    summary: 'Check a project plugin as a mod or DLC pack: a content plugin cooked on its own against a release of the game (BuildCookRun -DLCName -BasedOnReleaseVersion) and mounted by the shipped game. Problems: not a project plugin, no content, code modules (a shipped game loads no new code), EngineVersion the engine refuses, dependencies the game lacks, plugins its content uses but its descriptor does not list, content using editor-only code, references to missing packages, game content hard-referencing the pack (the game would need the pack), redirectors, a game feature pack without its GameFeatureData, nothing in it. Notes unsaved assets and a missing game release. Answers the package_project arguments of the cooks too (packageWith, releaseWith). Changes nothing.',
    whenToUse: ['Before cooking or handing out a mod, DLC or UGC pack: will it ship alone and load in the released game.'],
    whenNotToUse: ['Making the plugin (create_plugin); filling it with game assets (make_ugc_pack); a plugin that ships inside the game build.'],
    inputProps: { pluginName: str('The pack: an enabled plugin of this project.') },
    required: ['pluginName'],
    outputProps: CHECKS, outputRequired: ['verdict', 'pluginName'],
    effect: 'read', costLatency: 'interactive',
    exampleInput: { action: 'verify_ugc_pack', pluginName: 'ForestKit' },
    exampleOutput: { success: true, message: 'UGC pack ForestKit checked (12 packages): ok.', verdict: 'ok', pluginName: 'ForestKit', packages: 12, packageWith: { action: 'package_project', platform: 'Win64', configuration: 'Shipping', dlcName: 'ForestKit', basedOnReleaseVersion: '1.0', build: false } },
  }),
  buildCoreRecord({
    parentTool: PT, action: 'make_ugc_pack', domain: 'project', family: 'plugin',
    topics: ['make mod pack', 'move content into dlc', 'package assets as ugc', 'copy assets into plugin', 'self contained content plugin'],
    summary: 'Fill a mod or DLC pack (a content plugin of the project; create_plugin makes one): the game assets asked for (/Game/...) are copied into it with the game content they hard-reference, at the same paths under the pack\'s root, as the editor\'s Advanced Copy does: references between the copies point at the copies, the game\'s own assets stay as they are. Then every plugin the pack\'s content uses is listed among its descriptor\'s dependencies (declareDependencies, default true), and the pack is checked as verify_ugc_pack does. With no assets it only lists the dependencies and checks. A copy whose place in the pack is taken is DESTINATION_EXISTS and nothing is copied.',
    whenToUse: ['Game content should ship as a separate mod, DLC or UGC pack, self-contained.'],
    whenNotToUse: ['Moving content between folders of the game (manage_asset move); checking a pack someone made (verify_ugc_pack).'],
    inputProps: {
      pluginName: str('The pack: a content plugin of this project.'),
      assets: { type: 'array', items: { type: 'string' }, description: 'Game assets (/Game/...) to copy into the pack.' },
      includeDependencies: { type: 'boolean', description: 'Also copy the game content they hard-reference (default true).' },
      declareDependencies: { type: 'boolean', description: 'List the plugins the pack\'s content uses in its descriptor (default true).' },
    },
    required: ['pluginName'],
    outputProps: { ...CHECKS, copied: ROWS('Each copy: from, to.'), dependenciesAdded: STRINGS('Plugins added to the descriptor.') },
    outputRequired: ['verdict', 'copied'],
    effect: 'write', costLatency: 'interactive',
    exampleInput: { action: 'make_ugc_pack', pluginName: 'ForestKit', assets: ['/Game/Forest/BP_Tree'] },
    exampleOutput: { success: true, message: 'UGC pack ForestKit filled (3 copied, 1 dependencies added): ok.', verdict: 'ok', copied: [{ from: '/Game/Forest/BP_Tree', to: '/ForestKit/Forest/BP_Tree' }], dependenciesAdded: ['Niagara'] },
  }),
];
