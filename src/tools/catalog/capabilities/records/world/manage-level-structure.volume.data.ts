/**
 * Level-structure volume records, grounded in HandleManageVolumesAction
 * (Domains/Volume/McpVolumeHandlers.cpp).
 *
 * Creation is ONE record, `create_volume`, standing for the 17 volume classes
 * the native Volume domain spawns, which used to be 23 actions (17 create_* plus
 * the 6 add_* variants that attach to an actor when actorPath is present).
 * `volumeClass` selects the bridge action through routing.dispatchBy, and every
 * former name stays callable as a folded legacy pair whose pins supply the class
 * it implied; add_* falls back to create_* when no actorPath is given. The other
 * five records manage existing volumes (extent, bounds, properties, removal,
 * listing). All are editor-state 'edit'.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildWorldRecord, type FoldedActionSpec } from './builder.js';
import { P } from './properties.js';

const F = 'volume';
const VOLUME_PRIORITY = { type: 'number', description: 'Priority where volumes overlap (PhysicsVolume, PostProcessVolume).' };
const T = 'manage_level_structure';

/**
 * Volume class -> bridge action. Where an add_* action exists it is the
 * target, because it attaches to actorPath when present and creates otherwise.
 */
const VOLUME_CLASS_ACTIONS = {
  TriggerVolume: 'add_trigger_volume',
  TriggerBox: 'create_trigger_box',
  TriggerSphere: 'create_trigger_sphere',
  TriggerCapsule: 'create_trigger_capsule',
  BlockingVolume: 'add_blocking_volume',
  KillZVolume: 'add_kill_z_volume',
  PainCausingVolume: 'create_pain_causing_volume',
  PhysicsVolume: 'add_physics_volume',
  AudioVolume: 'create_audio_volume',
  ReverbVolume: 'create_reverb_volume',
  CullDistanceVolume: 'add_cull_distance_volume',
  PrecomputedVisibilityVolume: 'create_precomputed_visibility_volume',
  LightmassImportanceVolume: 'create_lightmass_importance_volume',
  NavMeshBoundsVolume: 'create_nav_mesh_bounds_volume',
  NavModifierVolume: 'create_nav_modifier_volume',
  CameraBlockingVolume: 'create_camera_blocking_volume',
  PostProcessVolume: 'add_post_process_volume',
} as const;

type VolumeClass = keyof typeof VOLUME_CLASS_ACTIONS;

/**
 * What each class reads beyond the parameters every class takes (volumeName, location, rotation, save): the handler's
 * own table, McpVolumeParamsByClass in Domains/Volume/McpVolumeHandlers.cpp, which refuses a parameter the class would
 * ignore. A describe of one class lists these alone.
 */
const CLASS_PARAMS: Readonly<Record<VolumeClass, readonly string[]>> = {
  TriggerVolume: ['extent', 'actorPath'],
  TriggerBox: ['extent', 'boxExtent'],
  TriggerSphere: ['sphereRadius'],
  TriggerCapsule: ['capsuleRadius', 'capsuleHalfHeight'],
  BlockingVolume: ['extent', 'actorPath'],
  KillZVolume: ['extent', 'actorPath', 'killZHeight'],
  PainCausingVolume: ['extent', 'bPainCausing', 'damagePerSec'],
  PhysicsVolume: ['extent', 'actorPath', 'bWaterVolume', 'fluidFriction', 'terminalVelocity', 'priority'],
  AudioVolume: ['extent', 'bEnabled'],
  ReverbVolume: ['extent', 'bEnabled', 'reverbVolume', 'fadeTime'],
  CullDistanceVolume: ['extent', 'actorPath', 'cullDistances'],
  PrecomputedVisibilityVolume: ['extent'],
  LightmassImportanceVolume: ['extent'],
  NavMeshBoundsVolume: ['extent'],
  NavModifierVolume: ['extent'],
  CameraBlockingVolume: ['extent'],
  PostProcessVolume: ['extent', 'actorPath', 'priority', 'bEnabled', 'bUnbound', 'blendRadius', 'blendWeight', 'postProcessSettings'],
};
const DECLARED_BY: Record<string, string[]> = {};
for (const [volume, names] of Object.entries(CLASS_PARAMS)) {
  for (const name of names) (DECLARED_BY[name] ??= []).push(volume);
}

const AT = { x: 0, y: 0, z: 100 };
const BOX = { x: 200, y: 200, z: 100 };
const WIDE = { x: 5000, y: 5000, z: 1000 };
/** One call for each class, with the settings that class alone reads. */
const CLASS_EXAMPLES: Readonly<Record<VolumeClass, JsonObject>> = {
  TriggerVolume: { location: AT, extent: { x: 500, y: 500, z: 200 } },
  TriggerBox: { volumeName: 'Trigger_Door', location: AT, boxExtent: { x: 100, y: 100, z: 100 } },
  TriggerSphere: { volumeName: 'Trigger_Pickup', location: AT, sphereRadius: 150 },
  TriggerCapsule: { location: AT, capsuleRadius: 60, capsuleHalfHeight: 120 },
  BlockingVolume: { volumeName: 'Block_Ledge', location: AT, extent: { x: 300, y: 20, z: 200 } },
  KillZVolume: { killZHeight: -1000, extent: { x: 10000, y: 10000, z: 100 } },
  PainCausingVolume: { volumeName: 'Lava', location: AT, extent: BOX, bPainCausing: true, damagePerSec: 20 },
  PhysicsVolume: { volumeName: 'Water', location: AT, extent: BOX, bWaterVolume: true, fluidFriction: 0.3 },
  AudioVolume: { location: AT, extent: BOX },
  ReverbVolume: { volumeName: 'Reverb_Cave', location: AT, extent: BOX, reverbVolume: 0.5, fadeTime: 0.5 },
  CullDistanceVolume: { location: AT, extent: WIDE, cullDistances: [{ size: 100, cullDistance: 3000 }] },
  PrecomputedVisibilityVolume: { location: AT, extent: BOX },
  LightmassImportanceVolume: { location: AT, extent: WIDE },
  NavMeshBoundsVolume: { location: AT, extent: WIDE },
  NavModifierVolume: { location: AT, extent: BOX },
  CameraBlockingVolume: { location: AT, extent: BOX },
  PostProcessVolume: { volumeName: 'PP_Global', bUnbound: true, postProcessSettings: { exposureBias: 1, vignetteIntensity: 0.4 } },
};

/** Every former action name, pinned to the class it implied. */
const FOLDED: readonly FoldedActionSpec[] = [
  { action: 'create_trigger_volume', pins: { volumeClass: 'TriggerVolume' } },
  { action: 'add_trigger_volume', pins: { volumeClass: 'TriggerVolume' } },
  { action: 'create_trigger_box', pins: { volumeClass: 'TriggerBox' } },
  { action: 'create_trigger_sphere', pins: { volumeClass: 'TriggerSphere' } },
  { action: 'create_trigger_capsule', pins: { volumeClass: 'TriggerCapsule' } },
  { action: 'create_blocking_volume', pins: { volumeClass: 'BlockingVolume' } },
  { action: 'add_blocking_volume', pins: { volumeClass: 'BlockingVolume' } },
  { action: 'create_kill_z_volume', pins: { volumeClass: 'KillZVolume' } },
  { action: 'add_kill_z_volume', pins: { volumeClass: 'KillZVolume' } },
  { action: 'create_pain_causing_volume', pins: { volumeClass: 'PainCausingVolume' } },
  { action: 'create_physics_volume', pins: { volumeClass: 'PhysicsVolume' } },
  { action: 'add_physics_volume', pins: { volumeClass: 'PhysicsVolume' } },
  { action: 'create_audio_volume', pins: { volumeClass: 'AudioVolume' } },
  { action: 'create_reverb_volume', pins: { volumeClass: 'ReverbVolume' } },
  { action: 'create_cull_distance_volume', pins: { volumeClass: 'CullDistanceVolume' } },
  { action: 'add_cull_distance_volume', pins: { volumeClass: 'CullDistanceVolume' } },
  { action: 'create_precomputed_visibility_volume', pins: { volumeClass: 'PrecomputedVisibilityVolume' } },
  { action: 'create_lightmass_importance_volume', pins: { volumeClass: 'LightmassImportanceVolume' } },
  { action: 'create_nav_mesh_bounds_volume', pins: { volumeClass: 'NavMeshBoundsVolume' } },
  { action: 'create_nav_modifier_volume', pins: { volumeClass: 'NavModifierVolume' } },
  { action: 'create_camera_blocking_volume', pins: { volumeClass: 'CameraBlockingVolume' } },
  { action: 'create_post_process_volume', pins: { volumeClass: 'PostProcessVolume' } },
  { action: 'add_post_process_volume', pins: { volumeClass: 'PostProcessVolume' } },
];

/**
 * Old names advertised as aliases, so a caller who types one still finds this
 * record on both doors. The three trigger shapes are left out: their words are
 * geometry primitives ("box", "sphere", "capsule") and an alias hit on either
 * door's word matcher outranked manage_geometry.create_box for "create box
 * mesh". They stay callable as folded {tool, action} pairs and reachable by the
 * `volumeClass` selector, but a FORMER CAPABILITY ID for them does not resolve.
 * tests/unit/gateway-dispatch-by.test.ts pins both halves of that split.
 */
const SHAPE_NAMES = new Set(['create_trigger_box', 'create_trigger_sphere', 'create_trigger_capsule']);
const ADVERTISED_ALIASES = FOLDED.filter((entry) => !SHAPE_NAMES.has(entry.action)).map((entry) => `${T}.${entry.action}`);

const volumeClass: JsonObject = {
  type: 'string',
  enum: Object.keys(VOLUME_CLASS_ACTIONS),
  description: 'Volume class to spawn. Each class takes only its own parameters; one it would ignore is refused.',
};

const actorPath: JsonObject = {
  type: 'string',
  description:
    'Attach the new volume to this actor instead of placing it standalone: at the actor\'s place and named after it, unless location, rotation (in the world) or volumeName say otherwise. Honoured for TriggerVolume, '
    + 'BlockingVolume, KillZVolume, PhysicsVolume, CullDistanceVolume and PostProcessVolume. The volume is placed in the '
    + 'current level, which must be the actor\'s own (DIFFERENT_LEVELS otherwise: manage_level set_current_level first).',
};

export const LEVEL_VOLUME_RECORDS: readonly CapabilityRecordSource[] = [
  buildWorldRecord({
    parentTool: T, action: 'create_volume', dispatchAction: 'create_volume',
    folded: FOLDED,
    dispatchBy: {
      param: 'volumeClass', actions: VOLUME_CLASS_ACTIONS, declaredBy: DECLARED_BY,
      examples: Object.fromEntries(Object.entries(CLASS_EXAMPLES).map(([volume, example]) => [volume, { ...example, volumeClass: volume }])),
    },
    aliases: ADVERTISED_ALIASES,
    topics: ['create volume', 'trigger volume', 'trigger box', 'trigger sphere', 'trigger capsule', 'blocking volume', 'kill z volume', 'post process volume', 'kill zone', 'damage zone', 'death zone', 'lava kills the player'],
    family: F,
    summary: 'Place a volume of volumeClass in the editor level as a box brush: extent is half its size on each axis (each class has its own default), at location (default the origin) and rotation, labelled volumeName (default the class name). Each class reads only its own settings and refuses one it would ignore: pain (bPainCausing, damagePerSec), physics (fluidFriction, terminalVelocity, bWaterVolume, priority), audio (bEnabled), reverb (bEnabled, reverbVolume, fadeTime), cull distance (cullDistances), post-process (bEnabled, bUnbound, blendRadius, blendWeight, priority, postProcessSettings), KillZ (killZHeight); the trigger box, sphere and capsule take boxExtent, sphereRadius, or capsuleRadius and capsuleHalfHeight. actorPath attaches the volume to an actor instead (Trigger, Blocking, KillZ, Physics, CullDistance and PostProcess).',
    whenToUse: [
      'Any volume actor must be placed: trigger, blocking, kill-Z, pain, physics, audio, reverb, cull distance, '
      + 'precomputed visibility, Lightmass importance, nav bounds, nav modifier, camera blocking or post-process.',
    ],
    whenNotToUse: ['An existing volume must be resized or reconfigured; use set_volume_extent or set_volume_properties.'],
    inputProps: {
      volumeClass,
      volumeName: P.volumeName, location: { ...P.location, description: 'World location {x, y, z}; the world origin when omitted.' }, rotation: P.rotation, extent: P.extent, actorPath,
      boxExtent: P.boxExtent, sphereRadius: P.sphereRadius, capsuleRadius: P.capsuleRadius, capsuleHalfHeight: P.capsuleHalfHeight,
      bPainCausing: P.bPainCausing, damagePerSec: P.damagePerSec,
      fluidFriction: P.fluidFriction, terminalVelocity: P.terminalVelocity, bWaterVolume: P.bWaterVolume,
      bEnabled: P.bEnabled, reverbVolume: P.reverbVolume, fadeTime: P.fadeTime,
      cullDistances: P.cullDistances,
      bUnbound: P.bUnbound, blendRadius: P.blendRadius, blendWeight: P.blendWeight,
      priority: VOLUME_PRIORITY,
      killZHeight: { type: 'number', description: 'World Z of the kill plane (KillZVolume); sets the volume height.' },
      postProcessSettings: {
        type: 'object', additionalProperties: false,
        description: 'PostProcessVolume overrides: bloomEnabled, exposureBias, vignetteIntensity, saturation, contrast, gamma.',
        properties: { bloomEnabled: { type: 'boolean' }, exposureBias: { type: 'number' }, vignetteIntensity: { type: 'number' }, saturation: { type: 'number' }, contrast: { type: 'number' }, gamma: { type: 'number' } },
      },
      save: P.levelEditSave,
    },
    required: ['volumeClass'], effect: 'write', costLatency: 'interactive', costResources: 'low',
    outputProps: {
      volumeName: { type: 'string', description: 'Label of the new volume.' },
      volumeClass: { type: 'string', description: 'Its class.' },
      attachedTo: { type: 'string', description: 'With actorPath: the actor it hangs on.' },
      attachmentSucceeded: { type: 'boolean', description: 'With actorPath: whether it was attached.' },
    },
    exampleInput: { action: 'create_volume', volumeClass: 'TriggerVolume', location: { x: 0, y: 0, z: 0 }, extent: { x: 500, y: 500, z: 200 } },
  }),
  buildWorldRecord({
    parentTool: 'manage_level_structure', action: 'set_volume_extent', dispatchAction: 'set_volume_extent',
    family: F, summary: 'Set the extent (half-size) of an existing volume.',
    whenToUse: ['A volume must be resized.'], whenNotToUse: ['A new volume must be created; use create_volume.'],
    inputProps: { volumeName: P.volumeName, extent: P.extent, save: P.levelEditSave },
    required: ['volumeName', 'extent'], effect: 'write', behavior: { idempotency: 'idempotent' }, costLatency: 'interactive', costResources: 'low',
    exampleInput: { action: 'set_volume_extent', volumeName: 'PP_01', extent: { x: 1000, y: 1000, z: 500 } },
  }),
  buildWorldRecord({
    parentTool: 'manage_level_structure', action: 'set_volume_bounds', dispatchAction: 'set_volume_bounds',
    family: F, summary: 'Set the bounds (min/max) of an existing volume.',
    whenToUse: ['A volume must be repositioned/resized via min/max bounds.'], whenNotToUse: ['Only the extent must change; use set_volume_extent.'],
    inputProps: { volumeName: P.volumeName, bounds: P.boundsArray, save: P.levelEditSave },
    required: ['volumeName', 'bounds'], effect: 'write', behavior: { idempotency: 'idempotent' }, costLatency: 'interactive', costResources: 'low',
    exampleInput: { action: 'set_volume_bounds', volumeName: 'PP_01', bounds: [-1000, -1000, -500, 1000, 1000, 500] },
  }),
  buildWorldRecord({
    parentTool: 'manage_level_structure', action: 'set_volume_properties', dispatchAction: 'set_volume_properties',
    family: F, summary: 'Set generic properties (enabled, blend, priority) on an existing volume.',
    whenToUse: ['Volume properties must be updated without recreating it.'], whenNotToUse: ['The volume extent must change; use set_volume_extent.'],
    inputProps: { volumeName: P.volumeName, bEnabled: P.bEnabled, priority: VOLUME_PRIORITY, blendWeight: P.blendWeight, bWaterVolume: P.bWaterVolume, fluidFriction: P.fluidFriction, terminalVelocity: P.terminalVelocity, bPainCausing: P.bPainCausing, damagePerSec: P.damagePerSec, reverbVolume: P.reverbVolume, fadeTime: P.fadeTime, save: P.levelEditSave },
    required: ['volumeName'], effect: 'write', behavior: { idempotency: 'idempotent' }, costLatency: 'interactive', costResources: 'low',
    exampleInput: { action: 'set_volume_properties', volumeName: 'PP_01', bEnabled: true },
  }),
  buildWorldRecord({
    parentTool: 'manage_level_structure', action: 'remove_volume', topics: ['remove trigger volume'], dispatchAction: 'remove_volume',
    family: F, summary: 'Delete a volume or trigger actor from the editor level by its label (any case). Saved only with save true, which also writes the level\'s other unsaved changes and cannot be undone; without it the removal is one undo step and the level stays unsaved.',
    whenToUse: ['A volume actor must be permanently removed.'], whenNotToUse: ['The volume should be disabled; use set_volume_properties.'],
    inputProps: { volumeName: P.volumeName, save: P.levelEditSave },
    required: ['volumeName'], effect: 'destructive', costLatency: 'interactive', costResources: 'low',
    exampleInput: { action: 'remove_volume', volumeName: 'PP_01' },
  }),
  buildWorldRecord({
    parentTool: 'manage_level_structure', action: 'get_volumes_info', dispatchAction: 'get_volumes_info',
    topics: ['box extents', 'trigger actors'],
    family: F, summary: 'List the volumes and trigger actors in the level with name, class, location and box extent, and a total count; filter by label or volumeType (a class name part such as Trigger or PostProcess).',
    whenToUse: ['The set of volumes must be enumerated or inspected.'], whenNotToUse: ['A single volume must be resized; use set_volume_extent.'],
    inputProps: { filter: P.filter, volumeType: P.volumeType },
    required: [], effect: 'read', costLatency: 'instant', costResources: 'low',
    exampleInput: { action: 'get_volumes_info', volumeType: 'Trigger' },
    exampleOutput: { success: true, message: 'Found 1 volumes/triggers', volumesInfo: { totalCount: 1, volumes: [{ name: 'Trigger_01', class: 'TriggerBox', location: { x: 0, y: 0, z: 100 }, extent: { x: 64, y: 64, z: 64 } }] } },
    outputProps: { volumesInfo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'totalCount and volumes: each volume or trigger actor with name (its label), class, location and extent (the bounds half-size), as {x,y,z}.' } },
  }),
];
