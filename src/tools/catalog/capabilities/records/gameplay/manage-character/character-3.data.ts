/**
 * manage_character records — part 3 of 3: MetaHuman Creator (UE 5.6+).
 *
 * Grounded in the native MetaHuman domain
 * (plugins/.../Private/Domains/MetaHuman/), which reaches MetaHuman through
 * UObject reflection rather than a link dependency — the plugin advertises UE
 * 5.0-5.9 and MetaHuman exists only on 5.6+, so on an older engine these
 * actions answer FEATURE_UNAVAILABLE instead of failing the build.
 *
 * Two prerequisites sit outside the editor and are the usual reason a build
 * fails: "MetaHuman Creator Core Data" is an Epic Games Launcher install
 * alongside the engine, and auto-rigging runs on an Epic cloud service that
 * needs the editor signed in. metahuman_status reports both up front rather
 * than leaving a caller to discover them one failed assembly at a time.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';
import { CHARACTER_P as C } from './character.props.js';

const T = 'manage_character';
const F = 'metahuman';

export const CHARACTER_3: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.metahuman_status`, action: 'metahuman_status', family: F,
    topics: ['metahuman', 'digital human', 'realistic character', 'metahuman ready', 'core data'],
    summary: 'Report MetaHuman readiness: plugin present, Core Data installed, and whether a character is rigged and buildable.',
    whenToUse: ['Before authoring or assembling a MetaHuman, to see every blocker at once.'],
    whenNotToUse: ['Use get_character_info for a gameplay Character Blueprint.'],
    inputProps: { characterPath: C.characterPath }, required: [],
    effect: 'read', behavior: { idempotency: 'idempotent' }, latency: 'interactive', resources: 'low',
    outputProps: { pluginAvailable: { type: 'boolean', description: 'MetaHuman Creator is loaded on this editor.' },
      coreDataInstalled: { type: 'boolean', description: 'MetaHuman Creator Core Data is installed next to the engine.' },
      ready: { type: 'boolean', description: 'No blockers remain.' },
      blockers: { type: 'array', items: { type: 'string' }, description: 'Every unmet prerequisite, each phrased as an action to take.' } },
    outputRequired: ['pluginAvailable', 'coreDataInstalled', 'ready', 'blockers'],
    exampleInput: { action: 'metahuman_status', characterPath: '/Game/MetaHumans/MH_Neo' },
    exampleOutput: { success: true, message: 'MetaHuman has 1 blocker(s).', pluginAvailable: true, coreDataInstalled: false, ready: false, blockers: ['MetaHuman Creator Core Data is not installed'] } }),

  buildRecord({ parentTool: T, id: `${T}.create_metahuman`, action: 'create_metahuman', family: F,
    topics: ['metahuman', 'create metahuman', 'digital human', 'photoreal character'],
    summary: 'Create an empty MetaHuman Character asset at path/name (path default /Game/MetaHumans), or report the one already there (created false). It is not rigged or built yet (rig_metahuman, build_metahuman); coreDataInstalled says whether the Core Data it needs is installed, saved whether it reached disk. Needs UE 5.6 or later with the MetaHumanCharacter plugin (FEATURE_UNAVAILABLE otherwise).',
    whenToUse: ['A photoreal human is needed and MetaHuman Creator is available.'],
    whenNotToUse: ['Use create_character_blueprint for a gameplay pawn.'],
    inputProps: { name: P.name, path: P.path }, required: ['name'],
    effect: 'write', behavior: { idempotency: 'idempotent' }, latency: 'interactive', resources: 'medium',
    outputProps: { characterPath: C.characterPath, created: { type: 'boolean', description: 'False when the asset already existed.' } },
    outputRequired: ['characterPath', 'created'],
    exampleInput: { action: 'create_metahuman', name: 'MH_Neo', path: '/Game/MetaHumans' },
    exampleOutput: { success: true, message: 'MetaHuman character created', characterPath: '/Game/MetaHumans/MH_Neo', created: true } }),

  buildRecord({ parentTool: T, id: `${T}.rig_metahuman`, action: 'rig_metahuman', family: F,
    topics: ['metahuman', 'auto rig', 'face rig', 'rig character'],
    summary: 'Auto-rig a MetaHuman character so it can be assembled. Runs on an Epic cloud service.',
    whenToUse: ['A MetaHuman must be rigged before build_metahuman will accept it.'],
    whenNotToUse: ['The character is already rigged; check metahuman_status first.'],
    inputProps: { characterPath: C.characterPath, rigType: C.rigType, blocking: C.blocking, reportProgress: C.reportProgress },
    required: ['characterPath'],
    effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high',
    outputProps: { characterPath: C.characterPath, canBuild: { type: 'boolean', description: 'Whether the character is now buildable.' } },
    outputRequired: ['characterPath', 'canBuild'],
    exampleInput: { action: 'rig_metahuman', characterPath: '/Game/MetaHumans/MH_Neo', rigType: 'JointsAndBlendShapes' },
    exampleOutput: { success: true, message: 'MetaHuman rigged', characterPath: '/Game/MetaHumans/MH_Neo', canBuild: true } }),

  buildRecord({ parentTool: T, id: `${T}.build_metahuman`, action: 'build_metahuman', family: F,
    topics: ['metahuman', 'assemble metahuman', 'build metahuman', 'cinematic character'],
    summary: 'Run the MetaHuman assembly pipeline, producing the usable character assets.',
    whenToUse: ['A rigged MetaHuman must be turned into meshes, materials and a Blueprint.'],
    whenNotToUse: ['The character is not rigged yet; run rig_metahuman.'],
    inputProps: { characterPath: C.characterPath, pipelineType: C.pipelineType, pipelineQuality: C.pipelineQuality,
      buildPath: C.buildPath, commonFolderPath: C.commonFolderPath, nameOverride: C.nameOverride },
    required: ['characterPath'],
    effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high',
    outputProps: { characterPath: C.characterPath },
    outputRequired: ['characterPath'],
    exampleInput: { action: 'build_metahuman', characterPath: '/Game/MetaHumans/MH_Neo', pipelineType: 'Cinematic', buildPath: '/Game/MetaHumans' },
    exampleOutput: { success: true, message: 'MetaHuman assembled', characterPath: '/Game/MetaHumans/MH_Neo' } }),

  buildRecord({ parentTool: T, id: `${T}.export_metahuman`, action: 'export_metahuman', family: F,
    topics: ['metahuman', 'export metahuman', 'export skeletal mesh', 'export dna'],
    summary: 'Export a MetaHuman as skeletal meshes, material instances, or DNA assets.',
    whenToUse: ['The assembled character must become standalone assets for a shot or a DCC round-trip.'],
    whenNotToUse: ['Use build_metahuman to assemble it in the first place.'],
    inputProps: { characterPath: C.characterPath, exportType: C.exportType, projectPath: C.projectPath,
      externalPath: C.externalPath, headMesh: C.headMesh, bodyMesh: C.bodyMesh, fullBodyMesh: C.fullBodyMesh,
      dnaHead: C.dnaHead, dnaBody: C.dnaBody, applyAsOverrides: C.applyAsOverrides, overwrite: C.overwrite },
    required: ['characterPath'],
    effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high',
    outputProps: { characterPath: C.characterPath,
      assetsCreated: { type: 'number', description: 'Assets that appeared under projectPath.' },
      assetsUpdated: { type: 'number', description: 'Assets under projectPath the export wrote over.' },
      files: { type: 'array', items: { type: 'string' }, description: 'exportType dna with externalPath: the .dna files written.' },
      changedAssets: { type: 'array', items: { type: 'string' }, description: 'The packages under projectPath the export wrote, new ones first, the first 50.' } },
    outputRequired: ['characterPath'],
    exampleInput: { action: 'export_metahuman', characterPath: '/Game/MetaHumans/MH_Neo', exportType: 'geometry', projectPath: '/Game/MetaHumans/Exported' },
    exampleOutput: { success: true, message: 'MetaHuman geometry exported', characterPath: '/Game/MetaHumans/MH_Neo', assetsCreated: 2, changedAssets: ['/Game/MetaHumans/Exported/SKM_Neo_Body', '/Game/MetaHumans/Exported/SKM_Neo_Head'] } }),
  buildRecord({ parentTool: T, id: `${T}.audit_metahuman`, action: 'audit_metahuman', family: F,
    topics: ['metahuman audit', 'metahuman lods', 'groom binding', 'face dna', 'skin weights', 'bone influences', 'lod sync', 'character qa'],
    summary: 'Check a MetaHuman (or any character) for what draws or animates wrong: a Blueprint (blueprintPath: its native and construction-script components up the Blueprint chain) or a placed actor (actorName). face: a face mesh (FACIAL_ bones) without its DNA asset (face_without_dna) or its post-process Anim Blueprint (face_without_post_process). lods: LOD screen sizes out of order (lod_screen_size_order), a LOD with more triangles than the one before (lod_triangles_grow), vertices with no skin weight (unweighted_vertices), more bone influences than platforms draw (many_influences: a note over 8), and several skeletal meshes with no LOD Sync component (lods_not_synced: the head and body change LOD apart). groom: a groom component with no groom (groom_no_asset), no binding (groom_unbound), or a binding made for another groom or mesh (groom_binding_wrong_groom, groom_binding_wrong_mesh). Read only.',
    whenToUse: ['A MetaHuman or character looks wrong: hair floats off the head, the face is frozen, LODs pop apart, or vertices stay in the bind pose.', 'Before shipping a character: its LOD chain, skin weights and groom bindings.'],
    whenNotToUse: ['Assembling a MetaHuman: use build_metahuman.'],
    inputProps: {
      blueprintPath: { type: 'string', description: 'The character Blueprint (a MetaHuman BP_ asset) to read; or give actorName.' },
      actorName: { type: 'string', description: 'A placed character in the open level, by label or name, instead of blueprintPath.' },
    },
    required: [], requiredOneOf: ['blueprintPath', 'actorName'],
    effect: 'read', latency: 'interactive', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'issues when a finding is a defect, else clean.' },
      subject: { type: 'string', description: 'What was read.' },
      issues: { type: 'array', description: 'Findings: {check, kind, defect, subject, detail}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      defects: { type: 'number', description: 'Findings that are defects (the rest are notes).' },
      meshes: { type: 'array', description: 'Each skeletal mesh component: {component, mesh, lods, face, dna}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      grooms: { type: 'number', description: 'Groom components read.' },
      lodSync: { type: 'boolean', description: 'Whether a LOD Sync component ties the meshes\' LODs.' },
    },
    outputRequired: [],
    exampleInput: { action: 'audit_metahuman', blueprintPath: '/Game/MetaHumans/Ada/BP_Ada' },
    exampleOutput: { success: true, message: '1 defect(s) and 0 note(s) over 3 skeletal mesh(es) and 2 groom(s) of BP_Ada.', verdict: 'issues', defects: 1 } }),
];
