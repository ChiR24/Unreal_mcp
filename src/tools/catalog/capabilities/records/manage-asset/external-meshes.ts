// External mesh and OpenUSD records (4 actions): harden_mesh, answered by the EngineWireWorld pack
// (plugins/EngineWire/Source/EngineWireWorld/Private/Mesh/), and verify_usd, open_usd_stage and sync_usd_stage,
// answered by the same pack (Private/Usd/) with the OpenUSD reader of the EngineWireUSD bridge plugin.

import type { JsonObject } from '../../model.js';
import type { RecordSpec } from './builder.js';
import { ASKING_WRITE_POLICY, arr, arrObj, bool, ex, MEDIUM, num, r, READ, READ_POLICY, str, WRITE, WRITE_POLICY } from './builder.js';
import { schema } from '../shared/record-presets.js';

const FINDINGS = arrObj('Each finding: check, count, text, at (the prims, layers or files it names, up to 10).');
const REPORT: JsonObject = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: FINDINGS,
  notes: arrObj('Findings worth knowing that do not break the stage (units_unset, up_axis_unset, open, no_uvs, unbound_material, no_extent, degenerate, unsaved_edits, shader_registry_unavailable, validator_errors, usd_validation warnings): check, count, text, at.'),
  rootLayer: str('The root layer\'s identifier.'),
  layers: num('Layers the stage uses.'), assets: num('Files it depends on (layers, textures...).'),
  metersPerUnit: num('The stage\'s unit (0.01: centimetres).'), upAxis: str('Y or Z.'),
  validatorsRun: num('OpenUSD validators run.'), meshes: num('Meshes checked.'), triangles: num('Their triangles, as imported.'),
};
const LIVE: JsonObject = {
  ...REPORT,
  actorName: str('The USD Stage actor.'),
  components: num('Meshes of the stage with a component in the level.'),
  layerStates: arrObj('Each layer with a file: layer and state (in_sync, unsaved_edits, stale, conflict).'),
};
const FILE = str('A USD file (.usd, .usda, .usdc, .usdz) on disk: absolute, or relative to the project folder.');
const ACTOR = str('A USD Stage actor in the level, by label or name.');
const MESH_REPORT = { type: 'object', 'x-unreal-reflection-boundary': true, description: 'check_mesh\'s reading: triangles, vertices, size, closed, volume, openEdges, holes, seamEdges, nonManifoldEdges, flippedEdges, degenerateTriangles, insideOutParts, parts, largestParts.' };

export const EXTERNAL_MESH_RECORDS: readonly RecordSpec[] = [
  r('harden_mesh', 'asset', 'Make a static mesh brought in from outside (USD, FBX, OBJ, glTF, a scan) sound for the engine, repairing LOD 0\'s source geometry: faces with no area are removed; faces wound against their neighbours, across shared edges and across unwelded seams (corners only lying at the same places), are turned to agree with the larger area of their piece; seams are then welded where the faces agree (UV and hard-edge seams stay); and a closed piece that encloses a negative volume (inside out: the engine culls the side a viewer sees) is turned outward. An open piece keeps the side it was authored facing, since a wall or a room seen from inside is not inside out. Turned faces take their normals with them; recomputeNormals rebuilds them all with hard edges past hardEdgeDegrees. The reply gives check_mesh\'s reading before and after, the repairs, and what remains (non_manifold edges and holes are reported, not guessed at: which faces belong together, and whether a surface is meant to be open, are modelling choices). verdict: already_sound (nothing to do), sound, or problems. closeManifold goes further, through the spatial core\'s repair (manage_geometry repair_manifold\'s, in place): exact fills holes (Liepa\'s minimum-weight triangulation), splits non-manifold edges and unions shells that pass through each other, never moving the surface; auto also rebuilds a shell that cannot be closed exactly from its winding number (remesh), and remesh rebuilds every shell. The result keeps the normals, vertex colours, UV channels (up to eight; any beyond are counted in manifold.uvChannelsDropped) and material slots, a rebuilt surface taking them from the nearest original surface of the same UV chart; the reply\'s manifold object gives the repair\'s report. dryRun reports the same and changes nothing; otherwise the change is one undo step, the mesh is rebuilt and saved (save false keeps it unsaved). Refused with NOT_A_STATIC_MESH or INVALID_ARGUMENT.',
    schema({
      meshPath: str('The static mesh asset.'),
      weldCm: num('Corners closer than this are one place, in cm (default 0.01, up to 10).'),
      orient: bool('Turn faces to agree with their neighbours (default true).'),
      turnInsideOut: bool('Turn closed pieces that enclose a negative volume (default true).'),
      recomputeNormals: bool('Rebuild every normal (default false: authored normals are kept, turned faces carry theirs).'),
      hardEdgeDegrees: num('With recomputeNormals: faces meeting at a sharper angle keep a hard edge (default 60).'),
      closeManifold: { type: 'string', enum: ['off', 'exact', 'auto', 'remesh'], description: 'Also close the mesh to a manifold (default off): exact (holes filled, edges split, shells unioned; the surface does not move), auto (exact, else remesh the shell) or remesh (every shell).' },
      budgetSeconds: { type: 'number', minimum: 1, maximum: 120, description: 'With closeManifold: time the closing may take, seconds (default 20); past it the remesh refines no further and closing says outOfTime.' },
      dryRun: bool('Report what would be done, change nothing (default false).'),
      save: bool('Save the mesh after the repair (default true).'),
    }, ['meshPath']),
    schema({
      meshPath: str('The mesh repaired.'),
      verdict: { type: 'string', enum: ['already_sound', 'sound', 'problems'], description: 'sound: no inside-out piece, flipped, non-manifold or degenerate face remains (holes may, unless closeManifold was asked for).' },
      dryRun: bool('Nothing was changed.'), changed: bool('The mesh was changed.'), saved: bool('It was saved.'),
      repairs: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'degenerateRemoved, trianglesTurned, piecesTurnedOutward, seamEdgesWelded, orientationConflicts (joins two sides could not agree on: a one-sided surface).' },
      before: MESH_REPORT, after: MESH_REPORT,
      remaining: arrObj('What is still wrong: check (inside_out, flipped, non_manifold, degenerate, open), count, why.'),
      lodsNotTouched: num('Source LODs past LOD 0, left as they were.'),
      manifold: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'With closeManifold: applied (the mesh was closed), tier (already_manifold, exact, remesh, solidify), before, after, shells, holesFilled, solidifyThickness, splitVertices, flippedTriangles, droppedShells, maxDeviation, meanDeviation, relativeMaxDeviation, withinTolerance, maxClosure, uvChannelsDropped, seconds, and errorCode and error when it could not be closed.' },
    }, ['meshPath', 'verdict']),
    WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { topics: ['repair imported mesh', 'fix inside out mesh', 'flip normals', 'weld seams', 'mesh hardening', 'external mesh', 'usd mesh', 'fbx mesh fix', 'close mesh holes', 'make mesh watertight'],
      whenToUse: ['An imported or generated static mesh renders inside out, has faces missing from one side, or check_mesh reports flipped edges, inside-out parts, seams or degenerate faces.'],
      whenNotToUse: ['Only a reading of the mesh is wanted (inspect.check_mesh).', 'The problem is in a USD file not yet imported (verify_usd).'],
      examples: [ex('Repair an imported prop', { meshPath: '/Game/Imports/SM_Crate' }, { meshPath: '/Game/Imports/SM_Crate.SM_Crate', verdict: 'sound', changed: true, repairs: { trianglesTurned: 2, piecesTurnedOutward: 0, seamEdgesWelded: 12 } })] }
  ),
  r('verify_usd', 'asset', 'Check whether a USD file, or the stage a USD Stage actor shows, holds up, changing nothing. Problems: layer_errors (a layer that does not parse), composition (an arc that does not resolve, a cycle), unresolved (layers, references, payloads or textures that resolve to no file), usd_validation (errors from every validator OpenUSD registers: geometry, shading, skeletons, physics, packaging), bad_topology (faces of fewer than three corners, counts that do not match the indices, indices past the points), inside_out, flipped and non_manifold (each mesh as the engine imports it, read as check_mesh reads a mesh), and stale_extent (an authored extent that does not hold the points). Notes (worth knowing, not breaking): units_unset and up_axis_unset (read as centimetres and Y up), degenerate, open, no_uvs, unbound_material, no_extent, validator warnings, and shader_registry_unavailable (where the engine\'s OpenUSD shader registry is empty, the shader validators, which would call every shader unknown, are skipped). OpenUSD\'s composition, reference and stage-metadata validators are not run twice: composition, unresolved and the units notes cover them. With actorName it checks the actor\'s open stage and the level against it: missing_component (a visible mesh with nothing in the level), drift (a component not where its prim puts it), and each layer against its file: unsaved_edits (a note: edited here, not written), stale (the file changed since it was read) and conflict (both). Refused with FILE_NOT_FOUND, USD_OPEN_FAILED (with OpenUSD\'s errors), NOT_FOUND, USD_NOT_BUILT (EngineWire\'s OpenUSD bridge plugin, EngineWireUSD, is off: enable_plugin USDCore turns it on; or this platform has no OpenUSD SDK) or USD_STAGE_NOT_BUILT (EngineWire\'s USD stage bridge is off: enable_plugin USDImporter turns it on).',
    schema({ file: FILE, actorName: ACTOR }, [], ['file', 'actorName']),
    schema({ ...LIVE, file: str('The file checked.') }, ['verdict']),
    READ, READ_POLICY, MEDIUM,
    { requiredPlugins: ['USDCore'],
      topics: ['openusd', 'usd validation', 'usda check', 'usd stage check', 'pipeline validation', 'broken usd reference', 'usd units'],
      whenToUse: ['Before importing or opening a USD file from another tool, or after the file or the stage changed: find what will not load, will load wrong, or has drifted.'],
      whenNotToUse: ['The file should be put in the level (open_usd_stage).', 'Edits should be carried between the level and the files (sync_usd_stage).', 'An already imported mesh needs repair (harden_mesh).'],
      examples: [ex('Check a file from a DCC', { file: 'USD/Set.usda' }, { verdict: 'problems', problems: [{ check: 'unresolved', count: 1, text: 'Files the stage names...', at: ['./props/lamp.usda'] }], meshes: 12 })] }
  ),
  r('open_usd_stage', 'asset', 'Put a USD file in the level as a live stage: the USD Stage actor labelled actorName (default UsdStage_<file name>) opens it, spawned at location when there is none, one undo step. Each layer\'s file is recorded as the baseline sync_usd_stage and verify_usd tell conflicts by. Then it runs verify_usd on the actor (the stage\'s own checks and the live ones) and replies with that. Refused with FILE_NOT_FOUND, PIE_ACTIVE, USD_OPEN_FAILED, USDIMPORTER_PLUGIN_NOT_ENABLED or USD_STAGE_NOT_BUILT (EngineWire\'s USD stage bridge is off: enable_plugin USDImporter turns it on).',
    schema({ file: FILE, actorName: str('The USD Stage actor\'s label (default UsdStage_<file name>); an actor with that label is reused.'),
      location: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'Where a new actor goes [x, y, z] (default the origin).' } }, ['file']),
    schema({ ...LIVE, spawned: bool('A new actor was placed.'), file: str('The file opened.') }, ['verdict']),
    { ...WRITE, longRunning: true }, { ...WRITE_POLICY, consentRaisedBy: { actorName: 'explicit' } }, { latency: 'long-running', resources: 'medium' },
    { requiredPlugins: ['USDImporter'],
      topics: ['usd stage actor', 'open usd', 'live usd', 'openusd bridge', 'usd in level', 'pipeline round trip'],
      whenToUse: ['A USD scene from another tool should be shown in the level and stay linked to its files, rather than imported once.'],
      whenNotToUse: ['Only a check of the file is wanted (verify_usd).'],
      examples: [ex('Open a set', { file: 'USD/Set.usda' }, { verdict: 'ok', actorName: 'UsdStage_Set', spawned: true, components: 12 })] }
  ),
  r('sync_usd_stage', 'asset', 'Carry edits between a USD Stage actor\'s stage and its files. direction auto (default) writes layers edited in the editor (a component moved in the level writes into the stage) to their files when the file did not change, and reloads layers whose file changed while the editor did not edit them, so the level updates; a layer changed on both sides (conflict) is left, and named under left, until push (keep the editor\'s) or pull (keep the file\'s) is chosen. Each layer done becomes the new baseline. Then it runs verify_usd on the actor and replies with that. Refused with NOT_FOUND, INVALID_ARGUMENT, USD_OPEN_FAILED, USDIMPORTER_PLUGIN_NOT_ENABLED or USD_STAGE_NOT_BUILT (EngineWire\'s USD stage bridge is off: enable_plugin USDImporter turns it on).',
    schema({ actorName: ACTOR, direction: { type: 'string', enum: ['auto', 'push', 'pull'], description: 'auto (default), push (write the editor\'s edits, conflicts too) or pull (reload changed files, dropping the editor\'s edits on a conflict).' } }, ['actorName']),
    schema({ ...LIVE, pushed: arr('Files written (the first 50).'), pulled: arr('Files reloaded (the first 50).'), left: arr('Layers left out of step, with their state (the first 50).'), pushedCount: { type: 'number', description: 'Files written in all.' }, pulledCount: { type: 'number', description: 'Files reloaded in all.' }, leftCount: { type: 'number', description: 'Layers left out of step in all.' } }, ['verdict']),
    WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { requiredPlugins: ['USDImporter'],
      topics: ['usd sync', 'save usd layer', 'reload usd', 'usd round trip', 'usd conflict'],
      whenToUse: ['A stage opened with open_usd_stage was edited in the level or its file was changed by another tool, and the two should agree again.'],
      whenNotToUse: ['The stage is not in the level yet (open_usd_stage).'],
      examples: [ex('Write the editor\'s edits back', { actorName: 'UsdStage_Set' }, { verdict: 'ok', pushed: ['/proj/USD/Set.usda'], pulled: [], left: [] })] }
  ),
];
