/**
 * Tag and search records: add_tag, remove_tag, find_by_tag/find_actors_by_tag,
 * find_by_name/find_actors_by_name, find_by_class/find_actors_by_class,
 * find_by_mesh and find_by_material (the actors that use an asset).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { ACTOR, P } from './properties.js';

const FAMILY_TAGS = 'tags';
const FAMILY_FIND = 'find';

// Every find lists the first limit matches; a cut list says how many matched in all.
const FIND_CUT = {
  totalCount: { type: 'number', description: 'Present only when limit cut the list: how many actors matched in all.' },
  truncated: { type: 'boolean', description: 'True when limit cut the list short; totalCount says how many matched.' },
};
// find_by_tag's and find_by_class's answer, which inspect's finds (the same handlers) declare too.
export const FIND_OUTPUT = { actors: P.actors, count: P.count, ...FIND_CUT };
export const FIND_CLASS_EXAMPLE = {
  success: true, message: 'Found 1 actors', count: 1,
  actors: [{ label: 'Light1', name: 'PointLight_1', path: '/Game/Maps/L.L:PersistentLevel.PointLight_1', class: '/Script/Engine.PointLight', location: { x: 0, y: 0, z: 200 } }],
};
// With no match, labels equal to the query once case, separators and leading zeros are ignored.
const FIND_BY_NAME_OUTPUT = {
  ...FIND_OUTPUT,
  similar: { type: 'array', items: { type: 'string' }, description: 'Only when nothing matched: up to 10 labels, those nearest the query first, case, separators, prefixes such as BP_ and leading zeros ignored ("Bug1" finds Bug_01 and Bug_10).' },
};

// The actors that use a mesh or a material: the usual identity fields plus the components that matched, and a cap on
// the list (a foliage level can hold thousands of actors that draw one rock).
const FIND_BY_ASSET_OUTPUT = {
  actors: {
    type: 'array',
    items: {
      type: 'object',
      properties: {
        label: { type: 'string', description: 'Actor label.' },
        name: { type: 'string', description: 'Actor name.' },
        path: { type: 'string', description: 'Actor path.' },
        class: { type: 'string', description: 'Actor class.' },
        location: P.actors.items.properties.location,
        components: {
          type: 'array',
          items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
          description: 'The actor\'s components that matched, each {name, class}; a mesh find adds instances (how many instances an instanced or foliage component holds), a material find adds slots (the indexes of the material slots using it).',
        },
      },
      additionalProperties: true,
      'x-unreal-reflection-boundary': true,
    },
    description: 'Matched actors, each with the components that matched.',
  },
  count: P.count,
  ...FIND_CUT,
  worldSearched: { type: 'string', description: 'The world searched: the Play-In-Editor world while a session runs, else the editor world.' },
};
export const FIND_LIMIT = { type: 'number', minimum: 1, maximum: 1000, description: 'Most actors to return (1-1000, default 200); a longer match list is cut and reports truncated and totalCount.' };

// find_by_class's inputs, which inspect.find_by_class (the same handler) declares too.
export const FIND_BY_CLASS_INPUTS = { className: P.className, class: { type: 'string', description: 'Unreal class name or path (alias of className).' }, classPath: { type: 'string', description: 'Unreal class path (e.g. /Script/Engine.PointLight or /Game/Enemies/BP_Enemy) of the actors to find (alias of className).' }, limit: FIND_LIMIT };

// add_tag's reply, which inspect.add_tag (the same handler) answers with too.
export const TAG_OUT = {
  actorName: { type: 'string', description: 'One actor: the actor tagged.' },
  tag: { type: 'string', description: 'The tag added.' },
  wasPresent: { type: 'boolean', description: 'One actor: whether it already had the tag; it is kept once.' },
  taggedCount: { type: 'number', description: 'actorNames: how many actors were tagged.' },
  affectedActors: { type: 'array', items: { type: 'string' }, description: 'actorNames: the actors tagged.' },
  missing: { type: 'array', items: { type: 'string' }, description: 'actorNames: the names that matched no actor.' },
};

export const SEARCH_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    ...ACTOR,
    action: 'add_tag',
    family: FAMILY_TAGS,
    // No 'label actor': an actor's label is its name in the Outliner, which rename sets.
    topics: ['tag actor', 'actor tag'],
    summary: 'Add a tag to an actor, or with actorNames to many actors in one call and one undo step; their level is left unsaved. A tag already there is kept once (wasPresent). actorNames that match nothing come back in missing, and ACTOR_NOT_FOUND answers when none matched. Tags drive find_by_tag, delete_by_tag and the Actor Has Tag node; mcp.placement.ok makes the placement checks skip the actor.',
    whenToUse: [
      'An actor must be tagged for later lookup or grouping.',
      'Many deliberate compositions must be marked mcp.placement.ok for audit_placement in one call.',
    ],
    whenNotToUse: ['The tag should come off; use remove_tag.'],
    inputProps: {
      actorName: P.actorName,
      actorNames: { type: 'array', items: { type: 'string' }, description: 'Several actors to tag in one call and one undo step, in place of actorName; names not found are listed back under missing, and the actors tagged under affectedActors (which the receipt lists as changes, with an actor handle each).' },
      tag: P.tag,
    },
    required: ['tag'],
    requiredOneOf: ['actorName', 'actorNames'],
    outputProps: TAG_OUT,
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'add_tag', actorName: 'Cube1', tag: 'Pickup' },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'remove_tag',
    family: FAMILY_TAGS,
    // Search folds "remove" to "delete", so without these "remove tag from
    // actor" out-scored this on control_actor.delete's summary words.
    topics: ['remove tag from actor', 'untag actor', 'delete tag'],
    summary: 'Remove a gameplay tag from an actor.',
    whenToUse: ['A tag must be removed from an actor.'],
    whenNotToUse: ['The tag is not present (no-op).'],
    inputProps: {
      actorName: P.actorName,
      actorNames: { type: 'array', items: { type: 'string' }, description: 'Several actors to take the tag off in one call and one undo step, in place of actorName; names not found are listed back under missing, and the actors that had it under affectedActors.' },
      tag: P.tag,
    },
    required: ['tag'],
    requiredOneOf: ['actorName', 'actorNames'],
    outputProps: {
      actorName: TAG_OUT.actorName,
      tag: { type: 'string', description: 'The tag removed.' },
      wasPresent: { type: 'boolean', description: 'One actor: whether it had the tag.' },
      untaggedCount: { type: 'number', description: 'actorNames: how many actors lost the tag; one that did not have it is not counted.' },
      affectedActors: { type: 'array', items: { type: 'string' }, description: 'actorNames: the actors that lost the tag.' },
      missing: TAG_OUT.missing,
    },
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'remove_tag', actorName: 'Cube1', tag: 'Pickup' },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'set_folder',
    family: FAMILY_TAGS,
    // Only a spawn could file an actor, so a level built call by call stayed one flat outliner list.
    topics: ['move actor to folder', 'outliner folder', 'organize actors', 'organise outliner', 'put actors in a folder', 'group actors in outliner', 'actor folder'],
    summary: 'Move placed actors into an outliner folder path such as Level/Signs (made when missing), or back to the root with folder "": one actor by actorName, or many with actorNames, as one undo step. Names that match no actor are listed under missing while the rest move; none matching is ACTOR_NOT_FOUND.',
    whenToUse: ['Actors already in the level must be filed under an outliner folder; a spawn takes folder only when it places the actor.'],
    whenNotToUse: ['Actors must be grouped for lookup or deletion (use add_tag; delete_by_tag removes them).'],
    inputProps: {
      actorName: P.actorName,
      actorNames: { type: 'array', items: { type: 'string' }, description: 'Several actors to move in one call and one undo step, in place of actorName; names not found are listed back under missing, and the actors moved under affectedActors.' },
      folder: { type: 'string', description: 'Outliner folder path (Level/Signs), made when missing; "" or "None" moves the actors to the root.' },
    },
    required: ['folder'],
    requiredOneOf: ['actorName', 'actorNames'],
    outputProps: {
      folder: { type: 'string', description: 'The folder the actors are in now ("" for the root).' },
      movedCount: { type: 'number', description: 'How many actors were moved.' },
      affectedActors: { type: 'array', items: { type: 'string' }, description: 'The actors moved; the receipt lists them as changes, with an actor handle each.' },
      missing: { type: 'array', items: { type: 'string' }, description: 'Names that matched no actor.' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Whether editor undo takes the move back: {undoable, transactionScope}.' },
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_folder', actorNames: ['Sign_1', 'Sign_2'], folder: 'Level/Signs' },
    exampleOutput: { success: true, message: '2 actor(s) moved to Level/Signs; 0 not found', folder: 'Level/Signs', movedCount: 2, affectedActors: ['Sign_1', 'Sign_2'], missing: [] },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'find_by_tag',
    family: FAMILY_TAGS,
    summary: 'Find the actors in the level whose Tags list holds a tag (the whole tag, case-insensitive), each with name, path and class: the first limit of them (default 200), with truncated and totalCount when more match. The Play-In-Editor world is searched while a session runs.',
    whenToUse: ['Actors sharing a tag must be located.'],
    whenNotToUse: ['A specific actor name is known (use find_by_name).'],
    inputProps: { tag: P.tag, limit: FIND_LIMIT },
    outputProps: FIND_OUTPUT,
    effect: 'read',
    exampleInput: { action: 'find_by_tag', tag: 'Pickup' },
    exampleOutput: { success: true, message: 'Found 1 actors by tag', actors: [{ label: 'Cube1', name: 'Cube1' }], count: 1 },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'find_actors_by_tag',
    family: FAMILY_TAGS,
    summary: 'Alias of find_by_tag. The bridge dispatches both names to the same handler.',
    whenToUse: ['Preferred when callers use the explicit find_actors_by_tag verb.'],
    whenNotToUse: ['Use find_by_tag to avoid alias normalization.'],
    inputProps: { tag: P.tag, limit: FIND_LIMIT },
    outputProps: FIND_OUTPUT,
    effect: 'read',
    exampleInput: { action: 'find_actors_by_tag', tag: 'Pickup' },
    exampleOutput: { success: true, message: 'Found 1 actors by tag', actors: [{ label: 'Cube1', name: 'Cube1' }], count: 1 },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'find_by_name',
    family: FAMILY_FIND,
    topics: ['find actor', 'lookup actor by name', 'search actor', 'get actor by name', 'find all the lights or cameras in the level'],
    summary: 'Find the actors in the level whose label, object name or path contains a query (case-insensitive; a full object path is cut to its actor name), each with label, name, path and class: the first limit (default 200), with truncated and totalCount when more match. With no match, similar offers labels that match once case, separators and leading zeros are ignored.',
    whenToUse: ['One or more actors must be located by name or substring.'],
    whenNotToUse: ['Actors should be located by tag (use find_by_tag).'],
    inputProps: { name: P.name, limit: FIND_LIMIT },
    required: ['name'],
    outputProps: FIND_BY_NAME_OUTPUT,
    effect: 'read',
    exampleInput: { action: 'find_by_name', name: 'Cube' },
    exampleOutput: { success: true, message: 'Found 1 actors: Cube1', actors: [{ label: 'Cube1', name: 'Cube1' }], count: 1 },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'find_actors_by_name',
    family: FAMILY_FIND,
    summary: 'Alias of find_by_name. The bridge dispatches both names to the same handler.',
    whenToUse: ['Preferred when callers use the explicit find_actors_by_name verb.'],
    whenNotToUse: ['Use find_by_name to avoid alias normalization.'],
    inputProps: { name: P.name, limit: FIND_LIMIT },
    required: ['name'],
    outputProps: FIND_BY_NAME_OUTPUT,
    effect: 'read',
    exampleInput: { action: 'find_actors_by_name', name: 'Cube' },
    exampleOutput: { success: true, message: 'Found 1 actors: Cube1', actors: [{ label: 'Cube1', name: 'Cube1' }], count: 1 },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'find_by_class',
    family: FAMILY_FIND,
    topics: ['actors of class', 'find actors by type', 'all actors of type'],
    summary: 'Find the actors in the level of a class or any subclass of it (a short native name such as PointLight, /Script/Engine.PointLight, or a Blueprint asset path), each with name, path and class: the first limit (default 200), with truncated and totalCount when more match. A class that resolves to nothing is refused with CLASS_NOT_FOUND, naming assets of that name.',
    whenToUse: ['All instances of a class must be located.'],
    whenNotToUse: ['A tag-based lookup is more appropriate (use find_by_tag).'],
    inputProps: FIND_BY_CLASS_INPUTS,
    requiredOneOf: ['className', 'class', 'classPath'],
    outputProps: FIND_OUTPUT,
    effect: 'read',
    exampleInput: { action: 'find_by_class', className: 'PointLight' },
    exampleOutput: FIND_CLASS_EXAMPLE,
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'find_actors_by_class',
    family: FAMILY_FIND,
    summary: 'Alias of find_by_class. The bridge dispatches both names to the same handler.',
    whenToUse: ['Preferred when callers use the explicit find_actors_by_class verb.'],
    whenNotToUse: ['Use find_by_class to avoid alias normalization.'],
    inputProps: FIND_BY_CLASS_INPUTS,
    requiredOneOf: ['className', 'class', 'classPath'],
    outputProps: FIND_OUTPUT,
    effect: 'read',
    exampleInput: { action: 'find_actors_by_class', className: 'PointLight' },
    exampleOutput: FIND_CLASS_EXAMPLE,
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'find_by_mesh',
    family: FAMILY_FIND,
    // No "use" in these: a plain "which meshes use this material" is the asset lookup (referencers), and a topic naming use
    // beside mesh and material gave this record every word of it.
    topics: ['actors drawing a static mesh', 'actors with a mesh', 'instances of a mesh', 'foliage of a mesh'],
    summary: 'Find the actors in the level that draw a static mesh (instanced and foliage components included), each with the components that do.',
    whenToUse: [
      'All the actors showing one static mesh must be located, to move, swap, tag or delete them.',
      'A mesh is about to change or go away and its users must be known first.',
    ],
    whenNotToUse: [
      'Actors of one class or name are wanted (use find_by_class or find_by_name).',
      'The meshes and materials of one known actor are wanted (use get_components).',
    ],
    inputProps: {
      meshPath: { type: 'string', description: 'Static mesh asset path, with or without the object name: /Game/Meshes/SM_Rock or /Engine/BasicShapes/Cube. An actor matches when a StaticMeshComponent of it (an instanced or hierarchical one too) draws exactly this mesh.' },
      limit: FIND_LIMIT,
    },
    required: ['meshPath'],
    outputProps: FIND_BY_ASSET_OUTPUT,
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'find_by_mesh', meshPath: '/Game/Meshes/SM_Rock' },
    exampleOutput: { success: true, message: 'Found 1 actors using the mesh', actors: [{ label: 'Rock1', name: 'Rock1', path: '/Game/Maps/L.L:PersistentLevel.Rock1', class: '/Script/Engine.StaticMeshActor', components: [{ name: 'StaticMeshComponent0', class: 'StaticMeshComponent' }] }], count: 1 },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'find_by_material',
    family: FAMILY_FIND,
    topics: ['actors showing a material', 'actors with a material in a slot'],
    summary: 'Find the actors in the level with a component that uses a material in any slot, as an override or as its mesh\'s default, each with the components and slots that do.',
    whenToUse: [
      'Every actor that shows one material must be located, to restyle, retarget or audit them.',
      'A material is about to change or go away and its users must be known first.',
    ],
    whenNotToUse: [
      'The materials of one known actor are wanted (use get_components).',
      'The assets that reference a material are wanted, not the actors placed in the level (use asset.inspect_asset with lookup=dependencies and referencers=true).',
    ],
    inputProps: {
      materialPath: { type: 'string', description: 'Material or material instance asset path, with or without the object name: /Game/Materials/M_Rock. A component matches when a slot of it, an override or the mesh\'s own default, is exactly this asset or a dynamic instance made from it. Instances of a material are not followed: ask for each instance by its own path.' },
      limit: FIND_LIMIT,
    },
    required: ['materialPath'],
    outputProps: FIND_BY_ASSET_OUTPUT,
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'find_by_material', materialPath: '/Game/Materials/M_Rock' },
    exampleOutput: { success: true, message: 'Found 1 actors using the material', actors: [{ label: 'Rock1', name: 'Rock1', path: '/Game/Maps/L.L:PersistentLevel.Rock1', class: '/Script/Engine.StaticMeshActor', components: [{ name: 'StaticMeshComponent0', class: 'StaticMeshComponent', slots: [0] }] }], count: 1 },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'audit_placement',
    family: FAMILY_FIND,
    topics: ['placement problems', 'overlapping actors', 'find which actors overlap each other', 'sunk actors', 'floating actors', 'tilted actors', 'upside down actors', 'level audit', 'intersecting geometry', 'z-fighting', 'flickering surfaces', 'coplanar faces', 'texture flicker', 'check for floating actors', 'actors that overlap', 'sunk parts', 'parts buried in each other', 'legs inside the body', 'feet below the capsule', 'driver clipping through seat', 'blueprint part overlap', 'find slop in the level', 'unfinished content', 'default grid material', 'placeholder text', 'two copies in the same place', 'find actors stacked on top of each other', 'find actors sunk below the floor'],
    summary: 'Sweep every actor in the level and report the ones that interpenetrate another actor, sit sunk below the surface under them, float above it, lean off vertical, or have a face in the same plane as another surface (z-fighting flicker), and the unfinished content they show (a slot on the engine\'s default grid material, a text still reading "Text", a copy pasted onto the original) and the content that plays broken (a skeletal mesh nothing animates, a mesh with inverted UVs, a simulating body with no collision, nothing under it, or starting inside geometry); or, with blueprintPath, the mesh parts of one actor Blueprint that are buried in each other or sunk below its capsule (a part the Blueprint hides when it is built, such as a rider its construction script shows only while riding, is not judged: warnings names it). What an actor stands on can be part of a room built as one mesh, walls and all; one resting on a mesh with no collision reads floating, and the warning names that mesh. A sweep after the first re-checks only what a change can have touched: each actor\'s result is kept while no actor whose old or new bounds meet its own bounds or the column under it has moved, redrawn or been edited, and an edited asset, an undo or a level change checks everything again (incremental says which; full: true forces it).',
    whenToUse: [
      'A level was assembled programmatically and needs checking before anyone looks at it.',
      'Actors appear to clip through each other, stand in the ground, or lie on their side.',
      'A placement pass should be verified without flying the viewport around to eyeball it.',
      'Judging what was already in the level, or what an import, a merge or a script outside the MCP left: a call\'s own warnings cover only the actors that call changed.',
      'A level must be checked for slop before anyone plays it: default_material, placeholder_text and duplicate name what was left unfinished, and t_pose, uv_inversion and the physics_ kinds what plays broken.',
      'Surfaces flicker, or another material shows through in ragged patches (z-fighting): the coplanar face pairs responsible are listed under coplanarFaces, with the direction to push each one; control_actor fix_coplanar fixes them all in one call.',
      'A character, vehicle or prop is assembled from mesh components in a Blueprint (a driver in a seat, legs on a body): blueprintPath checks every part against every other on their real triangles and against the capsule bottom, so a leg sunk into the seat or a foot through the floor is named with its depth.',
    ],
    whenNotToUse: [
      'Checking only what one call just did: every call that spawns, moves, duplicates or re-meshes actors already runs these checks on the actors it changed (spawn and set_transform answer placementWarning; every other call lists what it finds in its reply\'s warnings).',
      'A finding is a deliberate composition (a keep bedding its towers into its platform, an island meant to hang in the air, a signpost leaning by design): tag that actor mcp.placement.ok with control_actor.add_tag and it drops out of the sweep entirely -- as tilt subject, and as both subject and target for overlap -- rather than being re-reported every time. Coplanar faces are still reported for tagged actors, because they flicker whatever the intent.',
    ],
    inputProps: {
      nameFilter: { type: 'string', description: 'Only examine actors whose label or object name contains this text (an actor that shares its label with another is reported by object name, e.g. StaticMeshActor_75). Omit to sweep the whole level.' },
      limit: { type: 'number', description: 'Maximum problem entries to return (1-200, default 25). Entries come worst-first, so a small limit still shows the placements that matter; flagged is always the true total.' },
      minSeverity: { type: 'number', description: 'Drop findings whose severity (worst penetration, ground error, tilt displacement, or the side of the largest z-fighting patch, in world units) is below this. Use it to skip cosmetic grazes on a large level.' },
      kinds: { type: 'array', items: { type: 'string', enum: ['sunk', 'floating', 'overlapping', 'unsupported', 'tilted', 'coplanar', 'default_material', 'placeholder_text', 'duplicate', 't_pose', 'uv_inversion', 'physics_no_collision', 'physics_falls_forever', 'physics_start_penetration'] }, description: 'Report only these problem kinds, e.g. ["coplanar"] to list z-fighting alone in a platformer full of platforms that float on purpose. default_material: a visible mesh slot or a landscape that draws the engine\'s default grid, each with its cause: no_material, grid_material (one made from the grid), wrong_domain (a user interface, post process or light function material, which a mesh cannot draw), compile_failed (its shaders failed to compile), usage_missing or usage_unsaved (a usage flag its mesh needs, such as instanced, spline, skeletal or Nanite, is not on disk, so play and a cooked game draw the grid). placeholder_text: a text render still reading the engine default "Text" (give it its label, or an empty text when a script writes it in play). duplicate: an actor that is a copy of another in the same place with the same meshes, drawn twice. An actor whose worst problem is another kind still counts for these, as for coplanar, when its contentIssues hold them. An actor whose worst problem is another kind still counts for coplanar when it has coplanarFaces. An actor whose bounds touch or overlap another actor\'s vertical face (a window band on a hall, an awning on a facade) is mounted, never floating or unsupported. Two faces pointing down with something solid right below them (pieces lying on a floor) are not reported as coplanar: no camera sees them. Omit for every kind. t_pose: a skeletal mesh with nothing to animate it (no Anim Blueprint class, no animation to play, no leader pose, no physics), so it stands in its bind pose in play. uv_inversion: a static mesh whose triangles (over 1% of its first LOD) turn their UVs against the binormal sign their vertices store, so its normal map lights them inside out. physics_no_collision: a part that simulates physics with no physics collision (it falls through the world); physics_falls_forever: nothing under it for 1 km; physics_start_penetration: it starts more than 1 cm inside blocking geometry, so the solver throws it out at play start.' },
      maxTilt: { type: 'number', description: 'Degrees off vertical an actor may lean before it is reported as tilted (1-90, default 30). Lean is the angle between the up vector of the actor and world up, so yaw never counts and a fully inverted actor reads 180. Raise it for a level whose props are deliberately strewn about; lower it to catch subtler leans.' },
      full: { type: 'boolean', description: 'Check every actor again instead of reusing the results nothing has changed under since the last sweep (default false). The findings are the same either way; this only costs time.' },
      blueprintPath: { type: 'string', description: 'Audit the mesh parts of this actor Blueprint instead of the level: a preview instance (the level is untouched) has every visible static mesh part measured against every other and against its ground (a Character\'s capsule bottom). problems[] then lists componentName, kind (buried: inside otherComponent; sunk: below the ground), depth and severity in cm, insideShare and the issue; minSeverity is the tolerance (default 0.5 cm), and kinds, nameFilter and maxTilt are refused (INVALID_ARGUMENT). A part tagged mcp.placement.ok in its ComponentTags is a deliberate embed (an eyeball in its socket) and is left out; mcp.placement.ok:<component> accepts the embed in that one part only and keeps every other check. Blueprint component edits report the same for the parts they touch, as partWarnings.' },
    },
    outputProps: {
      examined: { type: 'number', description: 'Actors inspected (mesh parts, with blueprintPath).' },
      flagged: { type: 'number', description: 'Actors with a placement problem (part findings, with blueprintPath), before the limit.' },
      acceptedByTag: { type: 'number', description: 'Actors of those inspected that carry the tag mcp.placement.ok: where they stand was not judged, only what they draw and their faces in one plane with another (not with blueprintPath).' },
      returned: { type: 'number', description: 'Entries included in problems[].' },
      byKind: {
        type: 'object',
        description: 'Count of flagged actors per problem kind: sunk, floating, overlapping, unsupported, tilted, coplanar, default_material, placeholder_text, duplicate, t_pose, uv_inversion, physics_no_collision, physics_falls_forever, physics_start_penetration.',
        additionalProperties: true,
        'x-unreal-reflection-boundary': true,
      },
      problems: {
        type: 'array',
        description: 'Findings worst-first: actorName, kind, severity in world units, the issue in words, suggestedZ when a resting height can be computed, overlappingActors when it intersects others (up to 8, each with actorName, actorClass and penetrationDepth, and insideShare when only the render geometry shows it buried), and coplanarFaces when faces z-fight: one entry per pair with direction (the axis both faces point along, e.g. -Y, or the normal for a slanted face), component, otherActor, otherComponent, instance and otherInstance (for one instance of an instanced mesh), gap, overlapArea (the square units both faces draw) and overlapU x overlapV (the patch\'s size). Faces are the flat regions of what each mesh draws (a ramp\'s slope, the floor inside a room shell, each instance of an instanced mesh, a spline mesh bent along its spline), compared on their triangles. Fix a pair by moving the face about 2 units along direction (this piece shows) or against it (the other shows, right for a piece sunk into it, such as a ramp in the floor), by moving or scaling the actor. contentIssues lists the unfinished content it shows: kind (default_material, placeholder_text, duplicate), cause (default_material), component and the issue; their severity is the size in cm of what shows them.',
        items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
        'x-unreal-reflection-boundary': true,
      },
      truncationNote: { type: 'string', description: 'Present when the limit cut the list short; says how to reach the rest.' },
      incremental: {
        type: 'object', additionalProperties: false, description: 'What this sweep reused (not with blueprintPath).',
        properties: {
          mode: { type: 'string', enum: ['full', 'incremental'], description: 'full when every actor was checked again.' },
          reused: { type: 'number', description: 'Actors whose results were kept from the last sweep.' },
          recomputed: { type: 'number', description: 'Actors checked in this sweep.' },
          changed: { type: 'number', description: 'Actors added, removed, moved, redrawn or edited since the last sweep (not for a caller held to paths, whose every sweep is full).' },
          reason: { type: 'string', description: 'Why the sweep was full: the first in this level, full requested, an asset edited, undo or redo, a level added or removed, a caller held to paths.' },
        },
      },
      coplanarNote: { type: 'string', description: 'Present when part of the level was not checked for coplanar faces: instanced meshes of more than 16384 instances (foliage, scatter), or the search ended after 20 s.' },
      blueprintPath: { type: 'string', description: 'With blueprintPath: the Blueprint whose parts were measured.' },
      groundZ: { type: 'number', description: 'With blueprintPath: the ground the parts were measured against (the capsule bottom of the preview instance); absent when the root is not a capsule.' },
    },
    effect: 'read',
    costLatency: 'interactive',
    costResources: 'medium',
    exampleInput: { action: 'audit_placement', nameFilter: 'HubNPC_' },
    exampleOutput: { success: true, message: 'Examined 12 actors, 3 with placement problems', examined: 12, flagged: 3, returned: 3, byKind: {}, problems: [] },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'fix_coplanar',
    family: FAMILY_FIND,
    topics: ['fix z-fighting', 'fix flickering', 'coplanar faces', 'texture flicker', 'overlapping faces'],
    summary: 'Fix z-fighting in one call: every actor with a face in the same plane as another surface moves a unit, so one surface is clearly in front. A piece lying wholly inside the other face (a door on a wall) comes forward; one only partly inside (a ramp sunk into the floor) goes back so the other shows. Every move is checked against the moves before it: one that would leave the moved piece in the plane of another face it touches (a wall nudged off one corner into the next) is not made, and the other way, the other piece, then twice the distance are tried instead. Two parts of one Blueprint actor are parted in the Blueprint itself, so every placed copy is fixed at once. A pair still left is named under skipped with why.',
    whenToUse: [
      'audit_placement reported coplanar faces, or surfaces flicker between two materials.',
      'A level was built from boxes placed flush against each other and should be cleaned up before anyone looks at it.',
    ],
    whenNotToUse: [
      'Only some actors may move: limit the call with nameFilter. A tag of mcp.placement.ok does not exempt an actor, because no two faces flicker on purpose.',
    ],
    inputProps: {
      nameFilter: { type: 'string', description: 'Only fix pairs where the label or object name of either actor contains this text. Omit for the whole level.' },
      distance: { type: 'number', description: 'How far each face moves, in world units (0.1-20, default 1): far enough for the depth buffer, too little to see.' },
      dryRun: { type: 'boolean', description: 'List the moves without making them (default false).' },
    },
    outputProps: {
      pairsFound: { type: 'number', description: 'Coplanar face pairs found before fixing.' },
      actorsMoved: { type: 'number', description: 'Actors moved (0 under dryRun).' },
      remainingPairs: { type: 'number', description: 'Coplanar pairs left in one plane, each named under skipped. Under dryRun, those the plan would leave.' },
      passes: { type: 'number', description: 'Passes made: one pass plans every pair, so a second normally finds nothing; the fix repeats for what a plan cannot see, such as a placed copy of a Blueprint that keeps a part where it was (at most four passes; one under dryRun).' },
      dryRun: { type: 'boolean', description: 'Whether nothing was changed.' },
      moved: { type: 'array', description: 'One entry per actor, or per instance of an instanced mesh (then with component and instance; the instance moves alone): actorName, offset {x, y, z} it moved by, and pairs, each face with the other actor and how it moved.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, 'x-unreal-reflection-boundary': true },
      blueprintsFixed: { type: 'array', items: { type: 'string' }, description: 'Pairs inside one Blueprint actor, fixed in the Blueprint: which part moved off which, and where it now sits in every placed copy (the Blueprint is compiled and saved).' },
      skipped: { type: 'array', items: { type: 'string' }, description: 'Every pair left in one plane, each with why and what to do instead: no move of either piece parts it without putting one in the plane of another face it touches, neither part can move in its Blueprint (its root, a part added at runtime), or a placed copy keeps a location of its own. Under dryRun, the pairs the plan could not part.' },
    },
    effect: 'write',
    costLatency: 'interactive',
    costResources: 'medium',
    exampleInput: { action: 'fix_coplanar', dryRun: true },
    exampleOutput: { success: true, message: 'Would move 3 actors and 1 Blueprint parts in 1 passes for 4 coplanar pairs; 0 pairs would remain', pairsFound: 4, actorsMoved: 0, remainingPairs: 0, dryRun: true, moved: [], blueprintsFixed: [], skipped: [] },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'fix_placement',
    family: FAMILY_FIND,
    topics: ['fix sunk actors', 'fix floating actors', 'fix overlapping actors', 'push intersecting actors apart', 'snap actors to the floor', 'floating above the floor or ground', 'snap an actor down to the surface below it', 'put the actor on the floor'],
    summary: 'Fix what audit_placement reports, judged by its own rules: a sunk actor moves up and a floating one down onto the surface under it (not one resting on a mesh with no collision: dropped there it would sink into that mesh, so it is listed under skipped), and intersecting actors are pushed apart the shortest way out of each other, measured on their collision (the smaller moves further; landscapes, floors something stands on, locked and attached actors never move: a slab holding nothing, such as a board left in the air, is moved like any actor). kinds names which of sunk, floating and overlapping to fix, since each can be deliberate. Every move is one undo step; a run checks what it moved again, up to three rounds, and dryRun lists the moves without making them.',
    whenToUse: [
      'audit_placement, or the warnings of a spawn or a move, reported actors sunk into the floor, floating above it or intersecting each other.',
      'A layout built by spawning at guessed heights must be settled onto its floor and pulled out of itself in one call.',
    ],
    whenNotToUse: [
      'Faces that flicker (z-fighting): use fix_coplanar.',
      'An overlap or a height that is deliberate (a rock bedded in terrain, a floating platform, a kitbashed cliff): leave its kind out of kinds, limit the call with actorNames or nameFilter, or tag the actor mcp.placement.ok (control_actor.add_tag) so neither the audit nor this call judges it.',
    ],
    inputProps: {
      kinds: { type: 'array', minItems: 1, items: { type: 'string', enum: ['sunk', 'floating', 'overlapping'] }, description: 'What to fix, as audit_placement names it: sunk (moved up by its depth, onto the surface under it), floating (moved down by its clearance onto that surface; mounted actors, held from the side, are never floating), overlapping (pushed out of the actors it intersects). Required: every kind can be deliberate.' },
      actorNames: { type: 'array', items: { type: 'string' }, description: 'Only these actors may move, by the names audit_placement reports. Names not found come back under missing; what they intersect stays put and they are pushed off it. A landscape, a floor something stands on, a locked or an attached actor among them is listed under skipped with the reason.' },
      nameFilter: { type: 'string', description: 'Only actors whose label or object name contains this text may move. Omit it, with no actorNames, to fix every actor in the level.' },
      dryRun: { type: 'boolean', description: 'List the first round of moves without making them (default false).' },
    },
    required: ['kinds'],
    outputProps: {
      examined: { type: 'number', description: 'Actors that may move and were checked.' },
      flagged: { type: 'number', description: 'Of those, how many showed a kind asked for.' },
      actorsMoved: { type: 'number', description: 'Actors moved (0 under dryRun).' },
      rounds: { type: 'number', description: 'Rounds made: a move can land an actor in another, so what moved is checked again (at most three; one under dryRun).' },
      remaining: { type: 'number', description: 'Actors still showing a kind asked for afterwards: flagged ones it could not move, and moved ones a move left wrong (their rows carry remainingWarning). Under dryRun, every flagged one.' },
      dryRun: { type: 'boolean', description: 'Whether nothing was changed.' },
      moved: { type: 'array', description: 'One row per actor moved (or that would move): actorName, offset {x, y, z} in total, fixed (the kinds it was moved for) and remainingWarning, the audit\'s words for what is still wrong with it.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, 'x-unreal-reflection-boundary': true },
      skipped: { type: 'array', description: 'Actors left alone, each {actorName, reason}: one that never moves, a pair whose collision cannot be measured (instanced, skeletal or landscape bodies: separate those by hand) or whose collision does not touch (only their bounding boxes overlap).', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, 'x-unreal-reflection-boundary': true },
      missing: { type: 'array', items: { type: 'string' }, description: 'actorNames that matched no actor.' },
      affectedActors: { type: 'array', items: { type: 'string' }, description: 'The actors moved (not under dryRun); the receipt lists them as changes.' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope}; every move of the call is one step. Absent under dryRun.' },
      solverLimitReached: { type: 'boolean', description: 'Present when the call stopped at its 4096 collision queries: run it again, or narrow it with nameFilter.' },
      timeLimitReached: { type: 'boolean', description: 'Present when no further round started because the call had run 15 seconds: run it again for the rest.' },
    },
    effect: 'write',
    costLatency: 'interactive',
    costResources: 'medium',
    exampleInput: { action: 'fix_placement', kinds: ['sunk', 'overlapping'], nameFilter: 'Crate', dryRun: true },
    exampleOutput: { success: true, message: 'Would move 2 actors for 2 flagged of 12 examined; see moved and skipped.', examined: 12, flagged: 2, actorsMoved: 0, rounds: 1, remaining: 2, dryRun: true, moved: [{ actorName: 'Crate_2', offset: { x: 0, y: 0, z: 40 }, fixed: ['sunk'] }], skipped: [] },
  }),
  buildCoreRecord({
    ...ACTOR,
    action: 'group_actors',
    family: FAMILY_TAGS,
    topics: ['group actors', 'ungroup actors', 'group the table and the chairs', 'make actors move together in the editor'],
    summary: 'Group actors as the editor\'s Group (Ctrl+G) does, so they select and move as one while the level is built (a locked group actor holds them, in their shared outliner folder), or with op ungroup break up the outermost groups they belong to. Each is the engine\'s own undo step. The actors must share a level (DIFFERENT_LEVELS) and the editor\'s grouping must be on (GROUPING_OFF); every name is found first, so a refusal changes nothing. Groups are an editor aid: in the game the actors are not attached.',
    whenToUse: ['A set of props (a table and its chairs) should select and move as one while the level is built.'],
    whenNotToUse: ['The actors should move together in the game too: attach them (attach).', 'They should become one reusable piece: use convert_actors_to_blueprint.'],
    inputProps: {
      actorNames: { type: 'array', minItems: 1, maxItems: 500, items: { type: 'string' }, description: 'The actors, by label or name: two or more to group (else INVALID_ARGUMENT), any member of the groups to break up (NOT_GROUPED when none is in a group).' },
      op: { type: 'string', enum: ['group', 'ungroup'], description: 'group (default) or ungroup.' },
    },
    required: ['actorNames'],
    outputProps: {
      group: { type: 'string', description: 'The group actor made, as later calls should name it.' },
      members: { type: 'array', items: { type: 'string' }, description: 'The actors grouped, in the order given.' },
      ungrouped: { type: 'number', description: 'Groups broken up (op ungroup).' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: the grouping or the ungrouping is one step.' },
    },
    effect: 'write',
    exampleInput: { action: 'group_actors', actorNames: ['Table', 'Chair_1', 'Chair_2'] },
    exampleOutput: { success: true, message: 'Grouped 3 actor(s) as GroupActor.', group: 'GroupActor', members: ['Table', 'Chair_1', 'Chair_2'] },
  }),
];
