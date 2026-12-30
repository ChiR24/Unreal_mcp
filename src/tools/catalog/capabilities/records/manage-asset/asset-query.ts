// Asset query/analysis records: dependency graphs, source control state,
// metadata, tags, validation, redirectors, thumbnails, reports, and the two
// graph capabilities (analyze_graph reads the nodes inside one asset,
// get_asset_graph walks package references).

import type { CapabilityRecordSource } from '../../model.js';
import { ASKING_WRITE_POLICY, arr, arrObj, bool, ex, LOW, MEDIUM, num, READ, READ_POLICY, r, str, WRITE, WRITE_POLICY } from './builder.js';
import { schema } from '../shared/record-presets.js';

const ASSET_PATH = str('Canonical /Game asset path.');
const OK = schema({ success: bool('Operation succeeded.'), details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' } }, ['success']);
// The list is the reply: declared, so it is not folded under details (where options.omit ["details"] emptied the reply).
const DEPENDENCIES_OK = schema({
  success: bool('Operation succeeded.'),
  dependencies: arr('The packages the asset uses directly, sorted by name. Absent with referencers true.'),
  referencers: arr('With referencers true: the packages that use the asset directly, sorted by name.'),
}, ['success']);

// The graph walk is bounded (depth clamped, total nodes capped) so it always
// returns instead of running unbounded on the game thread — previously it could
// produce NO response at all until the transport timed out after 300 s. These
// fields carry the graph and say plainly when the result was cut short; without
// declaring them, output projection would drop the graph itself.
const GRAPH_OK = schema({
  success: bool('Operation succeeded.'),
  graph: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Adjacency map of asset path -> array of dependency paths.' },
  nodeCount: num('Number of distinct assets visited.'),
  maxDepth: num('Traversal depth actually used after clamping.'),
  truncated: bool('True when the walk hit the depth or node ceiling and the graph is partial.'),
}, ['success']);

// analyze_graph does NOT share GRAPH_OK. Despite the adjacent name it runs a
// different handler (…/Analysis/…GraphReport.cpp) that inspects the node graph
// INSIDE one material or Blueprint, and emits none of GRAPH_OK's fields but
// `nodeCount`. Under GRAPH_OK, output projection therefore discarded the whole
// analysis and left a bare success — the report the capability exists to give.
const ANALYZE_GRAPH_OK = schema({
  success: bool('Operation succeeded.'),
  assetPath: ASSET_PATH,
  assetClass: str('Concrete UClass name of the analyzed asset.'),
  graphType: str('Graph kind analyzed: Material, Blueprint, None, or the class of an asset whose graph another action reads (see nextCall).'),
  nodeCount: num('Material expression nodes in the graph.'),
  parameterCount: num('Material parameter expressions in the graph.'),
  textureSampleCount: num('Texture sample expressions in the graph.'),
  parameters: arr('Material parameter names.'),
  isMaterialInstance: bool('True when the asset is a material instance.'),
  isTwoSided: bool('True when the material renders two-sided.'),
  isMasked: bool('True when the material uses masked blending.'),
  blendMode: str('Material blend mode enum name.'),
  shadingModel: str('First matching shading model name.'),
  blueprintType: str('Blueprint kind: Class, Interface, MacroLibrary, or FunctionLibrary.'),
  totalNodes: num('Total nodes across every Blueprint graph.'),
  graphCount: num('Number of graphs in the Blueprint.'),
  graphs: arrObj('Per-graph breakdown (name, nodeCount).'),
  message: str('Explanation when the asset type carries no graph, or which action reads it.'),
  nextCall: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'A MetaSound, Niagara or Behavior Tree asset: the execute call of the action that reads its graph.' },
}, ['success']);

export const ASSET_QUERY_RECORDS: readonly CapabilityRecordSource[] = [
  r('get_dependencies', 'asset', 'List the packages an asset uses (dependencies), or with referencers the packages that use it (referencers). Direct packages only; lookup "graph" walks dependencies recursively.',
    schema({
      assetPath: ASSET_PATH,
      referencers: bool('List the packages that USE this asset (Blueprints that spawn it, levels that place it) instead of the ones it uses; check this before deleting or replacing an asset.'),
    }, ['assetPath']),
    DEPENDENCIES_OK, READ, READ_POLICY, MEDIUM,
    { whenToUse: [
        'Before deleting or replacing an asset, the packages, Blueprints and levels that use it must be listed.',
        'The packages an asset itself uses must be listed (direct ones only).',
      ],
      whenNotToUse: ['The node graph inside a material or Blueprint is wanted, not package links (use asset.query_asset with lookup=graph).'],
      examples: [ex('List the Blueprints and levels that use a Niagara system', { assetPath: '/Game/FX/NS_Puff', referencers: true }, { success: true, referencers: ['/Game/Blueprints/BP_Chimney', '/Game/Maps/L_Village'] })] }
  ),

  r('get_source_control_state', 'asset', 'Retrieve source-control state for an asset.',
    schema({ assetPath: ASSET_PATH, assetPaths: arr('Several asset paths to query in one call.'), recursive: bool('Also report every /Game package the assets depend on, transitively (up to 512).') }, [], ['assetPath', 'assetPaths']),
    OK, READ, READ_POLICY, LOW,
    { whenToUse: ['Before editing, it must be known whether assets are checked out, modified or held by someone else.'],
      whenNotToUse: ['Assets must be checked out or submitted (use asset.source_control).'],
      examples: [ex('Check whether a mesh is checked out', { assetPath: '/Game/Meshes/SM_Crate' }, { success: true })] }
  ),

  r('analyze_graph', 'asset', 'Analyze the node graph inside a material or Blueprint asset; a MetaSound, Niagara or Behavior Tree asset answers with the nextCall that reads its graph.',
    schema({ assetPath: ASSET_PATH }, ['assetPath']),
    ANALYZE_GRAPH_OK, READ, READ_POLICY, MEDIUM,
    { whenToUse: ['A material or Blueprint must be summarised: node counts, parameters, blend mode or graph count.'],
      whenNotToUse: ['One Blueprint\'s variables, functions or components are wanted (use blueprint.get_blueprint).'],
      examples: [ex('Inspect a material\'s expression graph', { assetPath: '/Game/Materials/M_Base' },
        { success: true, graphType: 'Material', nodeCount: 4, parameterCount: 2, blendMode: 'BLEND_Opaque' })] }
  ),

  r('get_asset_graph', 'asset', 'Retrieve the asset reference graph directly via the get_asset_graph bridge action.',
    schema({ assetPath: ASSET_PATH, maxDepth: num('Maximum traversal depth (clamped to 8).') }, ['assetPath']),
    GRAPH_OK, READ, READ_POLICY, MEDIUM,
    { whenToUse: ['The reference graph of an asset must be walked several levels deep in one call (depth is capped at 8).'],
      whenNotToUse: [
        'Only the direct packages an asset uses, or the packages that use it, are needed (use lookup=dependencies, which is cheaper).',
        'A material\'s package references are wanted; a plain material answers here with its expression nodes (use lookup=dependencies).',
      ],
      examples: [ex('Read the reference graph through the direct bridge route', { assetPath: '/Game/Materials/M_Base', maxDepth: 2 }, { success: true })] }
  ),

  r('create_thumbnail', 'asset', 'Render the preview of an asset and store it as its thumbnail (the asset is left unsaved; engine content keeps its own), or write it as a PNG when outputPath is given (the asset stays as it is). The renderer draws it, so an editor that does not render (-nullrhi) refuses it (NO_RENDERER).',
    schema({ assetPath: ASSET_PATH, width: num('Thumbnail width in pixels (default 512, 1 to 4096).'), height: num('Thumbnail height in pixels (default 512, 1 to 4096).'), outputPath: str('Project-relative PNG file to write, e.g. Saved/Thumbnails/SM_Crate.png.'), overwrite: bool('Replace a file already at an outputPath outside Saved (default false: FILE_EXISTS, nothing rendered); under Saved a picture replaces the last one without it.') }, ['assetPath']),
    OK, WRITE, { ...WRITE_POLICY, consentRaisedBy: { overwrite: 'explicit' } }, LOW,
    { dispatchAction: 'generate_thumbnail',
      whenToUse: ['An asset needs a preview image, optionally written as a PNG file inside the project.'],
      whenNotToUse: ['The image should show the editor viewport or a level camera view (use control_editor.screenshot).', 'The asset is only to be looked at (use asset.preview_asset, which hands the picture back).'],
      examples: [ex('Render a 256x256 thumbnail', { assetPath: '/Game/Meshes/SM_Crate', width: 256, height: 256 }, { success: true })] }
  ),

  r('set_tags', 'asset', 'Set tags on an asset, stored as package metadata: each tag name is written with the value "true".',
    schema({ assetPath: ASSET_PATH, tags: arr('Tag names to set; each is written as package metadata with the value "true".') }, ['assetPath', 'tags']),
    OK, WRITE, WRITE_POLICY, LOW,
    { dispatchAction: 'set_tags',
      whenToUse: ['Simple labels such as Reviewed or Prop must be attached to an asset as package metadata; the change stays unsaved until the asset is saved.'],
      whenNotToUse: [
        'Actors in a level need a tag (use control_actor.add_tag).',
        'Assets must be found by the tag afterwards. asset.query_asset lookup=by_tag reads the asset registry, which carries a package-metadata tag only when its name is listed under Project Settings > Asset Manager > Metadata Tags For Asset Registry and the asset has been saved; otherwise it finds nothing.',
        'The tags on an asset must be read back (use asset.inspect_asset lookup=metadata, which lists them under metadata at once).',
      ],
      examples: [ex('Tag an asset for review, as package metadata', { assetPath: '/Game/Meshes/SM_Crate', tags: ['Reviewed', 'Prop'] }, { success: true })] }
  ),

  r('get_metadata', 'asset', 'Retrieve metadata and tags for an asset.',
    schema({ assetPath: ASSET_PATH }, ['assetPath']),
    schema({ success: bool('Operation succeeded.'), assetPath: ASSET_PATH, tags: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Asset Registry tags (key-value). A tag written by set_tags appears here only when its name is listed under Project Settings > Asset Manager > Metadata Tags For Asset Registry.' }, metadata: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Package metadata (key-value): what set_metadata wrote, and each set_tags tag as its name with the value "true".' } }, ['success']),
    READ, READ_POLICY, LOW,
    { whenToUse: ['What was recorded on an asset must be read back: its registry tags and the package metadata that asset.set_metadata writes, tags included (a tag set with kind=tags shows under metadata as "true").'],
      whenNotToUse: ['The asset\'s own values are wanted, such as a texture size or material parameters (use texture.get_texture_info or material.get_material_info).'],
      examples: [ex('Read metadata for a mesh', { assetPath: '/Game/Meshes/SM_Crate' }, { success: true, assetPath: '/Game/Meshes/SM_Crate', metadata: { Author: 'ArtTeam' } })] }
  ),

  r('set_metadata', 'asset', 'Set metadata key-value pairs on an asset.',
    schema({ assetPath: ASSET_PATH, metadata: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Metadata key-value pairs.' } }, ['assetPath', 'metadata']),
    OK, WRITE, WRITE_POLICY, LOW,
    { dispatchAction: 'set_metadata',
      whenToUse: ['Key and value notes such as author or revision must be attached to an asset; the change stays unsaved until the asset is saved.'],
      whenNotToUse: [
        'The stored values must be read back (use asset.inspect_asset).',
        'A property of the asset itself must change (use inspect.set_property).',
      ],
      examples: [ex('Record authoring provenance', { assetPath: '/Game/Meshes/SM_Crate', metadata: { Author: 'ArtTeam', Revision: '3' } }, { success: true })] }
  ),

  r('validate', 'asset', 'Confirm an asset exists and loads. It runs no content, reference or data checks.',
    schema({ assetPath: ASSET_PATH }, ['assetPath']),
    OK, READ, READ_POLICY, MEDIUM,
    { whenToUse: ['An asset must be confirmed to exist and load before other calls rely on it (no content, reference or data checks are run).'],
      whenNotToUse: ['Every asset in a folder must be checked for load errors (use system_control.validate_assets).'],
      examples: [ex('Confirm a material exists and loads', { assetPath: '/Game/Materials/M_Base' }, { success: true })] }
  ),

  r('diff_asset', 'asset', 'Compare a Blueprint, DataTable or data asset with its saved file (its unsaved edits) or with another asset: changed, added and removed properties and class defaults, Blueprint components and graph changes, DataTable rows. Read-only.',
    schema({
      assetPath: ASSET_PATH,
      againstPath: str('Another asset of the same kind to compare with, such as a duplicate kept as a backup. Omitted, the asset is compared with its own saved file, so the reply lists its unsaved edits.'),
    }, ['assetPath']),
    schema({
      success: bool('Operation succeeded.'),
      assetPath: ASSET_PATH,
      against: str('What the asset was compared with: "saved file", or the againstPath asset.'),
      identical: bool('True when nothing differs.'),
      propertyChanges: arrObj('Saved properties that differ, at most 50: object (asset, defaults for a Blueprint\'s class defaults, component <name>, or row <name>), property, change (changed, added or removed) and now and saved (the other side) as text, each cut at 200 characters.'),
      componentChanges: arrObj('Blueprint components added, removed, or moved to another class or parent, at most 50: component, change, now and saved; a component\'s changed values are under propertyChanges.'),
      graphChanges: arrObj('Blueprint graph changes, at most 50, node moves left out: graph, change (graph added, graph removed, node added, node removed, or changed), node and nodeId when a node is named (nodeId is the live graph\'s node where it has one), and detail, the engine\'s own description.'),
      rowChanges: arrObj('DataTable rows added or removed, at most 50: row and change; a changed row\'s values are under propertyChanges.'),
      truncated: bool('True when a list was cut at 50.'),
    }, ['success']),
    READ, READ_POLICY, MEDIUM,
    { whenToUse: ['What changed in an asset since it was last saved must be known before saving or discarding it.', 'Two versions of an asset must be compared, such as a backup copy and the current one.'],
      whenNotToUse: ['The asset\'s current values are wanted (use blueprint.get_blueprint or inspect.get_property).', 'A level or another kind of asset must be compared; only Blueprints, DataTables and data assets are.'],
      examples: [ex('List the unsaved edits of a Blueprint', { assetPath: '/Game/Blueprints/BP_Door' }, {
        success: true, assetPath: '/Game/Blueprints/BP_Door.BP_Door', against: 'saved file', identical: false,
        propertyChanges: [{ object: 'defaults', property: 'OpenSpeed', change: 'changed', now: '2.000000', saved: '1.000000' }],
        componentChanges: [],
        graphChanges: [{ graph: 'EventGraph', change: 'node added', node: 'Print String', nodeId: '6F1D2B9E4C0A4E7B8D3F2A1B0C9D8E7F', detail: 'Added Node Print String' }],
        rowChanges: [],
      })] }
  ),

  r('fixup_redirectors', 'asset', 'Fix up redirector assets in a directory.',
    schema({ directoryPath: str('Directory path to fix up.'), path: str('Alternative directory path.'), checkoutFiles: bool('Check the referencing packages out of source control before resaving them.') }, [], ['directoryPath', 'path']),
    OK, WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { dispatchAction: 'fixup_redirectors',
      whenToUse: ['Redirectors left in a folder by earlier moves or renames must be resolved: referencers are repointed and the redirectors deleted.'],
      whenNotToUse: ['Redirectors should only be listed before anything changes (use asset.query_asset with lookup=search and classNames ObjectRedirector).'],
      examples: [ex('Clean up redirectors left by a move', { directoryPath: '/Game/Meshes' }, { success: true })] }
  ),

  r('refresh_blueprints', 'asset', 'Refresh every node of the Blueprints under a folder (or listed), then compile and save each; run it after renaming or moving classes so casts and node titles follow.',
    schema({ folderPath: str('Folder path for bulk operation.'), assetPaths: arr('Explicit asset paths.') }, [], ['assetPaths', 'folderPath']),
    OK, { ...WRITE, longRunning: true }, ASKING_WRITE_POLICY, MEDIUM,
    { dispatchAction: 'refresh_blueprints',
      whenToUse: ['Blueprints in a folder or a list need every node refreshed, then compiled and saved, for example after a class was renamed.'],
      whenNotToUse: ['One Blueprint only needs compiling (use blueprint.compile).'],
      examples: [ex('Refresh the Blueprints after a class rename', { folderPath: '/Game/Blueprints' }, { success: true })] }
  ),

  r('unload_assets', 'asset', 'Unload saved assets that nothing uses (those listed, or every loaded one under a folder), as the Content Browser\'s Unload does: the editor keeps what it has loaded until it closes, and a loop over hundreds of meshes fills the memory. Each is read from its file again when something asks for it; no file and no undo step changes.',
    schema({ folderPath: str('Unload what is loaded under this folder, subfolders included.'), assetPaths: arr('The assets to unload.') }, [], ['assetPaths', 'folderPath']),
    schema({
      success: bool('Operation succeeded.'),
      unloaded: arr('The assets that are out of memory now. One that was not loaded is not listed.'),
      kept: arrObj('The loaded ones that stay, each {assetPath, reason}: unsaved changes, open in its editor, a class, a level, or who uses it.'),
      freedMegabytes: num('Memory the editor gave back.'),
    }, ['success']),
    WRITE, WRITE_POLICY, MEDIUM,
    { dispatchAction: 'unload_assets',
      whenToUse: ['The editor has grown over many assets that were read, exported or imported, and its memory is wanted back without a restart.'],
      whenNotToUse: ['The assets are to be removed from the project (use asset.delete).'],
      examples: [ex('Give back the memory of a folder of meshes after exporting them', { folderPath: '/Game/Meshes' }, { success: true, unloaded: ['/Game/Meshes/SM_Rock'], kept: [{ assetPath: '/Game/Meshes/SM_Tree', reason: 'it is used by /Game/Maps/L_Forest' }], freedMegabytes: 240 })] }
  ),

  r('reload_assets', 'asset', 'Read assets again from their files in place of what the editor holds, as the Content Browser\'s Reload does; what uses them wears the ones read. Unsaved changes are dropped only with discardUnsaved (DIRTY_PACKAGES otherwise). The engine clears the undo history with it and compiles the Blueprints that use them.',
    schema({ folderPath: str('Reload what is loaded under this folder, subfolders included. For more than three assets the open level is closed and opened again, where it is saved, no asset is open in its editor and no other call is at work: seconds in all. With the level open the editor reads one after the other, two to three seconds each, and does nothing else.'), assetPaths: arr('The assets to reload.'), discardUnsaved: bool('Drop their unsaved changes; without it an asset that has some refuses the call.') }, [], ['assetPaths', 'folderPath']),
    schema({
      success: bool('Operation succeeded.'),
      reloaded: arr('The assets read again. One that was not loaded is not listed: its file is what is read next.'),
      kept: arrObj('Those left as they are, each {assetPath, reason}: a level, engine content, or never saved.'),
      unsavedPackages: arr('With DIRTY_PACKAGES: the assets with unsaved changes.'),
      freedMegabytes: num('Memory the editor gave back: of a mesh imported in this session it keeps the source it saved until the mesh is read again, 40 to 90 MB for one of 200,000 triangles.'),
    }, ['success']),
    WRITE, WRITE_POLICY, MEDIUM,
    { dispatchAction: 'reload_assets',
      whenToUse: ['An asset in the editor is not what its file holds (a script stopped after an import, filesNotUndone; a file changed outside the editor), and the file is right.', 'The unsaved changes of an asset are to be thrown away.'],
      whenNotToUse: ['The source file of an import changed (use asset.reimport).', 'A level is meant (use manage_level.load).'],
      examples: [ex('Take a mesh as its file holds it', { assetPaths: ['/Game/Meshes/SM_Rock'], discardUnsaved: true }, { success: true, reloaded: ['/Game/Meshes/SM_Rock'], kept: [] })] }
  ),

  r('find_by_tag', 'asset', 'Find /Game assets that carry an asset-registry tag, optionally with a given value (compared ignoring case).',
    schema({ tag: str('Asset-registry tag name, for example ParentClass, which every Blueprint carries.'), value: str('Optional tag value to match, ignoring case.') }, ['tag']),
    OK, READ, READ_POLICY, LOW,
    { whenToUse: ['Assets under /Game must be found by an asset-registry tag, optionally with one value, such as the ParentClass tag every Blueprint carries. A tag written by asset.set_metadata with kind=tags is in the registry only when its name is listed under Project Settings > Asset Manager > Metadata Tags For Asset Registry and the asset has been saved; otherwise nothing matches (asset.inspect_asset lookup=metadata reads one asset).'],
      whenNotToUse: ['Actors placed in the open level must be found (use control_actor.find).'],
      examples: [ex('Find every Blueprint by its ParentClass registry tag', { tag: 'ParentClass' }, { success: true })] }
  ),

  r('generate_report', 'asset', 'Report the assets under a directory (default /Game, subfolders included): reportType summary (default) lists every one with name, path and class; unreferenced lists only those no other package refers to, hard or soft, as the saved packages record it, and that no project config file names (levels and redirectors left out): candidates to delete, though a primary asset the asset manager cooks, or one code loads by path, can still be in use. The asset registry never sees a reference from a config file (Config/*.ini and Saved/Config/*.ini, one folder down included: a default map or game mode, or the parent materials an importer copies from, kept in its per-user settings), so an asset only a config file names is never offered for deletion: it comes apart under configReferenced, with the files that name it. Only those asset paths and file names are reported, never another config value. For a caller whose token is held to path prefixes, only referencers inside them count (references from outside them are not read, as audit_project\'s unused reads none), so its own asset that only content outside them uses is listed, and the report does not change when that content does; delete keeps such an asset all the same. outputPath also writes the report as a JSON file in the project.',
    schema({ directory: str('Directory to report on (default /Game).'), reportType: str('summary (default): every asset; unreferenced: only the assets nothing refers to, neither a saved package nor a project config file (those only a config file names are listed apart under configReferenced); for a caller held to path prefixes, nothing inside them.'), outputPath: str('A project-relative file to write the report to as JSON.') }, []),
    schema({
      success: bool('Operation succeeded.'),
      directory: str('The directory reported on.'),
      reportType: str('The report made.'),
      assetCount: num('Assets listed.'),
      scanned: num('Assets under the directory.'),
      assets: { type: 'array', description: 'The assets; with reportType unreferenced, the candidates to delete.', items: { type: 'object', additionalProperties: false, properties: { name: str('Asset name.'), path: str('Object path.'), class: str('Class path.') } } },
      configReferenced: { type: 'array', description: 'reportType unreferenced: the assets no package refers to that a project config file names, so NOT candidates to delete (deleting one breaks the setting that names it, such as the parent materials an importer copies from). Each lists configFiles, the files that name it.', items: { type: 'object', additionalProperties: false, properties: { name: str('Asset name.'), path: str('Object path.'), class: str('Class path.'), configFiles: arr('The project-relative config files that name it, such as Config/DefaultEngine.ini or Saved/Config/WindowsEditor/<Plugin>.ini.') } } },
      outputPath: str('The file written, when outputPath was given.'),
      fileWritten: bool('Whether that file was written.'),
    }, ['success']),
    READ, READ_POLICY, MEDIUM,
    { topics: ['find unused assets', 'unreferenced assets', 'assets nothing uses'],
      whenToUse: ['Every asset under a directory, with name, path and class, must be listed in one reply, optionally saved as a JSON file in the project.', 'Cleanup: which assets does nothing use (reportType unreferenced)?'],
      whenNotToUse: ['A paged view of one folder is enough (use asset.list); the report returns the whole tree unpaged.', 'One asset\'s users are wanted (lookup dependencies with referencers).'],
      examples: [ex('Report on the Meshes directory', { directory: '/Game/Meshes', reportType: 'summary', outputPath: 'Saved/Reports/Meshes.json' }, { success: true }),
        ex('Find the assets nothing uses under /Game/Props', { directory: '/Game/Props', reportType: 'unreferenced' }, { success: true })] }
  ),
  r('audit_localization', 'asset', 'Audit the game\'s translations as the game will show them: every game localization target (Localization Dashboard) loaded as the engine compiles it (its gathered manifest and each culture\'s archive), and for each text in each foreign culture the runtime text the compiled .locres holds, judged against the native text. Findings per text: missing (no translation: the source shows), stale (translated from a source that has changed since, so the engine drops it and the source shows), untranslated (the translation is the source word for word though it has letters), arguments (format arguments such as {0}, {Name} or a plural, or rich text tags such as <Bold>, differ: the game prints a raw brace or drops a value), too_long (more than maxExpansion times the source, past 8 characters, or over maxChars: it overflows the box the source was laid out in). Per culture: no_archive (never gathered for), not_compiled (no .locres: the game shows none of it), locres_stale (older than the archive: old translations show until compiled). Per target: not_gathered, no_native_culture. Optional texts are not reported missing. Read-only.',
    schema({
      target: str('One localization target by name (default every game target); a name the project lacks refuses with TARGET_NOT_FOUND and the names it has.'),
      cultures: arr('Foreign cultures to check, such as ["fr", "de"] (default every culture the target supports but its native one).'),
      maxExpansion: num('How many times the source\'s length a translation may be before too_long (default 1.4; must be above 1).'),
      maxChars: num('A hard cap on a translation\'s length in characters (default 0: none).'),
      maxRows: num('Most findings listed (0 to 1000, default 50); findingCount is the full count.'),
    }, []),
    schema({
      success: bool('Operation succeeded.'),
      targets: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each target: {target, nativeCulture, cultures: {<culture>: {texts, <kind>: count}}}.' },
      findings: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Findings: {target, culture, kind, detail, and for a text namespace, key, source, translation}.' },
      findingCount: num('Findings in all, before maxRows.'),
      truncated: bool('Whether findingCount is more than were listed.'),
    }, ['success']),
    READ, READ_POLICY, MEDIUM,
    { topics: ['localization audit', 'missing translations', 'stale translations', 'untranslated text', 'format arguments', 'text too long', 'translation overflow', 'locres', 'localization dashboard'],
      whenToUse: ['Before shipping a language: which texts are missing, stale or untranslated, which break format arguments or rich text, and which will overflow their box.', 'After a gather or an import: whether the target must be compiled again.'],
      whenNotToUse: ['Gathering, importing or compiling the texts: this only reads what the Localization Dashboard produced.'],
      examples: [ex('Check the French and German translations', { cultures: ['fr', 'de'] }, { success: true }),
        ex('Every target, with a 30-character cap for buttons', { maxChars: 30 }, { success: true })] }
  ),
  r('audit_project', 'asset', 'Audit the project as Datalog: the asset registry and, with level, the open level are written as facts, and each audit is a rule set over them, evaluated exactly (clingo\'s grounder computes the one least model); rules adds the caller\'s own. Facts: asset(P) for the packages under paths (what is reported; references from all of /Game count), exists(P) for every package the facts name that the registry knows, script(P) for native ones, dep(A,B) and soft(A,B) for hard and soft package references, cls(P,C) its short class name, map(P), config(P) when a project config file names it, redirector(P), parent(P,C) a Blueprint\'s parent class path, changed(P); with level, actor(L,C), tag(L,T) and uses(L,P), the Blueprint, meshes and materials an actor uses. A caller whose token is held to path prefixes gets facts of the packages inside them and the engine\'s own only: no asset, exists, dep, soft, config, cls, parent or uses fact names a package outside them, an actor\'s class from one is given as the nearest class above it inside them or the engine\'s, references from outside them do not count (its own asset that only content outside them uses reads as unused), facts.hardReferences and softReferences count only references to packages inside them, and nothing it is told (facts, counts, findings, sinceLastCall) changes when content outside them is made, changed or deleted. Audits: broken (hard and soft references to packages that do not exist), cycles (packages that reach themselves by hard references, grouped), unused (what no map, config-named package or, with level, open level actor reaches through hard or soft references; a primary asset the asset manager cooks, or one code loads by path, is not seen), blast (the packages that refer to changed ones, transitively, and the level actors that use any of them), chunks (packages whose hard references reach, transitively, a package shipping in none of their chunks and not in base chunk 0, as the asset manager assigns chunks from Primary Asset Labels and its rules: cross_chunk(A,B), and chunk_needs(X,Y) the chunks that leaves dependent; with the chunks audit the facts add chunk(P,C)). Default audits: broken, cycles, unused, and blast when changed is given. Every audit\'s predicates are visible to rules (unused(A), used(A), blast(X,A)); rules may not use #include or #script. Read-only; refused with ASSET_REGISTRY_SCANNING while the registry is still loading. By default the audits run on an incremental Datalog engine that keeps the facts and findings between calls: only the packages the asset registry reported added, removed, renamed, updated or saved since the last call are read again, and Delete and Rederive updates the findings from the facts that came and went, so a call after a small change costs what the change reaches; sinceLastCall says which findings came and went. Rules it cannot read (choice, constraints, aggregates, comparisons) run on clingo instead, grounded in full, so a rule joining large relations can take long whatever budgetMs.',
    schema({
      paths: arr('Content paths whose packages are audited (default ["/Game"]), such as /Game/Props or a plugin\'s /PluginName.'),
      audits: arr('Built-in audits to run: broken, cycles, unused, blast, chunks (default broken, cycles, unused, and blast when changed is given); [] runs only rules.'),
      changed: arr('Packages (or object paths) a change touches, for the blast audit: changed(P) facts.'),
      level: bool('Also write the open level\'s actors as facts: actor(Label,Class), tag(Label,Tag), uses(Label,Package). Default false.'),
      rules: str('The caller\'s own rules over the facts, in clingo syntax, with #show for what to report, such as orphan_texture(A) :- unused(A), cls(A,"Texture2D"). #show orphan_texture/1. At most 65536 characters; #include and #script are refused.'),
      maxFindings: num('Most rows kept in each finding list (1 to 2000, default 100); each list\'s full count is beside it.'),
      budgetMs: num('Milliseconds for the search after grounding (200 to 60000, default 10000).'),
      incremental: bool('Use the incremental engine (default true); false solves everything again with clingo.'),
      rebuild: bool('Take every fact again and derive from scratch on the incremental engine (default false).'),
    }, []),
    schema({
      success: bool('Operation succeeded.'),
      outcome: str('ok, or unsatisfiable when a constraint in rules fails over these facts (nothing is reported then).'),
      findings: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'broken ({asset, missing, soft}), cycles (each a list of packages), unused (packages), blast ({changed, assets, actors}, each with its count), crossChunk ({asset, needs}), chunkNeeds ({chunk, needsChunk}), custom (every other shown atom: atom, name, args), each list with its full count as <list>Count.' },
      facts: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'What the facts held: assets (in scope), hardReferences, softReferences, maps, configNamed, actors (for a caller held to path prefixes, only those inside them).' },
      warnings: arr('The solver\'s warnings on rules, such as an atom no rule defines.'),
      exportMs: num('Milliseconds writing the facts.'),
      solveMs: num('Milliseconds grounding and solving.'),
      engine: str('incremental or clingo.'),
      incremental: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'What the incremental engine did: mode (full or incremental), packagesRetaken, factsCame, factsWent, derivedChanged, overdeleted, rederived, factsHeld, strata, takeMs, evaluateMs.' },
      sinceLastCall: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'came and went: the findings that appeared and disappeared since the previous call, laid out as findings is.' },
      incrementalSkipped: str('Why the incremental engine could not read the rules, or stopped past its work budget, when clingo ran instead.'),
    }, ['success']),
    READ, READ_POLICY, MEDIUM,
    { topics: ['chunk dependencies', 'cross chunk references', 'pak chunk', 'broken references', 'missing references', 'dependency cycles', 'circular dependencies', 'unused assets', 'blast radius', 'what breaks if I change', 'datalog', 'project audit', 'custom asset query'],
      whenToUse: ['A project-wide check of references: broken ones, cycles, unused content, or everything a change to some assets reaches, actors in the level included.', 'A question about the project the other actions do not answer, written as a rule over the registry\'s facts.'],
      whenNotToUse: ['One asset\'s direct references or referrers (lookup dependencies).', 'A JSON listing of the assets under a folder (generate_report).'],
      examples: [ex('Find broken references, cycles and unused assets under /Game', {}, { success: true }),
        ex('What depends on a material, actors included', { changed: ['/Game/Materials/M_Base'], level: true }, { success: true }),
        ex('Unused textures, by a rule of my own', { audits: ['unused'], rules: 'orphan_texture(A) :- unused(A), cls(A,"Texture2D"). #show orphan_texture/1.' }, { success: true })] }
  ),
];
