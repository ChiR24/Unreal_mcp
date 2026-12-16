/**
 * Skeleton physics assets and morph targets: PhysicsAsset creation, bodies,
 * constraints, cloth binding and morph authoring.
 */

import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';
import { A } from './animation-properties.js';
import { num, vec3 } from '../../shared/schema-props.js';

const T = 'animation_physics';
const F = 'skeleton';
const ESU = ['EditorScriptingUtilities'];
const MESH_REQUIRED = ['skeletalMeshPath'];
const MESH_SKELETON = { type: 'string', description: 'A skeletal mesh whose skeleton to read, instead of skeletonPath.' };
// What a write that gives a mesh a morph target reports of the materials in the slots its morph targets move.
const MORPH_USAGE_OUT = {
  materialUsageSet: { type: 'array', items: { type: 'string' }, description: 'Materials in the slots the mesh\'s morph targets move that lacked the morph target usage flag: it is set and they are saved (in memory only with save false). With a morph playing the engine draws the default material in a slot without it, in Play and in a cooked game, and the editor never shows that outside Play. On UE 5.8 a material instance holds its own flags; before, its base material. Absent when none lacked it.' },
  materialUsageMissing: { type: 'array', items: { type: 'string' }, description: 'Such materials left without it, each "<material> (MorphTargets): why": engine content, Play running, a material whose domain or base material takes no usage, or one whose asset could not be saved (set in memory only). Absent when none.' },
} as const;

export const SKELETON_PHYSICS_MORPH_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.add_physics_body`, action: 'add_physics_body', family: F,
    summary: 'Add a physics body to a PhysicsAsset.', whenToUse: ['A bone needs a collision body.'], whenNotToUse: ['Body exists.'],
    inputProps: { physicsAssetPath: P.physicsAssetPath, boneName: P.boneName, bodyType: A.bodyType, radius: num('Sphere or capsule radius (default 10).'), length: num('Capsule length between the end caps (default 20).'), width: num('Box extent along X (default 10).'), depth: num('Box extent along Y (default 10).'), height: num('Box extent along Z (default 10).'), center: A.center, rotation: vec3('Box or capsule rotation relative to the bone as [pitch, yaw, roll].'), save: A.save }, required: ['physicsAssetPath', 'boneName'],
    effect: 'write', latency: 'interactive', resources: 'low', plugins: ESU,
    exampleInput: { action: 'add_physics_body', physicsAssetPath: '/Game/PA_Char', boneName: 'spine_01', bodyType: 'Sphere', radius: 12, center: [0, 0, 0] },
    exampleOutput: { success: true, message: 'Physics body added' } }),
  buildRecord({ parentTool: T, id: `${T}.configure_physics_body`, action: 'configure_physics_body', family: F,
    summary: 'Configure the physics body of boneName in a Physics Asset, each field only when sent: mass in kg (the mass override), linearDamping, angularDamping, collisionEnabled (query and physics, or none), simulatePhysics (simulate with the ragdoll, or follow the animation as Kinematic). A call sending none is refused; the reply gives mass, damping and physicsType after the change, and saved.', whenToUse: ['Body parameters must change.'], whenNotToUse: ['Use add_physics_body.'],
    inputProps: { physicsAssetPath: P.physicsAssetPath, boneName: P.boneName, mass: A.bodyMass, linearDamping: P.linearDamping, angularDamping: P.angularDamping, collisionEnabled: P.collisionEnabled, simulatePhysics: A.bodySimulatePhysics, save: A.save },
    required: ['physicsAssetPath', 'boneName'], effect: 'write', behavior: { idempotency: 'idempotent' }, latency: 'interactive', resources: 'low',
    plugins: ESU, exampleInput: { action: 'configure_physics_body', physicsAssetPath: '/Game/PA_Char', boneName: 'spine_01', mass: 5, linearDamping: 0.25, collisionEnabled: true },
    exampleOutput: { success: true, message: 'Physics body configured' } }),
  buildRecord({ parentTool: T, id: `${T}.add_physics_constraint`, action: 'add_physics_constraint', family: F,
    summary: 'Add a physics constraint between two bodies; refuses a pair that already has one. As the editor makes joints: placed at bodyA\'s bone from the preview mesh\'s reference pose, named after that bone unless constraintName names it, and the pair no longer collides; PREVIEW_MESH_REQUIRED when the preview mesh lacks either bone.', whenToUse: ['Bodies must be jointed.'], whenNotToUse: ['Rigid bodies suffice.'],
    inputProps: { physicsAssetPath: P.physicsAssetPath, bodyA: P.bodyA, bodyB: P.bodyB, constraintName: A.constraintName, limits: A.limits, save: A.save }, required: ['physicsAssetPath', 'bodyA', 'bodyB'],
    effect: 'write', latency: 'interactive', resources: 'low', plugins: ESU,
    exampleInput: { action: 'add_physics_constraint', physicsAssetPath: '/Game/PA_Char', bodyA: 'spine_01', bodyB: 'spine_02', constraintName: 'Spine' },
    exampleOutput: { success: true, message: 'Constraint added' } }),
  buildRecord({ parentTool: T, id: `${T}.configure_constraint_limits`, action: 'configure_constraint_limits', family: F,
    summary: 'Change the angular limits of the joint between bodyA and bodyB: limits holds swing1LimitAngle, swing2LimitAngle and twistLimitAngle in degrees, with swing1Motion, swing2Motion and twistMotion (Free, Limited or Locked); an angle sent without its motion means Limited, and an axis not named keeps its setting. A pair with no joint is CONSTRAINT_NOT_FOUND. One undo step; saved unless save is false.', whenToUse: ['Joint limits must change.'], whenNotToUse: ['Use add_physics_constraint.'],
    inputProps: { physicsAssetPath: P.physicsAssetPath, bodyA: P.bodyA, bodyB: P.bodyB, limits: A.limits, save: A.save }, required: ['physicsAssetPath', 'bodyA', 'bodyB'],
    effect: 'write', behavior: { idempotency: 'idempotent' }, latency: 'interactive', resources: 'low', plugins: ESU,
    exampleInput: { action: 'configure_constraint_limits', physicsAssetPath: '/Game/PA_Char', bodyA: 'spine_01', bodyB: 'spine_02', limits: { swing1LimitAngle: 30 } },
    exampleOutput: { success: true, message: 'Constraint limits configured' } }),
  buildRecord({ parentTool: T, id: `${T}.bind_cloth_to_skeletal_mesh`, action: 'bind_cloth_to_skeletal_mesh', family: F,
    summary: 'Bind a cloth asset to a skeletal mesh.', whenToUse: ['Cloth simulation is needed (Chaos Cloth): a section of a character\'s skeletal mesh, such as a cape, a skirt or a flag, must move as cloth.'], whenNotToUse: ['No cloth.'],
    inputProps: { skeletalMeshPath: P.skeletalMeshPath, clothAssetName: { type: 'string', description: 'Name of a clothing asset already registered on the mesh.' }, clothAssetPath: { type: 'string', description: 'Clothing asset to load and register before binding.' }, meshLodIndex: { type: 'number', description: 'Mesh LOD to bind (default 0).' }, sectionIndex: { type: 'number', description: 'Mesh section to bind (default 0).' }, assetLodIndex: { type: 'number', description: 'Clothing asset LOD to use (default 0).' }, save: A.save }, required: MESH_REQUIRED,
    effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high', plugins: ['ChaosCloth', 'EditorScriptingUtilities'],
    exampleInput: { action: 'bind_cloth_to_skeletal_mesh', skeletalMeshPath: '/Game/SM_Char', save: false },
    exampleOutput: { success: true, message: 'Cloth bound' } }),
  buildRecord({ parentTool: T, id: `${T}.assign_cloth_asset_to_mesh`, action: 'assign_cloth_asset_to_mesh', family: F,
    summary: 'Assign a cloth asset to a skeletal mesh section.', whenToUse: ['A cloth asset must be assigned.'], whenNotToUse: ['Use bind_cloth_to_skeletal_mesh.'],
    inputProps: { skeletalMeshPath: P.skeletalMeshPath, clothAssetName: { type: 'string', description: 'Name of a clothing asset already registered on the mesh.' }, clothAssetPath: { type: 'string', description: 'Clothing asset to load and register before binding.' }, meshLodIndex: { type: 'number', description: 'Mesh LOD to bind (default 0).' }, sectionIndex: { type: 'number', description: 'Mesh section to bind (default 0).' }, assetLodIndex: { type: 'number', description: 'Clothing asset LOD to use (default 0).' }, save: A.save }, required: MESH_REQUIRED,
    effect: 'write', latency: 'interactive', resources: 'low', plugins: ['ChaosCloth', 'EditorScriptingUtilities'],
    exampleInput: { action: 'assign_cloth_asset_to_mesh', skeletalMeshPath: '/Game/SM_Char', save: false },
    exampleOutput: { success: true, message: 'Cloth asset assigned' } }),
  buildRecord({ parentTool: T, id: `${T}.create_morph_target`, action: 'create_morph_target', family: F,
    summary: 'Create morph target morphTargetName on a skeletal mesh from deltas: each moves vertexIndex (a vertex of LOD lodIndex, default 0) by positionDelta in cm, mesh space, every other vertex staying put. It is written into the mesh\'s source data, so the rebuild that follows makes it and every later rebuild keeps it (a mesh with no source data gets it in its render data only). A name the mesh has is answered alreadyExists and left alone (set_morph_target_deltas changes it); a vertexIndex the LOD lacks is INVALID_ARGUMENT, deltas that move nothing INVALID_MORPH_DATA, and morph targets the mesh has only in render data are refused (RENDER_ONLY_MORPHS) unless dropRenderOnlyMorphs. Saved unless save is false (saved).', whenToUse: ['Facial/shape blending needed.'], whenNotToUse: ['No morph targets.'],
    inputProps: { skeletalMeshPath: P.skeletalMeshPath, morphTargetName: P.morphTargetName, deltas: A.deltas, lodIndex: A.lodIndex, dropRenderOnlyMorphs: A.dropRenderOnlyMorphs, save: A.save }, required: ['skeletalMeshPath', 'morphTargetName'],
    effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high', plugins: ESU,
    outputProps: MORPH_USAGE_OUT, outputRequired: [],
    exampleInput: { action: 'create_morph_target', skeletalMeshPath: '/Game/SM_Char', morphTargetName: 'smile', deltas: [{ vertexIndex: 0, positionDelta: { x: 0, y: 0, z: 1 } }] },
    exampleOutput: { success: true, message: 'Morph target created' } }),
  buildRecord({ parentTool: T, id: `${T}.set_morph_target_deltas`, action: 'set_morph_target_deltas', family: F,
    summary: 'Replace the deltas of morph target morphTargetName (made when the mesh lacks it) with deltas: each moves vertexIndex (a vertex of LOD lodIndex, default 0) by positionDelta in cm, mesh space, every other vertex staying put. Written into the mesh\'s source data and rebuilt, so the shape lasts through every later rebuild; created says whether the morph was made. A vertexIndex the LOD lacks is INVALID_ARGUMENT, deltas that move nothing INVALID_MORPH_DATA, and morph targets the mesh has only in render data are refused (RENDER_ONLY_MORPHS) unless dropRenderOnlyMorphs. Saved unless save is false (saved).', whenToUse: ['Morph shape must be authored.'], whenNotToUse: ['Use create_morph_target.'],
    inputProps: { skeletalMeshPath: P.skeletalMeshPath, morphTargetName: P.morphTargetName, deltas: A.deltas, lodIndex: A.lodIndex, dropRenderOnlyMorphs: A.dropRenderOnlyMorphs, save: A.save },
    required: ['skeletalMeshPath', 'morphTargetName'], effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high',
    plugins: ESU, outputProps: MORPH_USAGE_OUT, outputRequired: [],
    exampleInput: { action: 'set_morph_target_deltas', skeletalMeshPath: '/Game/SM_Char', morphTargetName: 'smile', deltas: [{ vertexIndex: 0, positionDelta: { x: 0, y: 0, z: 2 } }] },
    exampleOutput: { success: true, message: 'Morph deltas set' } }),
  buildRecord({ parentTool: T, id: `${T}.import_morph_targets`, action: 'import_morph_targets', family: F,
    topics: ['import morph targets', 'transfer blend shapes', 'copy morph targets'],
    summary: 'Copy morph targets (blend shapes) from another skeletal mesh into this mesh\'s source data, each vertex taking the delta of the nearest source vertex, so they survive every rebuild.',
    whenToUse: ['A mesh must get the blend shapes of a sculpted or imported variant.'], whenNotToUse: ['The morph is authored by hand on this mesh (edit create or set_deltas).'],
    inputProps: {
      skeletalMeshPath: P.skeletalMeshPath,
      sourceMeshPath: { type: 'string', description: 'Skeletal mesh that owns the morph targets (its LOD 0 source data).' },
      morphTargets: { type: 'array', items: { type: 'string' }, description: 'Names to import (default all the source mesh has in its source data).' },
      lodIndex: A.lodIndex, dropRenderOnlyMorphs: A.dropRenderOnlyMorphs, save: A.save,
    },
    required: ['skeletalMeshPath', 'sourceMeshPath'], effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high', plugins: ESU,
    outputProps: {
      imported: { type: 'array', items: { type: 'object', properties: { name: { type: 'string', description: 'Morph target.' }, verticesAffected: { type: 'number', description: 'Vertices it moves on this mesh.' } }, additionalProperties: false }, description: 'Each imported morph target.' },
      replaced: { type: 'array', items: { type: 'string' }, description: 'Morph targets the mesh already had and were replaced.' },
      builtMorphTargets: { type: 'array', items: { type: 'string' }, description: 'Imported names that exist as morph targets after the rebuild.' },
      unmatchedVertices: { type: 'number', description: 'Vertices farther than 2% of the source size from any source vertex.' },
      morphTargetsDropped: { type: 'array', items: { type: 'string' }, description: 'Render-only morph targets the rebuild removed, only with dropRenderOnlyMorphs true.' },
      saved: { type: 'boolean', description: 'Whether the mesh was saved.' },
      ...MORPH_USAGE_OUT,
    },
    exampleInput: { action: 'import_morph_targets', skeletalMeshPath: '/Game/Characters/SK_Head', sourceMeshPath: '/Game/Characters/SK_Head_Sculpt', morphTargets: ['Smile'] } }),
  buildRecord({ parentTool: T, id: `${T}.get_skeleton_info`, action: 'get_skeleton_info', family: F,
    summary: 'Count what a skeleton holds (skeletonPath, or a skeletal mesh\'s skeleton): boneCount, virtualBoneCount and socketCount. The names come from list_bones, list_sockets and list_virtual_bones.', whenToUse: ['A skeleton\'s size must be checked, such as before retargeting or adding bones.'], whenNotToUse: ['The bone names are needed (list_bones).'],
    inputProps: { skeletonPath: P.skeletonPath, skeletalMeshPath: MESH_SKELETON }, required: [], requiredOneOf: ['skeletonPath', 'skeletalMeshPath'],
    effect: 'read', latency: 'instant', resources: 'low', plugins: ESU,
    outputProps: { boneCount: P.num_, virtualBoneCount: P.num_, socketCount: P.num_ }, outputRequired: [],
    exampleInput: { action: 'get_skeleton_info', skeletonPath: '/Game/SK_Char' },
    exampleOutput: { success: true, message: 'Skeleton info', boneCount: 50, socketCount: 2 } }),
  buildRecord({ parentTool: T, id: `${T}.list_bones`, action: 'list_bones', family: F,
    summary: 'List every bone of a skeleton (skeletonPath, or a skeletal mesh\'s skeleton) in hierarchy order, parents before children: name, index, parentIndex (-1 for the root), parentName and reference-pose location relative to the parent. These are the exact names layer filters, sockets, IK chains and physics bodies take.', whenToUse: ['Bone names must be known before naming one in another call.'], whenNotToUse: ['Only one bone\'s transform is needed (get_bone_transform).'],
    inputProps: { skeletonPath: P.skeletonPath, skeletalMeshPath: MESH_SKELETON }, required: [], requiredOneOf: ['skeletonPath', 'skeletalMeshPath'],
    effect: 'read', latency: 'instant', resources: 'low', plugins: ESU,
    outputProps: {
      bones: { type: 'array', description: 'One entry per bone in reference-skeleton order.', items: { type: 'object', additionalProperties: false, properties: { name: { type: 'string' }, index: { type: 'number' }, parentIndex: { type: 'number', description: '-1 for the root bone.' }, parentName: { type: 'string' }, location: { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } } } }, required: ['name', 'index', 'parentIndex'] } },
      count: { type: 'number', description: 'Number of bones listed.' },
    }, outputRequired: [],
    exampleInput: { action: 'list_bones', skeletonPath: '/Game/SK_Char' },
    exampleOutput: { success: true, message: 'Bones listed', bones: [{ name: 'root', index: 0, parentIndex: -1, location: { x: 0, y: 0, z: 0 } }, { name: 'spine_01', index: 1, parentIndex: 0, parentName: 'root', location: { x: 0, y: 0, z: 90 } }], count: 2 } }),
];
