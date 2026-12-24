/**
 * Shared JSON-Schema property fragments for manage_level records.
 *
 * Mirrors the canonical manage-level-tool.ts input schema descriptions so
 * each record's closed input schema stays aligned with the public tool
 * contract. Property-only module; no records are constructed here.
 */
import type { JsonObject } from '../../model.js';
import { str, bool, num } from '../shared/schema-props.js';
import {
  LIGHT_AIM_TEXT, LIGHT_CLASS_TEXT, LIGHT_COLOR_WITH_PROPERTIES_TEXT, LIGHT_INTENSITY_TEXT, LIGHT_LOCATION_TEXT, LIGHT_PROPERTIES_TEXT,
  LIGHT_TYPE_TEXT,
} from '../shared/light-text.js';

type Prop = JsonObject;

const arrStr = (description: string): Prop => ({ type: 'array', items: { type: 'string' }, description });

export const P = {
  levelPath: str('Level asset path (e.g. /Game/Maps/Demo).'),
  openLevelPath: str('The level you expect to be open in the editor; the call is refused when another level is open, instead of saving the wrong one.'),
  levelName: str('Level name identifier.'),
  savePath: str('Path to save the level asset.'),
  destinationPath: str('Destination path for move/copy.'),
  sourcePath: str('Source path for import/move/copy.'),
  exportPath: str('Export file path.'),
  packagePath: str('Package path for import.'),
  subLevelPath: str('Sub-level asset path to add as a streaming child.'),
  targetPath: str('Alias of destinationPath.'),
  parentLevel: str('Level the sub-level belongs to; it must be the level open in the editor, or the call is refused (load it first).'),
  streamingMethod: str('Streaming method: Blueprint or AlwaysLoaded.'),
  streaming: bool('Stream the level into the open level as a sub-level (like add_sublevel) instead of replacing it.'),
  shouldBeLoaded: bool('Whether the level should be loaded.'),
  shouldBeVisible: bool('Whether the level should be visible.'),
  saveDirtyPackages: bool('Save dirty packages before the operation.'),
  newName: str('New name for the level asset.'),
  overwrite: bool('Overwrite if the destination already exists.'),
  lightClass: str(LIGHT_CLASS_TEXT),
  lightProperties: { type: 'object', description: LIGHT_PROPERTIES_TEXT, additionalProperties: true, 'x-unreal-reflection-boundary': true } as Prop,
  lightType: str(LIGHT_TYPE_TEXT),
  name: str('Light actor name.'),
  intensity: num(LIGHT_INTENSITY_TEXT),
  color: { type: 'array', items: { type: 'number' }, description: `Light color [r, g, b] or [r, g, b, a]. ${LIGHT_COLOR_WITH_PROPERTIES_TEXT}` } as Prop,
  location: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false, description: LIGHT_LOCATION_TEXT } as Prop,
  rotation: { type: 'object', description: `Actor rotation {pitch, yaw, roll} or {x, y, z, w}. ${LIGHT_AIM_TEXT}`, additionalProperties: true, 'x-unreal-reflection-boundary': true, properties: { pitch: { type: 'number' }, yaw: { type: 'number' }, roll: { type: 'number' } } } as Prop,
  quality: str('Lighting build quality: Preview, Medium, High, or Production.'),
  useWorldPartition: bool('Create the level with World Partition enabled.'),
  metadata: { type: 'object', description: 'Metadata key/value pairs to write.', additionalProperties: true, 'x-unreal-reflection-boundary': true } as Prop,
  gameMode: str('GameMode override for the level. Accepts the Blueprint asset path or its generated _C class path.'),
  killZ: num('Z height below which actors are destroyed.'),
  gravityZ: num('World gravity along Z; setting it also enables the global gravity override.'),
  timeDilation: num('Global time dilation multiplier for the level.'),
  enableWorldBoundsChecks: bool('Whether actors leaving the world bounds are culled.'),
  appliedSettings: arrStr('Names of the world settings actually written by this call.'),
} as const;

// McpChangeJournal::UnsavedBy: whose change each unsaved package holds. Two apps sharing one editor saw a level listed as
// unsaved and could not tell whether it held their own change, another app's, or the user's.
export const UNSAVED_BY = {
  type: 'array',
  items: {
    type: 'object',
    properties: {
      package: str('The package, as unsavedPackages names it.'),
      kind: { type: 'string', enum: ['level', 'actor', 'asset'], description: 'level, actor (a package a World Partition level keeps one actor or object in) or asset.' },
      inOpenLevel: bool('level and actor only: whether it is the open level, one of its loaded sublevels, or a package of one of them.'),
      level: str('actor only, when its level is open: the level it belongs to.'),
      journalled: bool('False when no change made since it was last saved or opened was kept: the engine\'s own doing (a compile that reinstanced placed actors, derived data) or a change from before the editor started.'),
      clients: arrStr('The clients whose calls through this server changed it since it was last saved or opened, by identity: legacy or legacy-store for the project\'s own token (set in the settings, or the file the editor writes), loopback for a local caller that sent none, scoped:<profile> for a scoped token, or a remote app\'s sign-in.'),
      byYou: bool('Whether the client asking is one of them.'),
      byUser: bool('Whether someone changed it in the editor itself since then.'),
      lastClient: str('The client whose call changed it last.'),
      lastAction: str('That call.'),
    },
    required: ['package', 'kind', 'journalled', 'clients', 'byUser'],
    additionalProperties: false,
  },
  description: 'One row per package of unsavedPackages, in the same order: whose unsaved change it holds. A package another client or the user changed (byYou false) is theirs to save or drop: saveDirtyPackages and discardUnsaved act on it too, except for a caller held to content paths, which is told of, saves and drops only its own (another team\'s unsaved level still refuses its load).',
} as const;
