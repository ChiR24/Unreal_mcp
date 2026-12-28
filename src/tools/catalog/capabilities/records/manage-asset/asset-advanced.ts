// Asset advanced records: render targets, LODs, mesh material slots, material
// parameters, instances, nanite, bulk operations, and source-control workflow.
// Models transport divergences for create_render_target (manage_texture)
// and nanite_rebuild_mesh (manage_render).

import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { ASKING_WRITE_POLICY, arr, arrObj, bool, DESTRUCTIVE, DESTRUCTIVE_POLICY, ex, HIGH, LOW, MEDIUM, NON_IDEMPOTENT, num, proseStr, r, READ, READ_POLICY, str, WRITE, WRITE_POLICY } from './builder.js';
import { schema } from '../shared/record-presets.js';

const ASSET_PATH = str('Canonical /Game asset path.');
const OK = schema({ success: bool('Operation succeeded.'), details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' } }, ['success']);
// source_control_enable names the provider it leaves selected; undeclared, it was folded into details.
const SC_ENABLE_OUT = schema({ success: bool('Operation succeeded.'), provider: str('The provider selected after the call: None when revision control is off.'), connected: bool('With no provider named: whether the provider in use can answer.'), previousProvider: str('With provider None: the provider that was on before.'), providerRestored: bool('On SOURCE_CONTROL_ENABLE_FAILED: whether the provider in use before is selected again.'), details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' } }, ['success']);
const EXISTS_OK = schema({ success: bool('Operation succeeded.'), exists: bool('Whether the asset exists; with assetPaths, whether every one does.'), assetPath: str('The path checked, normalized.'), existsByPath: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'With assetPaths: each path given mapped to true or false.' }, details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' } }, ['success', 'exists']);

const BULK_DELETE_OUT = schema({
  success: bool('False when nothing was deleted: every asset is used by others (ASSETS_REFERENCED), none of the paths exists (NO_VALID_ASSETS), or something loaded still holds them (BULK_DELETE_FAILED).'),
  deleted: arr('The paths actually gone after the delete (an empty folder replies an empty list).'),
  requested: num('Assets found to delete, the kept ones included.'),
  remaining: arr('Paths the engine left on disk although they were not referenced.'),
  referenced: arrObj('Assets kept because others use them, each {path, referencedBy: the packages that use it}.'),
  orphanExternalPackagesDeleted: num('With folderPath: World Partition actor and object packages under the folder whose level was already gone, deleted.'),
  held: arrObj('Assets kept because something loaded still holds them (a loaded level, an open editor), each {path, heldBy: the objects or packages holding it}.'),
  details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
}, ['success']);

const MESH_MATERIAL_ENTRY: JsonObject = {
  type: 'object',
  properties: {
    slot: { type: ['integer', 'string'], description: 'The slot to set: its 0-based index (9) or its slot name ("hull"), as inspect_object objectKind=mesh lists them under materialSlots.' },
    materialPath: str('Material or material instance asset path, e.g. /Game/Materials/M_Hull. It must load: a path that does not is refused, never swapped for a default material.'),
  },
  required: ['slot', 'materialPath'],
  additionalProperties: false,
};

// Shared by the lods and mesh_materials members of the process_asset fold, so the folded record shows one text.
const ASSET_PATHS = arr('Several asset paths to process in one call: lods generates LODs for each; mesh_materials sets the same materials entries on each mesh by slot name, passing over a slot a mesh lacks (an entry no mesh has fails the call), as a whole imported pack needs.');

const MESH_MATERIALS_OUT = schema({
  success: bool('Operation succeeded.'),
  assetPath: ASSET_PATH,
  meshes: arrObj('With assetPaths: one row per mesh, {assetPath, changed (slots this call changed on it), error (it is not a mesh, or does not load), saved (false only when it could not be saved)}.'),
  assetType: str('StaticMesh or SkeletalMesh.'),
  materialSlots: arrObj('Every slot of the mesh after the call, each {slotIndex, slotName, material (the asset path the slot holds, empty for none), changed (true when this call changed it)}.'),
  applied: num('Entries that were valid and applied.'),
  changed: num('Slots whose material this call changed; an entry that names the material a slot already holds changes nothing.'),
  lodSections: arrObj('With addSlots or lodSections: every LOD of the static mesh after the call, each {lod, sectionSlots (the slot index each of its sections draws, in section order)}.'),
  structureChanged: bool('addSlots or lodSections changed the mesh.'),
  refused: arrObj('Entries that were refused, each {list (materials, addSlots or lodSections), index (its position in that list), slot (as given), materialPath, code, reason}: a slot index out of range, an unknown slot name, a material that does not load. A refused entry changes nothing, the call fails (MATERIAL_SLOTS_PARTIAL, or MATERIAL_SLOTS_REFUSED when no entry was valid) and the valid entries stay applied.'),
  saved: bool('Whether the mesh was saved.'),
  saveSkippedReason: str('Why nothing was saved: save was false.'),
  skeletalUsageSet: arr('On a skeletal mesh, the materials set into its slots that lacked the skeletal mesh usage flag, or in a slot one of its morph targets moves the morph target usage a playing morph needs: it is set and they are saved with the mesh, since the editor sets a missing one only while it draws the mesh outside Play and never saves it. An instance that draws with its parent\'s shaders is named by that parent, so a palette keeps sharing one set (from UE 5.8 an instance with the flag to itself compiles its own). With assetPaths each mesh row carries its own.'),
  naniteUsageSet: arr('The same on a static mesh with Nanite on: the materials that lacked the Nanite usage flag.'),
  naniteUsageMissing: arr('And those left without it, as skeletalUsageMissing.'),
  skeletalUsageMissing: arr('Such materials left without the flag, each "<material> (<usage>): why" (engine content, Play running, a material whose domain or base material takes no usage, or one whose asset could not be saved, set in memory only): Play and a cooked game draw the default material in those slots.'),
  details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
}, ['success']);

const NANITE_OUT = schema({
  success: bool('Operation succeeded.'),
  meshPath: str('The mesh changed (assetPath).'),
  meshName: str('Its asset name.'),
  naniteEnabled: bool('Nanite is on, read back from the mesh.'),
  trianglePercent: num('Percent of its triangles Nanite keeps, read back from the mesh.'),
  rebuilt: bool('Its render data was rebuilt.'),
  saved: bool('It was saved.'),
  materialsFlagged: arr('Materials of the mesh, and those its placed copies in the open level override its slots with (an instance that draws with its parent\'s shaders by that parent), that lacked the Nanite usage flag: it is set and they are saved, since the editor sets a missing one only when it next draws the mesh, never saves it, and a packaged game draws that surface without it. Absent when none lacked it.'),
  meshes: arrObj('With assetPaths: one row per mesh, {assetPath, naniteEnabled, trianglePercent, materialsFlagged} for one rebuilt and saved, or {assetPath, error} for one that is not a static mesh, holds a translucent material, is outside the allowed paths or could not be saved; any error fails the call (NANITE_PARTIAL) with the other meshes done.'),
  details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
}, ['success']);

// What mesh_masks bakes and how; finish bakes the same.
const MASK_INPUT = {
  assetPath: str('One static mesh asset under /Game; engine meshes are refused (duplicate one into /Game first).'),
  assetPaths: arr('Several of them, done a few each second while other calls go on.'),
  longestEdge: { type: 'number', description: 'How short edges get, cm, where a mask changes along them and they are halved (default 0: a fortieth of the mesh\'s diagonal). It is also about how wide a worn edge comes out. Below 0 nothing is split.' },
  maxTriangles: { type: 'integer', minimum: 1, maximum: 2000000, description: 'Splitting stops at this many triangles (default 200000).' },
  aoDistance: { type: 'number', minimum: 0, description: 'How far something can be and still shut a spot in, cm (default 0: 15 % of the diagonal).' },
  curvatureScale: { type: 'number', minimum: 0, description: 'Strength of edges and cracks (default 1: a fold of 90 degrees is a full one; 2: one of 45).' },
  overwrite: bool('Replace vertex colours painted on a mesh (default false: such a mesh is refused with HAS_VERTEX_COLORS; one colour all over is no paint).'),
};

export const ASSET_ADVANCED_RECORDS: readonly CapabilityRecordSource[] = [
  r('create_render_target', 'asset', 'Create a Texture Render Target 2D asset for a scene capture or a Blueprint to draw into: width and height (default 1024, at most 8192), format (default RGBA8), saved unless save is false (saved says whether it was written). A render target already at that path is kept as it is and answered with alreadyExists and its own size; another asset there is ASSET_ALREADY_EXISTS.',
    schema({ name: str('Render target name.'), packagePath: str('Package path (default /Game/Textures).'), renderTargetPath: str('Full asset path, e.g. /Game/RenderTargets/RT_Capture; replaces name and packagePath.'), width: num('Width in pixels (default 1024; 1 to 8192).'), height: num('Height in pixels (default 1024; 1 to 8192).'), format: str('Render target format (default RGBA8): an ETextureRenderTargetFormat name such as R8, RG8, RGBA8, RGBA8_SRGB, R16f, RGBA16f, RGBA32f or RGB10A2, with or without RTF_; FloatRGBA and A2B10G10R10 are accepted too. Another name is refused.'), save: bool('Save after creation. Defaults to true.') }, [], ['name', 'renderTargetPath']),
    OK, WRITE, WRITE_POLICY, MEDIUM,
    { dispatchAction: 'manage_texture',
      topics: ['make render target'],
      whenToUse: [
        'A scene capture, or a Blueprint that draws to a texture, needs a render target asset to render into.',
        'A render target of a chosen size and pixel format must exist at a /Game path; one already there is reported, not replaced.',
      ],
      whenNotToUse: [
        'A capture actor must be pointed at a target or re-captured (use build_environment.configure_scene_capture).',
        'A texture with generated pixels such as a gradient or noise is wanted (use texture.create_texture).',
      ],
      examples: [ex('Create a 1024x1024 HDR render target', { name: 'RT_SceneCapture', packagePath: '/Game/RenderTargets', width: 1024, height: 1024, format: 'RTF_RGBA16f', save: true }, { success: true })] }
  ),
  r('generate_lods', 'asset', 'Give one or several static or skeletal mesh assets lodCount LODs in all (default 4, 1 to 50, LOD 0 included): each LOD keeps half the triangles of the one before (50%, 25%, ...), a skeletal mesh its skin weights and morph targets too, LODs past the count and the settings of the others are replaced (one undo step for each mesh), and each mesh is rebuilt and saved. A mesh with an LOD that has geometry of its own (imported or modelled, an artist\'s work) is left as it is and named under failed, unless replaceImportedLods is true. Engine meshes are not changed: they are listed under engineContentPaths (ENGINE_CONTENT when nothing else was given), so duplicate one into /Game first. The reply counts processed out of requested, lists each processed mesh with its LOD count read back (meshes[].lodCountAfter), and lists notFoundPaths and notMeshPaths. The build runs on the CPU, so an editor that does not render (-nullrhi) builds the LODs too.',
    schema({ assetPath: ASSET_PATH, assetPaths: ASSET_PATHS, lodCount: num('Number of LOD levels to generate (1-50, default 4).'), replaceImportedLods: bool('Replace LODs that have geometry of their own, imported or modelled, with generated ones (default false: such a mesh is left as it is and named under failed). Asks for consent.') }, [], ['assetPath', 'assetPaths']),
    OK, { ...WRITE, longRunning: true }, { ...WRITE_POLICY, consentRaisedBy: { replaceImportedLods: 'explicit' } }, HIGH,
    { whenToUse: ['One or several static or skeletal meshes need LOD levels generated so distant copies render cheaper.'],
      whenNotToUse: [
        'LOD reduction settings or screen sizes must be tuned by hand (use manage_geometry.configure_mesh_lods).',
        'The mesh should use Nanite instead of discrete LODs (use asset.nanite_rebuild_mesh).',
      ],
      examples: [ex('Generate four LODs for a prop', { assetPath: '/Game/Meshes/SM_Crate', lodCount: 4 }, { success: true })] }
  ),
  r('set_mesh_materials', 'asset', 'Set the materials in the slots of a static or skeletal mesh asset, by slot index or slot name, so every placement of the mesh shows them; on a static mesh also add slots (addSlots) and choose which slot each section of each LOD draws (lodSections), as the Static Mesh Editor\'s LOD section material does.',
    schema({
      assetPath: ASSET_PATH,
      assetPaths: ASSET_PATHS,
      materials: {
        type: 'array', minItems: 1, items: MESH_MATERIAL_ENTRY,
        description: 'The slots to set, one entry per slot: [{slot, materialPath}]. slot is a 0-based index or a slot name (inspect_object objectKind=mesh lists both under materialSlots). Every entry is checked first. One that is refused (index out of range, unknown slot name, a material that does not load) is named under refused and fails the call, while the valid entries are applied together in a single rebuild of the mesh.',
      },
      addSlots: {
        type: 'array', minItems: 1,
        items: { type: 'object', properties: { slotName: str('Name of the new slot; a name the mesh already has is refused (SLOT_EXISTS).'), materialPath: str('Material or material instance the new slot holds; it must load.') }, required: ['slotName', 'materialPath'], additionalProperties: false },
        description: 'Static mesh, with assetPath: slots to append, [{slotName, materialPath}], added before lodSections and materials are read, so both can name a new slot.',
      },
      lodSections: {
        type: 'array', minItems: 1,
        items: { type: 'object', properties: { lod: { type: 'integer', minimum: 0, description: 'LOD index (0 the first); past the mesh\'s LODs is refused (INVALID_LOD_INDEX).' }, section: { type: 'integer', minimum: 0, description: 'Section of that LOD; omit for every section of it. Past its sections is refused (INVALID_SECTION_INDEX).' }, slot: { type: ['integer', 'string'], description: 'The slot the section draws: index or slot name, a slot added by addSlots included.' } }, required: ['lod', 'slot'], additionalProperties: false },
        description: 'Static mesh, with assetPath: which material slot each section of a LOD draws, [{lod, section?, slot}], e.g. a coarse LOD drawing one cheaper material for all its parts. Applied with addSlots in one rebuild; the reply lists every LOD\'s section slots under lodSections.',
      },
      save: bool('Save the mesh after the change. Defaults to true.'),
    }, [], ['assetPath', 'assetPaths']),
    MESH_MATERIALS_OUT, WRITE, WRITE_POLICY, MEDIUM,
    { topics: ['set mesh materials', 'lod material', 'lod section material', 'add material slot', 'assign materials to a static mesh', 'mesh material slots', 'skeletal mesh materials', 'imported mesh grid material', 'materials on a mesh asset'],
      whenToUse: [
        'An imported mesh came in with every slot on the default grid material and each slot needs its own material, once for every placement of the mesh.',
        'Several slots of a static or skeletal mesh asset get their materials in one call, by index or by slot name.',
        'Every mesh of an imported pack needs the same slot-name to material map (base, Material_0 ...): assetPaths with the slot names.',
        'A static mesh\'s coarse LODs must draw another material than its first LOD (one shared or cheaper material for distant views): addSlots for the new material, lodSections for the LODs.',
      ],
      whenNotToUse: [
        'Only one placed actor must look different from its mesh (use control_actor.set_material, which overrides a component and leaves the asset alone).',
        'It is not known yet which slot holds which part of the mesh (inspect.inspect_object with objectKind=mesh lists every slot with the triangle count and bounds of its geometry).',
      ],
      examples: [ex('Give an imported mesh its own materials, one slot by name and one by index', { assetPath: '/Game/Meshes/SM_Rider', materials: [{ slot: 'hull', materialPath: '/Game/Materials/M_Hull' }, { slot: 9, materialPath: '/Game/Materials/M_Claw' }] }, { success: true, assetPath: '/Game/Meshes/SM_Rider', assetType: 'StaticMesh', applied: 2, changed: 2, refused: [], saved: true })] }
  ),
  r('set_mesh_collision', 'asset', 'Set the collision of a static mesh asset: one box, sphere or capsule fitted to its bounds, its own render triangles (complex), or none; every placed copy is rebuilt to match and the mesh is saved.',
    schema({
      assetPath: str('Static mesh asset path under /Game; engine meshes are refused (duplicate one into /Game first).'),
      collisionType: { type: 'string', enum: ['box', 'sphere', 'capsule', 'complex', 'none'], description: 'box, sphere or capsule: one shape fitted to the mesh bounds (a capsule stands upright along Z) replaces its simple collision. complex: the render triangles are the collision, exact for terrain-like or concave meshes but costlier. none: no collision, so pawns and traces pass through.' },
      save: bool('Save the mesh after the change. Defaults to true.'),
    }, ['assetPath', 'collisionType']),
    schema({
      success: bool('Operation succeeded.'),
      assetPath: ASSET_PATH,
      collisionType: str('The collision the mesh has now.'),
      shapeCount: num('Simple collision shapes the mesh holds after the call (0 for complex and none).'),
      componentsRefreshed: num('Placed copies of the mesh in open worlds whose collision was rebuilt to match.'),
      saved: bool('Whether the mesh was saved.'),
      details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
    }, ['success']),
    WRITE, WRITE_POLICY, MEDIUM,
    { topics: ['mesh collision', 'static mesh collision', 'add box collision', 'add collision to a mesh', 'complex as simple', 'remove collision', 'player falls through mesh', 'walk on imported mesh', 'add collision to mesh'],
      whenToUse: [
        'An imported or Fab mesh has no simple collision, so pawns fall through it or walk through it.',
        'A decorative mesh (grass, flowers, small debris) must stop blocking the player.',
        'A terrain-like or concave mesh must collide exactly with its own triangles (complex).',
      ],
      whenNotToUse: [
        'A dynamic mesh actor needs collision generated (use manage_geometry.configure_mesh_collision).',
        'Only one placed copy should stop colliding (use control_actor.set_actor_collision).',
        'The mesh is about to be imported (collisionType on asset.import sets it before it is saved).',
        'It must be checked whether a placed mesh blocks at all (use inspect.raycast_world).',
      ],
      examples: [ex('Make an imported rock standable with one box', { assetPath: '/Game/Meshes/SM_Rock', collisionType: 'box' }, { success: true, assetPath: '/Game/Meshes/SM_Rock', collisionType: 'box', shapeCount: 1, componentsRefreshed: 3, saved: true })] }
  ),
  r('set_mesh_build_settings', 'asset', 'Set the build settings of one LOD of a static mesh asset (distance field resolution scale, normals and tangents, lightmap UVs, build scale: any FMeshBuildSettings property, by its name or display name, b prefix optional) and the mesh\'s own distance field switch, then rebuild and save it. Every value is checked before any is written; the reply reads every setting back from the rebuilt mesh.',
    schema({
      assetPath: str('Static mesh asset path under /Game; engine meshes are refused (duplicate one into /Game first).'),
      buildSettings: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Build setting names to values, e.g. {"DistanceFieldResolutionScale": 0, "bRecomputeNormals": true, "bGenerateLightmapUVs": false, "MinLightmapResolution": 64}. An unknown name is refused with INVALID_ARGUMENT, listing the names.' },
      generateDistanceField: bool('The mesh\'s own distance field switch (bGenerateMeshDistanceField), beside the project\'s meshDistanceFields setting.'),
      lodIndex: num('Source LOD whose build settings change (default 0).'),
      save: bool('Save the mesh after the rebuild. Defaults to true.'),
    }, ['assetPath'], ['buildSettings', 'generateDistanceField']),
    schema({
      success: bool('Operation succeeded.'),
      assetPath: ASSET_PATH,
      lodIndex: num('The LOD changed.'),
      changed: arr('The settings written, by their property names.'),
      buildSettings: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Every build setting of that LOD, read back after the rebuild.' },
      generateDistanceField: bool('The mesh\'s own distance field switch after the call.'),
      rebuilt: bool('The render data was rebuilt from the settings.'),
      saved: bool('Whether the mesh was saved.'),
      details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
    }, ['success']),
    WRITE, WRITE_POLICY, MEDIUM,
    { topics: ['mesh build settings', 'distance field resolution', 'mesh distance field', 'recompute normals', 'recompute tangents', 'lightmap uvs', 'build scale', 'lumen mesh card', 'static mesh build'],
      whenToUse: [
        'A mesh is missing from Lumen or distance field shadows because its distance field resolution scale is 0, or one needs a finer field.',
        'Imported normals or tangents are wrong and the engine should compute its own, or lightmap UVs must be generated.',
      ],
      whenNotToUse: [
        'Nanite must be turned on or off (use asset.nanite_rebuild_mesh).',
        'LOD levels must be generated or tuned (use process_asset process=lods or manage_geometry.configure_mesh_lods).',
        'The whole project\'s distance fields are off (use system_control.configure_rendering meshDistanceFields).',
      ],
      examples: [ex('Give a rock a finer distance field', { assetPath: '/Game/Meshes/SM_Rock', buildSettings: { DistanceFieldResolutionScale: 2 } }, { success: true, assetPath: '/Game/Meshes/SM_Rock', lodIndex: 0, changed: ['DistanceFieldResolutionScale'], rebuilt: true, saved: true })] }
  ),
  r('bake_mesh_masks', 'asset', 'Bake what a crafted surface needs into the vertex colours of static mesh assets, in place: how open each spot is (R: 1 open, 0 shut in), edges (G: 1 minus the edge), cracks (B: 1 minus the crack) and height (A: 0 at the bottom, 1 at the top). A material reads them with one VertexColor node: paint worn off where G is low, dirt where R or B is low. Faces are split where a mask changes, or a flat one, which has corners only, would read as worn all over; shape, slots, normals and UVs stay. Each mesh is rebuilt and saved, and is an undo step of its own.',
    schema(MASK_INPUT, [], ['assetPath', 'assetPaths']),
    schema({
      success: bool('Operation succeeded.'),
      meshes: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each mesh: assetPath, triangles, trianglesBefore when some were split, and the mean of its masks: open, edge, crack (0 to 1). One that failed has error.' },
      details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
    }, ['success']),
    WRITE, WRITE_POLICY, MEDIUM,
    { topics: ['edge wear mask', 'bake ambient occlusion into a mesh asset', 'mask in vertex colors', 'cavity mask'],
      whenToUse: [
        'A material of your own needs an occlusion, edge, crack or height mask without textures or unwrapped UVs.',
      ],
      whenNotToUse: [
        'The model should simply be worn and made, not clay (use process=finish, which bakes the masks and gives the material too).',
        'The mesh is still a dynamic mesh actor (use manage_geometry edit_dynamic_mesh edit=bake_vertex_colors, then convert it).',
        'The masks are wanted as textures (use manage_geometry.bake_mesh_maps).',
      ],
      examples: [ex('Bake masks into two imported props', { assetPaths: ['/Game/Props/SM_Crate', '/Game/Props/SM_Lamp'] }, { success: true, meshes: [{ assetPath: '/Game/Props/SM_Crate', triangles: 4310, trianglesBefore: 412, open: 0.86, edge: 0.12, crack: 0.04 }, { assetPath: '/Game/Props/SM_Lamp', triangles: 9120, trianglesBefore: 3044, open: 0.79, edge: 0.18, crack: 0.09 }] })] }
  ),
  // 83 calls went into one game's material for this, and a model had to know what a mask, a grain and a studio light are.
  r('finish_model', 'asset', 'Give static meshes in plain colours a crafted surface instead of clay: paint worn bright at the rims, dirt in the cracks, a fine grain, and a studio\'s light for them to reflect. Bakes the masks for it into each mesh (as mesh_masks does), makes one shared material (/Game/EngineWire/Finish/M_Finish) and an instance of it for every plain material (MI_<name>_Finish, beside it) that keeps its colour, metal, roughness and glow, and puts those in the mesh\'s slots. Every number can be changed later on the instances, or by calling again, which changes only the numbers it is sent. A slot that takes its colour from textures, is see-through, moves in the wind or is worked out by a graph is left as it is, with the reason. Meshes and instances are saved; each mesh is an undo step of its own, and the instances made stay.',
    schema({
      ...MASK_INPUT,
      wear: { type: 'number', minimum: 0, maximum: 1, description: 'Paint worn off at the rims (default 0.3).' },
      dirt: { type: 'number', minimum: 0, maximum: 1, description: 'Dirt in cracks and shut-in places (default 0.5).' },
      grain: { type: 'number', minimum: 0, maximum: 1, description: 'Unevenness of colour, gloss and surface (default 0.15).' },
      grainSize: { type: 'number', minimum: 0.05, description: 'How large a grain is, cm (default 5); larger on a building than on a cup.' },
      vary: { type: 'number', minimum: 0, maximum: 1, description: 'How far the tint drifts from place to place, so that copies of one model differ (default 0.3). It belongs to the place: 0 for what moves, which would change its tint on the way.' },
      light: { type: 'number', minimum: 0, maximum: 2, description: 'A studio\'s lamps and walls reflected in the surface, for scenes with little to reflect (default by its gloss: about 0.8 where it is polished, 0.1 where it is matt; 0: only the scene\'s own).' },
    }, [], ['assetPath', 'assetPaths']),
    schema({
      success: bool('Operation succeeded.'),
      meshes: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each mesh: assetPath, slots (slot with its new material, or with left: why it kept its own), and triangles, open, edge and crack of its bake (absent where the masks were there). One that failed has error.' },
      details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
    }, ['success']),
    WRITE, WRITE_POLICY, MEDIUM,
    { topics: ['make a model look less like clay', 'crafted surface for models', 'worn edges on a mesh', 'dirt in the cracks', 'weathered models', 'detail on a plain model', 'stylized worn paint'],
      whenToUse: [
        'Imported or modeled meshes in plain colours seem made of clay, plastic or toy blocks.',
        'A set of props should be worn and handmade alike, without textures or UVs.',
      ],
      whenNotToUse: [
        'The model has textures of its own (use manage_asset material and texture actions).',
        'Only the masks are wanted, for a material of your own (use process=mesh_masks).',
      ],
      examples: [ex('Take the clay out of two props', { assetPaths: ['/Game/Props/SM_Crate', '/Game/Props/SM_Lamp'], wear: 0.5 }, { success: true, meshes: [{ assetPath: '/Game/Props/SM_Crate', slots: [{ slot: 'Wood', material: '/Game/Props/MI_Wood_Finish' }], triangles: 4310, trianglesBefore: 412, open: 0.86, edge: 0.12, crack: 0.04 }, { assetPath: '/Game/Props/SM_Lamp', slots: [{ slot: 'Brass', material: '/Game/Props/MI_Brass_Finish' }, { slot: 'Glass', left: 'it is no opaque, lit surface' }], triangles: 9120, trianglesBefore: 3044, open: 0.79, edge: 0.18, crack: 0.09 }] })] }
  ),
  // A mesh could not leave the editor: a DCC tool, a web viewer or a mesh checker outside Unreal had nothing to open.
  r('export_mesh', 'asset', 'Export a static or skeletal mesh asset (or an animation sequence, on its preview mesh) to a file through the editor\'s own exporters: glb (default: one self-contained glTF binary), gltf (JSON with its buffers and textures beside it), fbx or obj. It is written under Saved/Exports unless outputPath says otherwise; the reply gives the path, the size, the files written beside it and any exporter warnings.',
    schema({
      assetPath: str('Asset to export, e.g. /Game/Meshes/SM_Rock or /Engine/BasicShapes/Cube. A skeletal mesh is written with its skeleton; an animation sequence is written on its skeleton\'s preview mesh.'),
      format: { type: 'string', enum: ['glb', 'gltf', 'fbx', 'obj'], description: 'File format; default glb, or the extension outputPath ends in. glb and gltf are scaled to meters with materials converted to glTF PBR; fbx and obj keep centimeters.' },
      outputPath: str('Where to write, inside the project, project-relative or absolute: a file (Saved/Exports/Rocks/SM_Rock.glb) or a folder, which gets <asset name>.<format>. A file already there is replaced, so naming one needs the write scope.'),
      bakeSize: { type: 'integer', minimum: 0, maximum: 4096, description: 'glb and gltf: the side in pixels of the textures that what a material works out is baked into (default its largest texture\'s, else 1024). The baking takes most of an export: 128 does for a plain look; 0 bakes none, which leaves the shapes, their UVs, and the plain values and textures of the materials.' },
    }, ['assetPath']),
    schema({
      success: bool('Operation succeeded.'),
      assetPath: str('The asset exported.'),
      format: str('The format written.'),
      path: str('Absolute path of the file written.'),
      bytes: num('Its size in bytes.'),
      otherFiles: arrObj('Files the export wrote beside it, each {name, bytes}: a gltf\'s .bin buffers and textures, obj\'s UV and collision variants.'),
      details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
    }, ['success']),
    // A destination of the caller's choosing reaches any file in the project; Saved/Exports holds only exports.
    READ, { ...READ_POLICY, raisedBy: { outputPath: 'write' } }, MEDIUM,
    { topics: ['export mesh', 'export gltf', 'export glb', 'export fbx', 'export obj', 'save mesh to file', 'mesh to blender', 'export model'],
      whenToUse: [
        'A mesh must leave the editor as a file: for Blender or another DCC tool, a web viewer, a mesh checker or a 3D printer.',
        'An animation must be looked at or checked outside Unreal (export the sequence as glb).',
      ],
      whenNotToUse: [
        'A file must come into the project (use asset.import).',
        'Only the mesh\'s soundness must be checked (use inspect.check_mesh, which needs no file).',
      ],
      examples: [ex('Export a mesh as glTF binary', { assetPath: '/Engine/BasicShapes/Cube' }, { success: true, assetPath: '/Engine/BasicShapes/Cube.Cube', format: 'glb', path: 'C:/Projects/MyGame/Saved/Exports/Cube.glb', bytes: 41764 })] }
  ),
  r('add_material_parameter', 'asset', 'Add a parameter node to a material or material function, made and placed as add_scalar_parameter, add_vector_parameter, add_static_switch_parameter or add_texture_sample make theirs (value is their defaultValue, or a texture parameter\'s texture), and answered as they answer (the new node id and its placement). The rest of the graph is left where it is.',
    schema({ assetPath: str('The material or material function (add_parameter), or the material instance (reset_parameters, reparent).'), parameterName: str('Parameter name.'), parameterType: str('Scalar, vector, static_switch or texture, in any case.'), value: { description: 'Parameter value.' } }, ['assetPath', 'parameterName']),
    OK, WRITE, ASKING_WRITE_POLICY, LOW,
    { whenToUse: ['A new scalar, vector, texture or static-switch parameter must be introduced on a material or material function.'],
      whenNotToUse: [
        'An existing parameter needs a new value on a material instance (use material.set_material_parameter).',
        'Another kind of node must be added to the material graph (use material.add_material_node).',
      ],
      examples: [ex('Add a scalar roughness parameter', { assetPath: '/Game/Materials/M_Base', parameterName: 'Roughness', parameterType: 'Scalar', value: 0.4 }, { success: true })] }
  ),
  r('list_instances', 'asset', 'List material instances using a parent material.',
    schema({ assetPath: str('Material asset path.') }, ['assetPath']),
    OK, READ, READ_POLICY, LOW,
    { examples: [ex('List instances of a parent material', { assetPath: '/Game/Materials/M_Base' }, { success: true })] }
  ),
  r('reset_instance_parameters', 'asset', 'Reset all parameter overrides on a material instance.',
    schema({ assetPath: str('Material instance asset path.') }, ['assetPath']),
    OK, WRITE, ASKING_WRITE_POLICY, LOW,
    { whenToUse: ['A material instance must return to its parent\'s values by dropping every parameter override.'],
      whenNotToUse: [
        'Only some overrides need new values (use material.set_material_parameter).',
        'A fresh instance of the parent is wanted instead (use material.create_material_instance).',
      ],
      examples: [ex('Drop every override on an instance', { assetPath: '/Game/Materials/MI_Base_Rusty' }, { success: true })] }
  ),
  r('reparent_instance', 'asset', 'Give a material instance another parent (a Material or a Material Instance) as the material instance editor does: an instance that compiles shaders of its own (a static switch or a base property override) has them compiled again for the new parent, and whatever draws it is redrawn. Its parameter overrides are kept, so one the new parent also has keeps its value there (reset_parameters drops them all). One undo step, and the instance is saved. Naming its current parent again rebuilds it from that parent.',
    schema({ assetPath: str('Material instance asset path.'), parentPath: str('The new parent: a Material or Material Instance asset path, never the instance itself or one of its children (INVALID_PARENT).') }, ['assetPath', 'parentPath']),
    schema({
      success: bool('Operation succeeded.'),
      assetPath: str('The instance.'),
      parent: str('The parent it now has.'),
      previousParent: str('The parent it had (empty when it had none).'),
      ownShaders: bool('True when the instance compiles shaders of its own, which were compiled again for the new parent.'),
      saved: bool('Whether the instance was saved.'),
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: the new parent is one step, and undo or redo compiles the instance for the parent it gets back.' },
    }, ['success']),
    WRITE, ASKING_WRITE_POLICY, LOW,
    { whenToUse: ['A material instance must take its look from another material while every mesh slot that uses it keeps it.', 'An instance draws its old parent although its Parent names the new one: naming that parent again rebuilds it.'],
      whenNotToUse: [
        'A new instance of a material is wanted (use material.create_material_instance).',
        'Only parameter values must change (use material.set_material_parameter).',
      ],
      examples: [ex('Move an instance onto a new master material', { assetPath: '/Game/Materials/MI_Grass', parentPath: '/Game/Materials/M_Grass' }, { success: true, parent: '/Game/Materials/M_Grass.M_Grass', previousParent: '/Game/Materials/M_Plastic.M_Plastic', ownShaders: true, saved: true })] }
  ),
  r('exists', 'asset', 'Check whether an asset exists at a given path, or which of several do.',
    schema({ assetPath: ASSET_PATH, assetPaths: arr('Several asset paths checked in one call; the reply maps each to true or false under existsByPath.') }, [], ['assetPath', 'assetPaths']),
    EXISTS_OK, READ, READ_POLICY, LOW,
    { topics: ['asset exists', 'does asset exist', 'check asset', 'path exists'], dispatchAction: 'exists',
      whenToUse: ['A path must be tested for an asset, or several paths at once, before creating, importing or referencing one.'],
      whenNotToUse: ['A folder\'s contents must be browsed rather than one path tested (use asset.list).'],
      examples: [ex('Probe for an asset before creating it', { assetPath: '/Game/Meshes/SM_Crate' }, { success: true, exists: false, assetPath: '/Game/Meshes/SM_Crate' })] }
  ),
  r('get_material_stats', 'asset', 'Read what a material or material instance costs and holds: its pixel and vertex shader instructions and samplers, as the material editor\'s Stats panel counts them, its shading model, blend mode and domain, and how many nodes, texture samples, parameters and static switches its graph has.',
    schema({ assetPath: str('Material asset path.') }, ['assetPath']),
    OK, READ, READ_POLICY, LOW,
    { whenToUse: ['It must be known how expensive a material is (its shader instruction count), or its shading model, blend mode, domain, node and parameter counts, or the input pins its Main result node accepts, must be read.'],
      whenNotToUse: ['The individual nodes of a material and their connections are needed (use material.get_material_info).'],
      examples: [ex('Read instruction counts for a material', { assetPath: '/Game/Materials/M_Base' }, { success: true, details: { pixelShaderInstructions: 148, vertexShaderInstructions: 312, shaderSamplers: 3, nodeCount: 12 } })] }
  ),
  r('nanite_rebuild_mesh', 'asset', 'Turn Nanite on (or off, enabled false) for a static or skeletal mesh asset, or several in one call (assetPaths), and set the share of its triangles Nanite keeps; each mesh is rebuilt and saved, and the reply reads naniteEnabled and trianglePercent back from it.',
    schema({ assetPath: str('Static or skeletal mesh asset path (a skeletal one from UE 5.5).'), assetPaths: arr('Several meshes, each turned on, rebuilt and saved in this one call (a whole imported pack, or every heavy mesh get_stats statsKind=frame lists); one mesh that fails does not stop the others. They are done over many frames, so other calls run in between, and cancel_task stops after the mesh at hand.'), trianglePercent: num('Percent of the source triangles Nanite keeps, 0-100 (default 100); left as it was when enabled is false.'), enabled: bool('false turns Nanite off, so the mesh draws its LODs again (default true).') }, [], ['assetPath', 'assetPaths']),
    NANITE_OUT, { ...WRITE, longRunning: true }, WRITE_POLICY, HIGH,
    { dispatchAction: 'manage_render',
      whenToUse: ['A static mesh, or a character with very many triangles, needs Nanite enabled, or the percentage of triangles Nanite keeps changed.', 'Several meshes need Nanite: assetPaths does them all in one call.'],
      whenNotToUse: [
        'A dynamic mesh must be baked into a new Nanite static mesh asset (use manage_geometry.convert_to_nanite).',
        'The mesh is about to be imported (nanite true on asset.import builds it once instead of twice).',
        'Plain LOD levels are wanted for a mesh that will not use Nanite (use asset.process_asset with process=lods).',
        'The mesh has a translucent material slot (glass): Nanite draws only opaque and masked materials, so the call leaves such a mesh as it is (NANITE_UNSUPPORTED_MATERIAL).',
        'A skeletal mesh whose morph targets or cloth the game plays (a talking face, a cape): Nanite moves a mesh by its bones alone, and the reply warns of what stands still.',
      ],
      examples: [ex('Rebuild Nanite data after a mesh edit', { assetPath: '/Game/Meshes/SM_Rock' }, { success: true })] }
  ),
  r('bulk_rename', 'asset', 'Rename multiple assets in one call: by a pattern (search/replace, prefix, suffix) over a folder or a list, or to explicit new names with renames.',
    schema({
      folderPath: str('Folder path for bulk operation.'), assetPaths: arr('Explicit asset paths.'), searchText: str('Search pattern.'), pattern: str('Search pattern (used when searchText is absent).'), replaceText: str('Replacement text.'), replacement: str('Replacement text (used when replaceText is absent).'), prefix: str('Name prefix.'), suffix: str('Name suffix.'), checkoutFiles: bool('Check out files in source control.'),
      renames: {
        type: 'array',
        description: 'Explicit renames, each asset to its own new name in its own folder, all in this one call: [{sourcePath, newName}]. An entry whose asset is missing, or whose newName is taken, is skipped and named under skipped. Replaces the pattern fields.',
        items: { type: 'object', properties: { sourcePath: str('Asset to rename.'), newName: str('New asset name (no folder).') }, required: ['sourcePath', 'newName'], additionalProperties: false },
      },
    }, [], ['assetPaths', 'folderPath', 'renames']),
    OK, NON_IDEMPOTENT, ASKING_WRITE_POLICY, MEDIUM,
    { dispatchAction: 'bulk_rename',
      whenToUse: [
        'A naming convention must be enforced across a folder or a list, such as swapping a prefix or adding a suffix to every asset.',
        'Several unrelated assets must each get a specific new name in one call (the renames list).',
      ],
      whenNotToUse: ['One asset or one folder gets a new name (use asset.rename).'],
      examples: [ex('Re-prefix every mesh in a folder', { folderPath: '/Game/Meshes', searchText: 'Mesh_', replaceText: 'SM_', checkoutFiles: true }, { success: true })] }
  ),
  r('bulk_delete', 'asset', 'Delete every asset under folderPath (subfolders included; the folders stay) or the listed assetPaths, then resolve old redirectors there. An asset something outside the delete still uses is kept and listed in referenced with what uses it, and one something loaded still holds is kept and listed in held with what holds it; deleted lists the paths actually gone.',
    schema({ folderPath: str('Folder whose assets are deleted, subfolders included; the folders themselves stay. Used when assetPaths is absent; only assets the registry has already indexed are found.'), assetPaths: arr('Assets to delete (/Game paths); one that does not exist is skipped.'), fixupRedirectors: bool('Default true. After a delete that removed something, resolve the redirectors that already exist in the folders the assets were deleted from, subfolders included: their referencers are re-pointed and re-saved, then the redirectors nothing points at any more are removed. Deleting creates no redirectors, so this only cleans older ones.') }, [], ['assetPaths', 'folderPath']),
    BULK_DELETE_OUT, DESTRUCTIVE, DESTRUCTIVE_POLICY, HIGH,
    { dispatchAction: 'bulk_delete',
      whenToUse: [
        'Every asset under a folder, or a long list of assets, must be deleted in one call.',
        'Old redirectors in the folders the assets are deleted from must be resolved in the same call (on by default).',
      ],
      whenNotToUse: [
        'An asset others still use must go anyway, breaking what uses it (use asset.delete with force).',
        'The folder itself must be removed as well as its assets (use asset.delete with the folder path).',
      ],
      examples: [ex('Delete two obsolete assets and clean redirectors', { assetPaths: ['/Game/MCPTest/OldA', '/Game/MCPTest/OldB'], fixupRedirectors: true }, { success: true })] }
  ),
  r('source_control_checkout', 'asset', 'Check out assets (paths, or assetPath) in the enabled revision-control provider so they can be edited and submitted. Paths that name no asset in the project are skipped and listed (skipped); none left is NO_VALID_ASSETS, and source control off is SOURCE_CONTROL_DISABLED (turn it on with sourceControlOp=enable). The reply gives checkedOut and assets.',
    schema({ assetPath: ASSET_PATH, paths: arr('Asset paths to check out.') }, []),
    OK, WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { dispatchAction: 'source_control_checkout',
      whenToUse: ['Assets must be checked out of revision control before they are edited.'],
      whenNotToUse: ['The checked-out or modified state of assets is wanted (use asset.query_asset for source control state).'],
      examples: [ex('Check out two materials before editing', { paths: ['/Game/Materials/M_Base', '/Game/Materials/M_Trim'] }, { success: true })] }
  ),
  r('source_control_submit', 'asset', 'Submit (check in) saved assets (paths, or assetPath) to the enabled provider with description as the change description. Paths that name no asset are skipped and listed (skipped); none left is NO_VALID_ASSETS, a provider refusal SUBMIT_FAILED, and source control off SOURCE_CONTROL_DISABLED. The reply gives submitted.',
    schema({ assetPath: ASSET_PATH, paths: arr('Asset paths to submit.'), description: proseStr('Submit description.') }, ['description']),
    OK, WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { dispatchAction: 'source_control_submit',
      whenToUse: ['Checked-out assets must be submitted to the revision-control server with a change description.'],
      whenNotToUse: [
        'Unsaved editor changes must reach disk first (use control_editor.save_all).',
        'Every change in the project is wanted as one Git snapshot, without listing assets (use sourceControlOp=commit_all).',
      ],
      examples: [ex('Submit the edited materials', { paths: ['/Game/Materials/M_Base'], description: 'Retune base material roughness' }, { success: true })] }
  ),
  // The plugin has dispatched source_control_enable since the source-control
  // handlers were written, but no record ever published it, so the only way to
  // put a project under revision control was the editor's own login dialog --
  // the one thing an automation caller cannot reach.
  r('source_control_enable', 'asset', 'Turn revision control on with the provider named (Git, Perforce or Subversion, as the editor registers it), switching from another provider that is on; with that provider already on it reports it. Provider None turns revision control off (previousProvider gives the one that was on). With no provider named it changes nothing and reports the provider in use (None when off) and connected. A provider whose plugin is off or that cannot connect (Subversion needs the project inside a working copy, Perforce a server and workspace, Git a repository at the project root: sourceControlOp=init) is SOURCE_CONTROL_ENABLE_FAILED, and the provider in use before stays selected (provider, providerRestored), so a failed switch is not saved to the settings later editors start with.',
    schema({ provider: str('Provider name as the editor registers it, e.g. Git or Perforce; None turns revision control off. Omit to report the current provider without changing it.') }, []),
    SC_ENABLE_OUT, WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { dispatchAction: 'source_control_enable',
      whenToUse: ['A revision-control provider such as Git or Perforce must be selected before checkout or submit can work.'],
      whenNotToUse: ['Only the state of particular assets is wanted (use asset.query_asset for source control state).'],
      examples: [ex('Point the editor at the Git provider', { provider: 'Git' }, { success: true, provider: 'Git' }), ex('Turn revision control off again', { provider: 'None' }, { success: true, provider: 'None' })] }
  ),
  r('source_control_init', 'asset', 'Put the project under Git: create a repository at the project root when there is none, write an Unreal .gitignore when there is none (Binaries, Intermediate, Saved, DerivedDataCache), stage everything, make the first commit (description, default "Initial commit") and turn the Git provider on. userName and userEmail go to the repository config only and cannot hold quotes or control characters. The reply gives committed, commit (short hash), provider and steps (each git command with its exit code and output); a failing step answers GIT_INIT_FAILED, GIT_ADD_FAILED or GIT_COMMIT_FAILED.',
    schema({ description: str('First commit message. Defaults to "Initial commit".'), userName: str('Commit author name, written to the repository config only.'), userEmail: str('Commit author email, written to the repository config only.') }, []),
    OK, { ...WRITE, longRunning: true }, ASKING_WRITE_POLICY, HIGH,
    { dispatchAction: 'source_control_init',
      whenToUse: ['A project with no repository needs one, with an Unreal .gitignore and a first commit, in one call.'],
      whenNotToUse: ['A Perforce or Subversion provider is wanted; init builds only a Git repository (select the provider with sourceControlOp=enable).'],
      examples: [ex('Put a fresh project under revision control', { description: 'Initial commit', userName: 'Dev', userEmail: 'dev@example.com' }, { success: true, committed: true })] }
  ),
  r('source_control_commit_all', 'asset', 'Stage every change in the project (git add -A, honouring .gitignore) and commit it with description as the message; a clean tree answers success with alreadyClean true and committed false. Needs a repository (NO_REPOSITORY: sourceControlOp=init). userName and userEmail, when sent, go to the repository config and cannot hold quotes or control characters. The reply gives committed, commit and steps.',
    schema({ description: str('Commit message.'), userName: str('Commit author name, written to the repository config only.'), userEmail: str('Commit author email, written to the repository config only.') }, ['description']),
    OK, { ...WRITE, longRunning: true }, ASKING_WRITE_POLICY, HIGH,
    { dispatchAction: 'source_control_commit_all',
      whenToUse: ['A snapshot of every change in the project is wanted as one commit, for example after a batch of edits.'],
      whenNotToUse: [
        'Unsaved editor changes must reach disk first (use control_editor.save_all).',
        'Only chosen assets must go in, or the project uses Perforce or Subversion (use sourceControlOp=submit).',
      ],
      examples: [ex('Snapshot the project after a batch of edits', { description: 'Roster pass: 12 distinct brawler kits' }, { success: true, committed: true })] }
  )
];
