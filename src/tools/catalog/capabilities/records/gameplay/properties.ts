/**
 * Shared JSON-schema property fragments for gameplay capability records.
 *
 * Private to the gameplay domain. Plain JsonObject fragments consumed by
 * buildRecord input/output props; they do not touch the shared capability
 * model, schema, generator, or any aggregate code.
 */
import type { JsonObject } from '../../model.js';
import { bool, num, str, vec3 } from '../shared/schema-props.js';

/** The folder a creator puts its asset in, with the one it takes when the call names none (as its handler has it). */
export const madeIn = (folder: string): JsonObject => str(`Folder the asset is made in (default ${folder}).`);

export const P: PropertyMap = {
  name: str('Name for the created asset or actor.'),
  path: str('Canonical /Game output path for the created asset.'),
  assetPath: str('Canonical /Game asset path.'),
  blueprintPath: str('Canonical /Game Blueprint asset path.'),
  skeletalMeshPath: str('Canonical /Game SkeletalMesh asset path.'),
  physicsAssetPath: str('Canonical /Game PhysicsAsset path.'),
  skeletonPath: str('Canonical /Game Skeleton asset path.'),
  animationPath: str('Canonical /Game Animation asset path.'),
  actorName: str('Target actor name in the current level.'),
  boneName: str('Target bone name.'),
  socketName: str('Target socket name.'),
  meshPath: str('Canonical /Game mesh asset path.'),
  location: vec3('World or relative location as [x, y, z].'),
  rotation: vec3('Rotation as [pitch, yaw, roll] in degrees.'),
  value: { description: 'Property value (any type).' },
  num_: num('Numeric parameter.'),
  bool_: bool('Boolean parameter.'),
  string_: str('String parameter.'),
  arrayOfStrings: {
    type: 'array',
    items: { type: 'string' },
    description: 'List of string values.',
  },
  effectPath: str('Canonical /Game gameplay effect asset path.'),
  abilityPath: str('Canonical /Game gameplay ability asset path.'),
  attributeSetPath: str('Canonical /Game attribute set asset path.'),
  damageTypePath: str('Canonical /Game damage type asset path.'),
  controllerPath: str('Canonical /Game AI controller asset path.'),
  behaviorTreePath: str('Canonical /Game Behavior Tree asset path.'),
  blackboardPath: str('Canonical /Game Blackboard asset path.'),
  stateTreePath: str('Canonical /Game State Tree asset path.'),
  itemPath: str('Canonical /Game item definition asset path.'),
  lootTablePath: str('Canonical /Game loot table asset path.'),
  save: bool('Persist the created/modified asset to disk.'),
  overwrite: bool('Overwrite an existing asset with the same name.'),
  duration: num('Duration in seconds.'),
  time: num('Time in seconds.'),
  startTime: num('Start time in seconds.'),
  blendTime: num('Blend duration in seconds.'),
  frame: num('Frame index.'),
  frameRate: num('Frames per second.'),
  minValue: num('Minimum numeric value.'),
  maxValue: num('Maximum numeric value.'),
  mass: num('Mass value.'),
  linearDamping: num('Linear damping value.'),
  angularDamping: num('Angular damping value.'),
  dragCoefficient: num('Drag coefficient.'),
  tag: str('Gameplay tag string.'),
  attributeName: str('Target attribute name.'),
  radius: num('Radius in world units.'),
  nodeName: str('Graph node name.'),
  machineName: str('State machine name.'),
  stateName: str('State name.'),
  fromState: str('Source state name.'),
  toState: str('Target state name.'),
  cacheName: str('Cached pose name.'),
  slotName: str('Slot name.'),
  sectionName: str('Montage section name.'),
  fromSection: str('Source montage section.'),
  toSection: str('Target montage section.'),
  notifyName: str('Animation notify name.'),
  markerName: str('Animation sync marker name.'),
  curveName: str('Animation curve name.'),
  axisName: str('Axis name.'),
  parentBoneName: str('Parent bone name.'),
  newBoneName: str('Replacement bone name.'),
  sourceBoneName: str('Source bone name.'),
  targetBoneName: str('Target bone name.'),
  morphTargetName: str('Morph target name.'),
  bodyA: str('First physics body.'),
  bodyB: str('Second physics body.'),
  activate: bool('Whether to activate the target.'),
  collisionEnabled: bool('Whether collision is enabled.'),
  compileReferencers: bool('Whether referring assets are compiled.'),
  rebuildBlendParameters: bool('Whether blend parameters are rebuilt.'),
  properties: {
    type: 'object',
    description: 'Key-value property map.',
    additionalProperties: true,
    'x-unreal-reflection-boundary': true,
  },
};

export type PropertyMap = Record<string, JsonObject>;
