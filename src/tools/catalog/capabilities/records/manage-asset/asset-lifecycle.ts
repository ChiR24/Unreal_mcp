// Asset lifecycle records: list, import, duplicate/rename/move/delete alias
// families, create_folder, search_assets. List and search model bounded
// continuation with max page size 500 and opaque cursor contract.

import type { CapabilityRecordSource } from '../../model.js';
import { ASKING_WRITE_POLICY, arr, arrObj, bool, boundedLimit, boundedPagination, DESTRUCTIVE, DESTRUCTIVE_POLICY, ex, HIGH, LOW, MEDIUM, NON_IDEMPOTENT, num, READ, READ_POLICY, r, str, WRITE, WRITE_POLICY } from './builder.js';
import { schema } from '../shared/record-presets.js';
import { UPLOAD_MAX_LENGTH } from '../../constants.js';

const SOURCE_PATH = str('File to import, inside the project folder: relative to it (Saved/Imports/Crate.fbx) or absolute under it; any other path is refused.');
const DEST_PATH = str('Destination /Game asset path.');

const PAGE_OUTPUT = {
  totalCount: num('Total matched count before pagination.'),
  count: num('Asset count on this page.'),
  limit: num('Applied page size.'),
  offset: num('Applied zero-based offset.'),
  hasMore: bool('True when more results exist beyond the current page.'),
  nextOffset: num('Next-page offset.'),
};

const SEARCH_OUTPUT = schema({
  success: bool('Operation succeeded.'),
  assets: arrObj('Matched assets on this page, each {assetName, assetPath, classPath}.'),
  ...PAGE_OUTPUT
}, ['success']);

const PAGINATED_OUTPUT = schema({
  success: bool('Operation succeeded.'),
  assets: arrObj('Matched assets on this page, each {name, path, class, packagePath}, with tags (includeTags), diskSizeBytes and modifiedAt (includeMetadata).'),
  folders: arr('The folders directly under path (down to depth levels with depth; every one below whose name holds filter with a filter), on the first page only and at most limit of them.'),
  folderCount: num('How many folders matched, on every page; more than folders lists when limit cut them or the page is not the first (list a subfolder to see the rest).'),
  ...PAGE_OUTPUT,
  // handleListAssets resolves both to `... : (cursor ?? null)` / `... : null`, so
  // null is a produced value on the last page, not merely an absent field.
  cursor: { type: ['string', 'null'], description: 'Opaque cursor for the current page, or null when the page was requested without one.' },
  nextCursor: { type: ['string', 'null'], description: 'Opaque cursor for the next page, or null on the last page.' }
}, ['success']);

// What an import made: the asset it is about (a mesh before its animations, materials and textures), the rest, and
// for a skeletal mesh what it is bound to.
const IMPORT_OUTPUT = schema({
  success: bool('Operation succeeded.'), assetPath: str('The imported asset, renamed to the destination name: a mesh when the file holds one.'),
  saved: bool('Whether it was saved.'), alsoImported: arr('Other assets the import made (its takes, materials, textures), at most 50.'), takes: num('How many animation takes came in, when any did.'),
  compressionSettings: str('What a picture is compressed as, when the call said.'),
  reusedMaterials: arr('Materials of the file that were not imported: the folder has ones of these names, which the meshes wear.'),
  mesh: { type: 'object', additionalProperties: false, properties: {
    triangles: num('As drawn: with Nanite its own count, not the fallback\'s.'),
    size: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false, description: 'Its box in cm.' },
    nanite: bool('Whether Nanite is on.'), collisionShapes: num('Static mesh: simple collision shapes; 0 for none.'),
    materials: { type: 'array', items: { type: 'object', properties: { slot: { type: 'string' }, materialPath: { type: 'string' } }, additionalProperties: false }, description: 'Each slot and what it wears, as asset.process_asset mesh_materials takes them.' },
  }, description: 'The mesh: what it is now, so inspect_object need not be asked.' },
  skeleton: str('Skeletal mesh: the skeleton it is bound to.'), physicsAsset: str('Skeletal mesh: its physics asset (empty when none).'),
  bones: num('Skeletal mesh: bones in its reference skeleton.'), morphTargets: num('Skeletal mesh: morph targets it carries.'),
  details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
}, ['success']);
const OK_OUTPUT = schema({ success: bool('Operation succeeded.'), details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' } }, ['success']);

// What a delete took and what it kept (McpAssetDelete.cpp); the lists are there when they hold something.
const DELETE_OUTPUT = schema({
  success: bool('Operation succeeded.'), deletedCount: num('Assets gone, those of a deleted folder counted one by one.'),
  referencedPaths: arr('Kept, because something outside this delete still uses them.'), notFoundPaths: arr('Given paths that nothing is at.'),
  failedToDeletePaths: arr('Not deleted, or gone only until the editor restarts, as each says.'),
  brokenReferences: arr('With force: the packages whose references to a deleted asset now point at nothing.'),
  closedLevel: str('The open level, when it was deleted and closed.'), openLevel: str('The level open after that.'),
  details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
}, ['success']);
// duplicate and duplicate_asset: one handler (McpAssetImportDuplicate.cpp), one asset or a whole folder.
const DUPLICATE_INPUT = schema({
  sourcePath: str('The asset to copy (a /Game package or object path), or a folder: every asset under it is copied, sub-folders kept.'),
  destinationPath: str('Where the copy goes: a folder (one that exists, or ending in /) where it keeps the source name or takes newName, a full asset path, or a bare name, which lands beside the source.'),
  newName: str('Name for the copy: in the destinationPath folder, or beside the source when destinationPath is left out.'),
}, ['sourcePath'], ['destinationPath', 'newName']);
const DUPLICATE_OUTPUT = schema({
  success: bool('Operation succeeded.'),
  assetPath: str('One asset: the copy.'),
  saved: bool('One asset: whether the copy was saved (an unsaved copy is gone after the editor restarts).'),
  sourcePath: str('Folder: the folder copied.'),
  destinationPath: str('Folder: where the copies went.'),
  assetCount: num('Folder: the assets found under it, as far as the asset registry has indexed them.'),
  duplicatedCount: num('Folder: how many were copied; fewer than assetCount means some destinations were taken.'),
  savedCount: num('Folder: how many copies were saved.'),
  details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' },
}, ['success']);

export const ASSET_LIFECYCLE_RECORDS: readonly CapabilityRecordSource[] = [
  r('list', 'asset', 'List assets under a /Game path with bounded pagination and opaque cursor continuation.',
    // path and limit state no default: the gateway sends a declared one on as if the caller had, and the handler then took
    // /Game for a folder that disagrees with the cursor's, and 50 for a limit that overrules pagination's.
    schema({
      path: str('Folder to list (default /Game). With a cursor it may be left out: the cursor carries its folder.'),
      limit: { type: 'number', minimum: 1, maximum: 500, description: 'Page size (1-500, default 50).' },
      offset: num('Zero-based offset into the full result set.'),
      pagination: boundedPagination(500, 50),
      cursor: str('The nextCursor of a previous list, sent as it came to go on after that page. It carries the folder and the place in the list only: send the same filter, classNames, recursive, depth and limit with it.'),
      recursive: bool('Include the assets of every subfolder (default true); false lists only this folder\'s own assets, its subfolders still named under folders.'),
      depth: num('Maximum recursion depth.'),
      classNames: arr('Only assets of these classes: a short class name (Texture2D, StaticMesh, Blueprint) or a class path. Folders are left out then.'),
      includeTags: bool('When true, include asset tags in the listing response.'),
      includeMetadata: bool('When true, include the file size and modification date of each asset (diskSizeBytes, modifiedAt).'),
      filter: str('Substring filter. Listing assets: a case-insensitive match on the asset name, and on the own name of each folder listed. Listing content sources: a case-insensitive match on the source id, which for an engine plugin begins with the folder it lies in (Animation/, Runtime/).')
    }, []),
    PAGINATED_OUTPUT, READ, READ_POLICY, MEDIUM,
    { topics: ['list assets', 'browse folder', 'content browser', 'assets in folder', 'directory listing', 'folder contents'], dispatchAction: 'list', examples: [ex('List first page', { path: '/Game' }, { success: true, assets: [], hasMore: false, nextCursor: null })] }
  ),

  r('import', 'asset', 'Import a file inside the project folder (sourcePath, relative to the project or absolute under it; a path outside is SECURITY_VIOLATION, a missing file SOURCE_NOT_FOUND), or a file uploaded with the call from another machine (sourceData, its bytes in base64, with fileName: it is written under the project\'s Saved/MCP/Imports and stays there as the asset\'s source for reimport, removed again when the import is refused or makes nothing; both given is INVALID_ARGUMENT, a bad fileName or base64 INVALID_ARGUMENT, more than 3 MB OUT_OF_RANGE (a larger file goes in the project folder, with sourcePath), a failed write WRITE_FAILED), as an asset at destinationPath: a folder keeps the file name, an object path names it. An asset already there is replaced only with overwrite (DESTINATION_OCCUPIED otherwise): a plain file replaces it in place, keeping what points at it, while an FBX with skeleton or animation options requires a free destination even with overwrite (REPLACE_FAILED: use a new name or reimport) and refuses an asset beside it that merely has the source file\'s name (SOURCE_NAME_TAKEN: the importer would replace that one). On UE 5.7 and later what else the file makes (more meshes, textures, a skeleton) lands in the same folder and never replaces what is there: one whose name is taken is made as <asset name>_<its name> instead and named in warnings. There overwrite reimports the asset at the destination alone, and into a free destination replaces in place what an earlier import of this same file made, under the name it was given then. Before 5.7, and for an FBX with skeleton or animation options, the engine\'s importer handles the file\'s other assets itself, and with overwrite one named like an asset already in the folder can be replaced. A file\'s material named like a material already there is not made: Interchange reuses that one, and reusedMaterials names it. materialPrefix puts the project\'s own materials on a model in place of the file\'s. skeletonPath imports the animation takes of an FBX, or on UE 5.7 and later of a glTF or GLB, onto that skeleton (IMPORT_FAILED when none comes out), several of them each under its own name; importAnimations on a file that holds no take answers NO_ANIMATION_TAKE (the importer would have made a skeletal mesh of a static one), or with importMesh binds the imported skeletal mesh to it; a result that cannot take the destination name is RENAME_FAILED, and a new name asked while the editor still discovers assets after a start is ASSET_DISCOVERY_RUNNING (call again). The reply names assetPath (the mesh when the file holds one), alsoImported (its takes, materials and textures) and saved (default true); a static or skeletal mesh it made with closed parts wound inside out (up to 1 million triangles are checked) gets a warning naming it, the count and the inspect.check_mesh call that lists them.',
    schema({ sourcePath: SOURCE_PATH, sourceData: { type: 'string', maxLength: UPLOAD_MAX_LENGTH, description: 'Instead of sourcePath: the file itself, its bytes in base64 (at most 3 MB decoded, 4,194,304 characters), for a file not on the editor\'s machine (an upload).' }, fileName: str('With sourceData: the file\'s name with its extension, e.g. NN_Tiny.onnx (letters, digits, _ - . and spaces; no folders); the asset takes this name when destinationPath is a folder.'), destinationPath: str('The folder the asset goes in, e.g. /Game/Imports (it keeps the source file\'s name), or an object path such as /Game/Chars/SK_Hero.SK_Hero to name it. For what is one asset (a picture, a sound, or one animation take: skeletonPath without importMesh) a path that ends in the file\'s own name names the asset too, unless a folder is there.'), overwrite: bool('Replace an asset already at the destination; without it the import is refused with DESTINATION_OCCUPIED. A plain file replaces it in place; an FBX with skeleton or animation options refuses an occupied destination rather than deleting it before import. On UE 5.7 and later a plain file\'s other assets are not replaced beyond what an earlier import of this same file made; before 5.7 a plain import can also replace same-named assets in that folder.'), save: bool('Save the imported asset. Defaults to true; pass false to keep it in memory only.'), nanite: bool('Nanite for every static mesh, and from UE 5.5 skeletal mesh, the file makes or writes over: true on, false off, set before the mesh is built, so no asset.nanite_rebuild_mesh is needed after. One with a translucent material is left without it (warnings); one with morph targets or cloth is warned of, since Nanite moves it by its bones alone. Left out, the importer decides for a new mesh, and one written over keeps its own setting; a warning names a mesh of 100,000 triangles or more left without it.'),
      preserveArea: bool('For leaves, grass and other loose thin pieces, with Nanite, which it turns on: they keep their area as they get small in the distance, where they would thin out (Shape Preservation in the mesh editor; UE 5.1 on). Set before the one build of the import: written as a property afterwards it builds the whole mesh a second time.'), collisionType: { type: 'string', enum: ['box', 'sphere', 'capsule', 'complex', 'none'], description: 'The collision of every static mesh the file makes or writes over, set before it is saved, as asset.process_asset mesh_collision sets it: one shape fitted to its bounds, its own triangles (complex) or none, for what nothing should stand on or run into. Left out, the file\'s own shapes, else a hull the importer fits; a mesh written over keeps what it had, none included.' }, compressionSettings: str('For a picture: what it is for, as texture.configure_texture takes it, with or without TC_. Masks for roughness, metal and occlusion in one, Alpha for a single mask, Normalmap and HDR (all of them without the sRGB of a colour), Grayscale, EditorIcon for a user interface.'), materialPrefix: str('The project\'s own materials in place of the file\'s: the start of their paths, which each material\'s name in the file completes. /Game/Art/Materials/MI_ puts MI_Rust on what the file calls Rust, /Game/Art/Materials/ puts Rust. The file\'s are then not made, nor a texture only they read, and a mesh written over takes the project\'s in place of what an earlier import made (a slot keeps a material somebody gave it); one the project has none for is made from the file, and warnings name it. UE 5.7 and later; not with an FBX\'s skeleton or animation options.'), importAnimations: bool('true: the animation takes of an FBX come with its mesh. A glTF or GLB brings its takes by itself. false leaves takes out (UE 5.7 and later).'), skeletonPath: str('Existing skeleton, e.g. /Game/Chars/SK_Hero_Skeleton. Alone it imports the file\'s animation takes ALONE onto it (implies importAnimations): an FBX\'s, or on UE 5.7 and later those of a glTF or GLB that holds the skinned mesh too, any number at once, several each under its own name, a single one under the name the call gives; with importMesh it binds the imported skeletal mesh to it instead, so the mesh shares that skeleton\'s animations.'), importMesh: bool('With skeletonPath: import the skeletal mesh onto that skeleton (its takes too when importAnimations) instead of the take alone.'), createPhysicsAsset: bool('Skeletal mesh: make a physics asset for it (default true); false makes none.'), physicsAssetPath: str('Skeletal mesh: an existing physics asset to use instead of making one.'), importMorphTargets: bool('Skeletal mesh: import its morph targets (blend shapes).') }, ['destinationPath']),
    IMPORT_OUTPUT, WRITE, { ...WRITE_POLICY, consentRaisedBy: { overwrite: 'explicit' } }, MEDIUM,
    { aliases: ['asset.import_asset'], topics: ['import fbx', 'import file', 'import mesh', 'import static mesh', 'import texture', 'import obj', 'import png', 'import wav', 'import sound file', 'import audio file', 'bring file into project', 'import animation', 'import mocap', 'fbx animation', 'import anim sequence', 'import animations from glb', 'import mp3', 'import 3d model', 'import glb', 'import gltf', 'upload file', 'upload model', 'add file to project', 'import image', 'import skeletal mesh', 'import character model', 'import onto existing skeleton', 'share a skeleton', 'import with existing materials', 'use project materials on import'],
      whenToUse: [
        'A source file (FBX, OBJ, glTF or GLB, PNG, WAV) inside the project folder, or uploaded with the call from another machine, must become an asset at a /Game path.',
        'An FBX animation take, or the many movements of one GLB, must be imported onto an existing skeleton without importing the mesh again.',
        'A character FBX must become a skeletal mesh bound to an existing skeleton (skeletonPath with importMesh), so it plays that skeleton\'s animations; createPhysicsAsset, physicsAssetPath and importMorphTargets shape the rest.',
      ],
      whenNotToUse: [
        'The content is a Fab listing or a downloaded Megascans pack (use asset.import_marketplace_asset with marketplace=fab_listing or megascans).',
        'Ready-made assets from an engine template, plugin or downloaded pack must be copied in as they are (use asset.maintain_content with maintenance=migrate).',
      ],
      examples: [ex('Import FBX', { sourcePath: 'Saved/Imports/mesh.fbx', destinationPath: '/Game/Imports/Mesh' }, { success: true }), ex('Import a model that wears the project\'s own materials', { sourcePath: 'Saved/Imports/Crate.glb', destinationPath: '/Game/Props/SM_Crate.SM_Crate', nanite: true, materialPrefix: '/Game/Materials/MI_' }, { success: true, assetPath: '/Game/Props/SM_Crate' }), ex('Import the movements of a GLB onto an existing skeleton', { sourcePath: 'Saved/Imports/Hero_Moves.glb', destinationPath: '/Game/Chars/Moves', skeletonPath: '/Game/Chars/SK_Hero_Skeleton' }, { success: true, assetPath: '/Game/Chars/Moves/Fly.Fly', takes: 12 }), ex('Import a character onto an existing skeleton', { sourcePath: 'Saved/Imports/Hero.fbx', destinationPath: '/Game/Chars/SK_Hero.SK_Hero', skeletonPath: '/Game/Chars/SK_Mannequin_Skeleton', importMesh: true, createPhysicsAsset: false }, { success: true, assetPath: '/Game/Chars/SK_Hero', skeleton: '/Game/Chars/SK_Mannequin_Skeleton.SK_Mannequin_Skeleton', physicsAsset: '', bones: 68, morphTargets: 0 })] }
  ),

  r('reimport', 'asset', 'Bring assets up to date with their source files, as the Content Browser\'s Reimport does but with no dialog: each from the file it was imported from (its import data), or, for one asset, from sourceFile (a file inside the project, as import takes it). Every asset is checked before any is reimported: ASSET_NOT_FOUND, ENGINE_CONTENT, NOT_REIMPORTABLE (no source file recorded: made in the editor, or a kind never imported) SOURCE_FILE_MISSING (sourceFile not there) and SECURITY_VIOLATION (sourceFile outside the project) change nothing. An asset whose recorded file is gone is listed under missingSources and left as it is; when that leaves none, SOURCE_FILE_MISSING. Saved after (save, default true); editor undo does not take a reimport back. REIMPORT_FAILED names the ones the importer refused (the editor log says why). A reimported static or skeletal mesh with closed parts wound inside out gets a warning, as import gives.',
    schema({
      assetPaths: { type: 'array', items: { type: 'string' }, minItems: 1, maxItems: 50, description: 'The assets to reimport (/Game/Textures/T_Crate).' },
      sourceFile: str('One asset only: reimport it from this file instead, inside the project folder (relative to it, or absolute under it), which then becomes its source. An animation clip whose file holds several takes, and that was not imported from there, needs a file of its take alone.'),
      save: bool('Save each reimported asset (default true).'),
    }, ['assetPaths']),
    schema({
      success: bool('Every asset with a source file on disk was reimported.'),
      assets: { type: 'array', description: 'One row per reimport tried.', items: { type: 'object', additionalProperties: false, properties: {
        assetPath: str('The asset.'), sourceFile: str('The file it was reimported from.'), reimported: bool('Whether the importer took it.'), saved: bool('Whether it was saved.'), reason: str('Why it was not reimported, in the engine\'s words.') } } },
      missingSources: { type: 'array', description: 'Assets left as they are: their recorded source file is not on disk.', items: { type: 'object', additionalProperties: false, properties: {
        assetPath: str('The asset.'), sourceFile: str('The file it records.'), reason: str('Why it was left out.') } } },
      reimported: num('Assets reimported.'),
    }, ['success']),
    WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { aliases: ['asset.reimport_asset'], topics: ['reimport asset', 'reimport texture', 'reimport mesh', 'update asset from source file', 'refresh imported asset', 'source file changed', 'reload from disk'],
      whenToUse: ['A source file (FBX, PNG, WAV) changed on disk and its asset must pick the change up.', 'An asset must take its content from another file in the project (sourceFile).'],
      whenNotToUse: ['A new file must become a new asset (use asset.import).'],
      examples: [ex('Reimport a texture after its PNG changed', { assetPaths: ['/Game/Textures/T_Crate'] }, { success: true, reimported: 1 })] }
  ),

  r('duplicate', 'asset', 'Copy an asset, or a whole folder with its sub-folders, to a new path or name, and save the copies.',
    DUPLICATE_INPUT, DUPLICATE_OUTPUT, WRITE, WRITE_POLICY, MEDIUM,
    { topics: ['copy asset', 'clone asset', 'copy material', 'copy texture', 'duplicate material', 'duplicate material instance', 'duplicate blueprint', 'duplicate data table', 'make copy of asset', 'copy asset to another folder'],
      whenToUse: [
        'An asset needs a copy to edit safely while the original stays unchanged.',
        'A whole folder must be copied with its sub-folders and every asset in it.',
      ],
      whenNotToUse: [
        'The asset keeps its identity but changes name or folder (use asset.rename or asset.move).',
        'A variant of a material with different parameter values is wanted, without copying its graph (use material.create_material_instance).',
      ],
      examples: [ex('Duplicate a material', { sourcePath: '/Game/Materials/M_Base', destinationPath: '/Game/Materials', newName: 'M_Base_Variant' }, { success: true })] }
  ),
  r('duplicate_asset', 'asset', 'Long-form alias for duplicate.',
    DUPLICATE_INPUT, DUPLICATE_OUTPUT, WRITE, WRITE_POLICY, MEDIUM,
    { 
      examples: [ex('Duplicate via the long-form alias', { sourcePath: '/Game/Materials/M_Base', destinationPath: '/Game/Materials', newName: 'M_Base_Variant' }, { success: true })] }
  ),

  r('rename', 'asset', 'Rename an existing asset, or a whole folder, in place; settings that point at it follow.',
    schema({ sourcePath: str('Source /Game asset path, or a folder: a folder is renamed with everything under it.'), destinationPath: DEST_PATH, newName: str('New asset name.') }, ['sourcePath']),
    OK_OUTPUT, NON_IDEMPOTENT, ASKING_WRITE_POLICY, MEDIUM,
    { topics: ['rename asset'],
      whenToUse: [
        'An asset needs a new name in its own folder; settings that point at it (default map, game mode) follow.',
        'A folder must get a new name and every asset under it must go along.',
      ],
      whenNotToUse: [
        'Many assets need new names by pattern, prefix, suffix or a list (use asset.maintain_content with maintenance=bulk_rename).',
        'A copy under a new name is wanted, with the original kept (use asset.duplicate).',
      ],
      examples: [ex('Rename a mesh in place', { sourcePath: '/Game/Meshes/SM_Crate', newName: 'SM_Crate_Large' }, { success: true })] }
  ),
  r('rename_asset', 'asset', 'Long-form alias for rename.',
    schema({ sourcePath: str('Source /Game asset path.'), destinationPath: DEST_PATH, newName: str('New asset name.') }, ['sourcePath']),
    OK_OUTPUT, NON_IDEMPOTENT, ASKING_WRITE_POLICY, MEDIUM,
    { 
      examples: [ex('Rename via the long-form alias', { sourcePath: '/Game/Meshes/SM_Crate', newName: 'SM_Crate_Large' }, { success: true })] }
  ),

  r('move', 'asset', 'Move an asset, or a whole folder, to a new path; references and settings that point at it follow.',
    schema({ sourcePath: str('Source /Game asset path, or a folder: everything under it moves into destinationPath, keeping sub-folders, and the emptied folder is removed.'), destinationPath: DEST_PATH, newName: str('Rename in place instead: the asset keeps its folder and takes this name (used when destinationPath is omitted).') }, ['sourcePath']),
    OK_OUTPUT, NON_IDEMPOTENT, ASKING_WRITE_POLICY, MEDIUM,
    { topics: ['move asset', 'relocate asset', 'move folder', 'rename folder'],
      whenToUse: [
        'An asset must go to another folder; references and project settings (default map, game mode) that point at it follow.',
        'A whole content folder must relocate with its sub-folders; its redirectors are resolved and the emptied source folder is removed.',
      ],
      whenNotToUse: [
        'Only the name changes and the asset stays in its folder (use asset.rename).',
        'The asset must be copied and the original left in place (use asset.duplicate).',
      ],
      examples: [
        ex('Move a texture into a subfolder', { sourcePath: '/Game/Textures/T_Rock', destinationPath: '/Game/Textures/Terrain/T_Rock' }, { success: true }),
        ex('Move a whole game folder', { sourcePath: '/Game/OldGame', destinationPath: '/Game/NewGame' }, { success: true }),
      ] }
  ),

  r('delete', 'asset', 'Permanently delete one or more assets, or whole folders with what is in them (an empty one too), after explicit confirmation.',
    schema({ paths: arr('Several assets to delete in one call, in place of path.'), path: str('Single asset path (alternative to paths).'), assetPath: str('Alias for path (accepted for compatibility).'), force: bool('Delete an asset or folder even when assets outside this delete still use it (their references break and are listed in brokenReferences). Default false: an asset still used is kept and listed in referencedPaths with who uses it, a folder holding one is kept whole, and so is one of this delete that only a kept asset uses. A caller whose token is held to path prefixes never deletes an asset or folder that content outside them still uses, force or not: it is kept and listed in referencedPaths, those users given only as [outside this caller\'s paths], never named or counted. Deleting the open level (or its folder) closes it: the reply names closedLevel and the openLevel the editor made in its place.') }, []),
    DELETE_OUTPUT, DESTRUCTIVE, DESTRUCTIVE_POLICY, HIGH,
    { topics: ['delete asset', 'remove asset', 'destroy asset', 'delete content folder', 'delete empty folder', 'remove empty folders'],
      whenToUse: [
        'One or several assets, or a whole folder, must be removed from the project for good.',
        'An asset should go only if nothing else uses it; a still-referenced asset is kept and reported.',
      ],
      whenNotToUse: [
        'A placed actor must leave the open level, not its asset (use inspect.delete_object).',
        'The assets under a folder must go while the folder stays, with old redirectors there resolved in the same call (use asset.bulk_delete).',
      ],
      examples: [ex('Delete one asset', { paths: ['/Game/MCPTest/Disposable'] }, { success: true })] }
  ),
  r('delete_asset', 'asset', 'Long-form alias for delete.',
    schema({ paths: arr('Several assets to delete in one call, in place of path.'), path: str('Single asset path.'), assetPath: str('Alias for path (accepted for compatibility).'), force: bool('Delete an asset or folder even when assets outside this delete still use it (their references break and are listed in brokenReferences). Default false: an asset still used is kept and listed in referencedPaths with who uses it, a folder holding one is kept whole, and so is one of this delete that only a kept asset uses. A caller whose token is held to path prefixes never deletes an asset or folder that content outside them still uses, force or not: it is kept and listed in referencedPaths, those users given only as [outside this caller\'s paths], never named or counted. Deleting the open level (or its folder) closes it: the reply names closedLevel and the openLevel the editor made in its place.') }, []),
    OK_OUTPUT, DESTRUCTIVE, DESTRUCTIVE_POLICY, HIGH,
    { 
      examples: [ex('Delete a single asset by path', { path: '/Game/MCPTest/Disposable' }, { success: true })] }
  ),
  r('delete_assets', 'asset', 'Plural-form alias for delete.',
    schema({ paths: arr('Several assets to delete in one call, in place of path.'), path: str('Single asset path.'), assetPath: str('Alias for path (accepted for compatibility).'), force: bool('Delete an asset or folder even when assets outside this delete still use it (their references break and are listed in brokenReferences). Default false: an asset still used is kept and listed in referencedPaths with who uses it, a folder holding one is kept whole, and so is one of this delete that only a kept asset uses. A caller whose token is held to path prefixes never deletes an asset or folder that content outside them still uses, force or not: it is kept and listed in referencedPaths, those users given only as [outside this caller\'s paths], never named or counted. Deleting the open level (or its folder) closes it: the reply names closedLevel and the openLevel the editor made in its place.') }, []),
    OK_OUTPUT, DESTRUCTIVE, DESTRUCTIVE_POLICY, HIGH,
    { 
      examples: [ex('Delete several assets in one call', { paths: ['/Game/MCPTest/DisposableA', '/Game/MCPTest/DisposableB'] }, { success: true })] }
  ),

  r('create_folder', 'asset', 'Create a Content Browser folder at path (under /Game or another allowed root); one that exists already answers success with alreadyExisted true. An empty folder may be gone after an editor restart until an asset is saved in it.',
    schema({ path: str('Folder path, e.g. /Game/Art/Props; a path outside the allowed roots is refused (INVALID_PATH).') }, ['path']),
    OK_OUTPUT, WRITE, WRITE_POLICY, LOW,
    { topics: ['make folder', 'new folder', 'create directory'],
      whenToUse: [
        'A new empty folder is wanted in the content browser, for example to organise assets before moving them in.',
        'A folder must be ensured at a path without knowing whether it exists; alreadyExisted in the reply says which it was.',
      ],
      whenNotToUse: [
        'An existing folder must change name or location (use asset.rename or asset.move).',
        'The folder exists and its contents must be seen (use asset.list).',
      ],
      examples: [ex('Create folder', { path: '/Game/NewFolder' }, { success: true })] }
  ),

  r('search_assets', 'asset', 'Find or search assets by text, class, or package path with bounded pagination.',
    schema({
      searchText: str('Text to search for.'),
      classNames: arr('Asset classes to filter: a short class name (StaticMesh, Blueprint, ObjectRedirector, InputMappingContext) or a full class path (/Script/Engine.StaticMesh).'),
      packagePaths: arr('Package paths to search within.'),
      recursivePaths: bool('Search the subfolders of packagePaths too (default true).'),
      recursiveClasses: bool('Recurse into child classes.'),
      limit: boundedLimit(500, 50),
      offset: num('Zero-based offset into the full result set.')
    }, []),
    SEARCH_OUTPUT, READ, READ_POLICY, MEDIUM,
    { aliases: ['asset.find_assets'], topics: ['find assets', 'search assets', 'assets by class', 'filter assets', 'query assets', 'assets of type', 'list sounds', 'list sound cues', 'list materials', 'list textures', 'list images', 'list meshes', 'list blueprints', 'list widget blueprints', 'list animations'],
      whenToUse: ['Assets must be found across the project by name, class, folder or asset-registry tag.'],
      whenNotToUse: ['Actors placed in the open level must be found (use control_actor.find).'],
      examples: [ex('Search materials by name',
        { searchText: 'M_Rock', classNames: ['Material'], packagePaths: ['/Game/Materials'], recursivePaths: true, limit: 25 },
        { success: true, assets: [{ assetName: 'M_Rock', assetPath: '/Game/Materials/M_Rock.M_Rock', classPath: '/Script/Engine.Material' }], totalCount: 1, count: 1, limit: 25, offset: 0, hasMore: false, nextOffset: 1 })] }
  ),

  // search_assets matches asset names only; this reads what the assets and the open level contain.
  r('find_text', 'asset', 'Find where a piece of text appears: Blueprint graph nodes by title (every call of a function, by its name as the graph shows it), literals, assets picked on pins and comments, variable and component defaults (a reference to another asset matches by its path, so a sound name finds the node or component that plays it), widget texts, DataTable rows, String Table entries, and the actors of the open level.',
    schema({
      searchText: str('Text to search for.'),
      packagePaths: arr('Package paths to search within.'),
      caseSensitive: bool('Match letter case (default false).'),
      includeLevel: bool('Also search the actors and components of the open level: true or false outright; omitted, only when that level lies under packagePaths (always with the default /Game).'),
      limit: boundedLimit(500, 50)
    }, ['searchText']),
    schema({
      success: bool('Operation succeeded.'),
      matches: arrObj('Each match: asset, where (graph and node title, widget, row, string key or actor label), field, the full text, and nodeId for a graph literal.'),
      matchCount: num('Every match found; more than the matches returned when truncated.'),
      scannedAssets: num('Blueprints, DataTables and String Tables searched.'),
      truncated: bool('True when limit cut the list; raise limit to see the rest.')
    }, ['success', 'matches', 'matchCount']),
    READ, READ_POLICY, MEDIUM,
    { topics: ['find text', 'search text', 'find string', 'where is text used', 'text in widgets', 'text in blueprints', 'find literal'],
      whenToUse: ['A piece of text, such as a UI label or dialogue line, must be traced to the Blueprint, widget, table row or level actor holding it.'],
      whenNotToUse: ['One known Blueprint graph must be read node by node (use blueprint.inspect_graph).'],
      examples: [ex('Find a string in the UI and the open level',
        { searchText: 'Game Over', packagePaths: ['/Game/UI'] },
        { success: true, matches: [{ asset: '/Game/UI/WBP_HUD.WBP_HUD', where: 'GameOverText', field: 'Text', text: 'Game Over' }], matchCount: 1, scannedAssets: 12, truncated: false })] }
  )
];
