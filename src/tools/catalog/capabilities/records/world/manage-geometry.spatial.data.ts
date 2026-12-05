/**
 * Geometry spatial-core records (4 actions): manifold checks and repair, the multi-operand boolean that writes a
 * static mesh asset, and winding-number containment queries.
 *
 * Grounded in Domains/Geometry/Spatial/ (McpGeometryManifold.cpp, McpGeometryMeshBoolean.cpp,
 * McpGeometryWinding.cpp) over the EngineWireSpatial module: booleans through Manifold, fast winding numbers
 * (Barill et al. 2018), and the tiered repair (exact, remesh, solidify).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildWorldRecord } from './builder.js';
import { P } from './properties.js';

const F = 'spatial';
const PLUGIN = ['GeometryScripting'] as const;

const MESH_PATH = { type: 'string', description: 'A static mesh asset (its LOD 0 source geometry), instead of actorName.' };
const ACTOR = { type: 'string', description: 'A placed actor: a dynamic mesh actor, or the static meshes of its static and instanced static mesh components.' };
const COLLISION = { type: 'string', enum: ['box', 'complex', 'none'], description: 'Collision for the written asset: box (default, one box the size of the bounds), complex (the render triangles), or none.' };
const WELD = { type: 'number', minimum: 0, description: 'Distance within which positions count as one vertex (default 1e-6 of the bounds diagonal). Unreal splits vertices along every UV and normal seam, so the mesh is measured welded.' };
const VEC = (d: string) => ({ type: 'object', description: d, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false });
const ROT = { type: 'object', description: 'Rotation {pitch, yaw, roll} of a meshPath operand.', properties: { pitch: { type: 'number' }, yaw: { type: 'number' }, roll: { type: 'number' } }, additionalProperties: false };

const ATTRIBUTES = {
  type: 'object', additionalProperties: false,
  properties: { uvChannels: { type: 'integer' }, vertexColors: { type: 'boolean' }, materialSlots: { type: 'integer' } },
};

const TOPOLOGY = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'Topology: vertices, triangles, edges, boundaryEdges, boundaryLoops, nonManifoldEdges, inconsistentEdges (faces facing opposite ways across an edge), degenerateTriangles (a repeated or missing corner), zeroAreaTriangles (three distinct corners on one line: still joined, so not counted against manifold), duplicateTriangles, nonManifoldVertices, components (shells), selfIntersections (when checked), closed, oriented, manifold, volume, area, genus (closed only).',
};

const CSG_OUTPUT = {
  kernel: { type: 'string', description: 'Always manifold: the boolean ran through the Manifold library.' },
  manifold: { type: 'boolean', description: 'The result is a closed oriented manifold (always true on success).' },
  volume: { type: 'number', description: 'Volume of the result in cubic units.' },
  surfaceArea: { type: 'number', description: 'Surface area of the result.' },
  genus: { type: 'integer', description: 'Genus of the result (0 for a solid with no through holes, 1 for a ring).' },
  shells: { type: 'integer', description: 'Separate closed shells in the result.' },
  materialSlots: { type: 'integer', description: 'Material slots of the result: the operands\' materials merged, one slot each.' },
  repairedOperands: { type: 'array', items: { type: 'integer' }, description: 'Operands that were not closed manifolds and were closed by the exact repair first (indices in the chain).' },
  seconds: { type: 'number', description: 'Time the boolean took.' },
};

const OPERAND = {
  type: 'object', additionalProperties: false,
  description: 'One operand: actorName (a placed mesh actor, at its own transform) or meshPath (a static mesh asset at location, rotation and scale), and op: how it combines with everything before it (union, subtract or intersect; the first operand\'s op is ignored).',
  properties: {
    actorName: ACTOR,
    meshPath: MESH_PATH,
    location: VEC('World location {x, y, z} of a meshPath operand.'),
    rotation: ROT,
    scale: VEC('Scale {x, y, z} of a meshPath operand (default 1, 1, 1; a negative scale mirrors it).'),
    op: { type: 'string', enum: ['union', 'add', 'subtract', 'difference', 'intersect', 'intersection'], description: 'union (default), subtract or intersect.' },
  },
};

export const GEOMETRY_SPATIAL_RECORDS: readonly CapabilityRecordSource[] = [
  buildWorldRecord({
    parentTool: 'manage_geometry', action: 'check_manifold', plugins: PLUGIN,
    family: F, summary: 'Measure whether a mesh (a placed actor, or a static mesh asset by meshPath) is a closed oriented manifold, the kind booleans, volume and inside tests need: holes (open edges and their loops), edges shared by three or more faces, faces flipped against their neighbours, vertices where separate fans touch, repeated and degenerate triangles, crossing triangle pairs, shells, volume, genus, whether it faces inward, and whether the Manifold library accepts it as it is. It only reads.',
    topics: ['check manifold', 'will the boolean accept this mesh', 'mesh genus', 'self intersecting mesh', 'crossing triangles', 'placed actor mesh manifold'],
    whenToUse: ['Before a boolean or a volume measure, to see whether the Manifold library will take a mesh as it is, and which defects stop it.', 'Before repair_manifold, to see what it will have to fix, including crossing triangles and a placed actor\'s mesh.'],
    whenNotToUse: ['The mesh must be fixed; use repair_manifold.', 'Only whether a mesh asset is sound or watertight is asked (holes, flipped faces, loose parts, a skeletal mesh); use inspect check_mesh, which needs no plugin.'],
    inputProps: { actorName: ACTOR, targetActor: P.targetActor, meshPath: MESH_PATH, weldTolerance: WELD, selfIntersections: { type: 'boolean', description: 'Also find crossing triangle pairs (default true; a BVH sweep, slower on very large meshes).' } },
    required: [], requiredOneOf: ['actorName', 'targetActor', 'meshPath'], effect: 'read', costLatency: 'interactive', costResources: 'low',
    outputProps: {
      mesh: { type: 'string', description: 'The actor or asset measured.' },
      manifold: { type: 'boolean', description: 'Closed, oriented, no defect, outward facing, and accepted by Manifold.' },
      manifoldAccepts: { type: 'boolean', description: 'The Manifold library accepts it as it is (coincident open edges merged).' },
      manifoldError: { type: 'string', description: 'Why Manifold refused it, when it did (NOT_MANIFOLD, NON_FINITE_VERTEX, ...).' },
      insideOut: { type: 'boolean', description: 'Closed but facing inward (negative volume).' },
      weldTolerance: { type: 'number', description: 'The weld distance used.' },
      triangles: { type: 'integer', description: 'Triangles measured.' },
      boundaryEdges: { type: 'integer', description: 'Open edges (one face).' },
      components: { type: 'integer', description: 'Shells.' },
    },
    outputRequired: ['mesh', 'manifold'],
    exampleInput: { action: 'check_manifold', meshPath: '/Game/Props/SM_Crate' },
    exampleOutput: { success: true, mesh: '/Game/Props/SM_Crate.SM_Crate', manifold: false, manifoldAccepts: false, insideOut: false, triangles: 1204, boundaryEdges: 8, components: 1 },
  }),
  buildWorldRecord({
    parentTool: 'manage_geometry', action: 'repair_manifold', plugins: PLUGIN,
    family: F, summary: 'Repair a mesh to a closed oriented manifold, per shell, cheapest first. exact: weld seams, drop degenerate and repeated triangles, split touching fans, orient faces consistently, flip an inward shell, fill holes (Liepa\'s minimum-dihedral triangulation), with the geometry kept as it was. An open surface whose opening a cap would cut (a terrain or floor with no skirt) is thickened along its normals instead, keeping its surface. remesh: a shell that crosses itself or is not a surface is rebuilt as the zero level set of its winding-number signed distance, the grid refined from resolution up to maxResolution until it deviates at most deviationTolerance of the mesh\'s size; for an open surface a shell around it on the same grid is tried too and the closer kept. solidify: an open sheet becomes a slab solidifyThickness thick (default 1/1000 of the mesh\'s size; 0 drops sheets), offset exactly along its normals and closed along its rim, or built on the grid where it folds too tightly for that. Normals, vertex colours, every UV channel and the material slots carry across; a rebuilt surface takes them from the nearest original surface of the same UV chart, so no triangle straddles a seam. The shells are then unioned (unionShells). A dynamic mesh actor (actorName) is repaired in place; a static mesh (meshPath) is written to outputPath (default <name>_Manifold beside it; the source is kept, engine content is never written) with its materials and collision. The reply has the tier used, the before and after topology, what each step changed, the deviation from the original (absolute and as a share of its size, and whether it is within the tolerance), and how far any cap reaches over a hole. A mesh already manifold is left as it is.',
    topics: ['repair mesh', 'make mesh watertight', 'fix non manifold mesh', 'close mesh holes', 'fix imported mesh', 'remesh to manifold'],
    whenToUse: ['A mesh check_manifold reports open, flipped or non-manifold must be closed before a boolean, a volume measure or an inside test.', 'An imported mesh must become a solid.'],
    whenNotToUse: ['Only the defects are needed; use check_manifold.', 'Holes only on an otherwise valid dynamic mesh with no other repair wanted; fill_holes is cheaper.'],
    inputProps: {
      actorName: { type: 'string', description: 'A dynamic mesh actor, repaired in place.' }, targetActor: P.targetActor, meshPath: MESH_PATH,
      mode: { type: 'string', enum: ['auto', 'exact', 'remesh'], description: 'auto (default): exact where it closes a shell, remesh where it does not; exact: refuse a shell it cannot close (NOT_REPAIRABLE_EXACTLY) rather than move its surface; remesh: rebuild every shell.' },
      resolution: { type: 'integer', minimum: 8, maximum: 256, description: 'Remesh cells along a shell\'s longest side to start with (default 96).' },
      maxResolution: { type: 'integer', minimum: 8, maximum: 512, description: 'Finest remesh grid tried while the result deviates more than deviationTolerance (default 192).' },
      deviationTolerance: { type: 'number', minimum: 0.000001, maximum: 1, description: 'Largest deviation aimed for, as a share of the mesh\'s bounds diagonal (default 0.005).' },
      solidifyThickness: { type: 'number', minimum: 0, description: 'Thickness an open sheet is given (default 1/1000 of the bounds diagonal); 0 drops sheets instead.' },
      weldTolerance: WELD,
      unionShells: { type: 'boolean', description: 'Union the repaired shells into one solid (default true); false keeps overlapping shells as they are.' },
      outputPath: { ...P.outputPath, description: 'With meshPath: where the repaired asset is written, a folder or a full path (default <name>_Manifold beside the source). A static mesh there is replaced in place.' },
      collision: COLLISION,
    },
    required: [], requiredOneOf: ['actorName', 'targetActor', 'meshPath'], effect: 'write', costLatency: 'interactive', costResources: 'high',
    outputProps: {
      mesh: { type: 'string', description: 'The actor or asset repaired.' },
      tier: { type: 'string', enum: ['already_manifold', 'exact', 'remesh', 'solidify'], description: 'The costliest tier any shell needed.' },
      before: TOPOLOGY, after: TOPOLOGY,
      shells: { type: 'array', items: { type: 'object', additionalProperties: false, properties: { tier: { type: 'string' }, triangles: { type: 'integer' }, reason: { type: 'string' } } }, description: 'Per shell: tier, triangles, and reason (why exact did not close it).' },
      weldedVertices: { type: 'integer', description: 'Vertices joined by the weld.' },
      removedDegenerate: { type: 'integer', description: 'Degenerate triangles dropped.' },
      removedDuplicate: { type: 'integer', description: 'Repeated triangles dropped.' },
      splitVertices: { type: 'integer', description: 'Vertices split where separate fans touched.' },
      flippedTriangles: { type: 'integer', description: 'Triangles turned to face out.' },
      holesFilled: { type: 'integer', description: 'Holes closed.' },
      droppedShells: { type: 'integer', description: 'Open sheets dropped (solidifyThickness 0).' },
      solidifyThickness: { type: 'number', description: 'The thickness open sheets were given, when any were.' },
      maxDeviation: { type: 'number', description: 'Largest distance between the result and the original: the result\'s vertices from the original, and the original\'s vertices and triangle middles from the result (surface the result buries, such as inner walls a union removes, left out).' },
      meanDeviation: { type: 'number', description: 'Mean of those distances.' },
      relativeMaxDeviation: { type: 'number', description: 'maxDeviation as a share of the original\'s bounds diagonal.' },
      withinTolerance: { type: 'boolean', description: 'Whether maxDeviation is within deviationTolerance of the diagonal.' },
      maxClosure: { type: 'number', description: 'Farthest any point of the result lies from the original, the middle of a cap over a hole included.' },
      remeshEdgeLength: { type: 'number', description: 'Remesh cell size, when a shell was remeshed.' },
      attributes: { type: 'object', additionalProperties: false, properties: { before: ATTRIBUTES, after: ATTRIBUTES }, description: 'What the mesh carried besides its shape before the repair and what the written result holds (after, when something was written): uvChannels, vertexColors (any not white), materialSlots.' },
      assetPath: { type: 'string', description: 'With meshPath: the repaired asset written.' },
      replaced: { type: 'boolean', description: 'With meshPath: a static mesh at assetPath was replaced in place.' },
      changedAssets: { type: 'array', items: { type: 'string' }, description: 'Assets written.' },
      seconds: { type: 'number', description: 'Time the repair took.' },
    },
    outputRequired: ['mesh', 'tier'],
    exampleInput: { action: 'repair_manifold', meshPath: '/Game/Props/SM_Crate', outputPath: '/Game/Props/' },
    exampleOutput: { success: true, mesh: '/Game/Props/SM_Crate.SM_Crate', tier: 'exact', holesFilled: 2, maxDeviation: 0, assetPath: '/Game/Props/SM_Crate_Manifold.SM_Crate_Manifold' },
  }),
  buildWorldRecord({
    parentTool: 'manage_geometry', action: 'mesh_boolean', plugins: PLUGIN,
    // Folded into boolean_mesh (booleanOp chain, manage-geometry.folds.ts), whose family it takes.
    family: 'operations', summary: 'Combine a chain of meshes through the Manifold library into one new static mesh asset: each operand (a placed actor, or a static mesh asset at a location, rotation and scale) is united with, cut from (subtract) or intersected with everything before it, so a wall with its door and window openings cut is one call. The result is a closed manifold whatever the overlap, coplanar faces included; normals, UVs and materials carry through (a cut face takes the cutter\'s), with the operands\' materials merged into its slots. An operand that is not closed is closed by the exact repair first (repairedOperands); one that cannot be is refused, naming it. The asset is written to outputPath (default /Game/GeneratedMeshes/CSG_Result; a static mesh there is replaced in place) with its pivot at the first operand, and placeActor places it there. A result with nothing left is EMPTY_RESULT, nothing written.',
    topics: ['cut door opening in wall', 'csg to static mesh', 'boolean static meshes', 'cut window hole', 'combine meshes into one asset', 'subtract mesh from mesh'],
    whenToUse: ['Openings must be cut in a wall or several meshes combined into one static mesh asset.', 'The meshes are static mesh assets or static mesh actors, not dynamic meshes.'],
    whenNotToUse: ['One placed dynamic mesh must be edited in place by another; use boolean_mesh.'],
    inputProps: {
      operands: { type: 'array', items: OPERAND, minItems: 2, maxItems: 64, description: 'The chain, at least two; the first is the base.' },
      outputPath: { ...P.outputPath, description: 'Where the result is written: a folder or a full asset path (default /Game/GeneratedMeshes/CSG_Result).' },
      collision: COLLISION,
      placeActor: { type: 'boolean', description: 'Place the result in the level at the first operand\'s location (default false).' },
      actorLabel: { type: 'string', description: 'Label of the placed actor (default the asset name); a label another actor answers to is refused ACTOR_NAME_TAKEN before anything is written.' },
    },
    required: ['operands'], effect: 'write', costLatency: 'interactive', costResources: 'high',
    outputProps: {
      ...CSG_OUTPUT,
      triangles: { type: 'integer', description: 'Triangles in the result.' },
      assetPath: { type: 'string', description: 'The static mesh written.' },
      replaced: { type: 'boolean', description: 'A static mesh at assetPath was replaced in place.' },
      pivot: { type: 'array', items: { type: 'number' }, description: 'The asset\'s pivot in world space [x, y, z].' },
      actorName: { type: 'string', description: 'With placeActor: the placed actor.' },
      placeError: { type: 'string', description: 'With placeActor: why the asset was written but no actor placed.' },
      refusedOperand: { type: 'integer', description: 'On a refusal: the operand that could not be used.' },
      changedAssets: { type: 'array', items: { type: 'string' }, description: 'Assets written.' },
    },
    exampleInput: { action: 'mesh_boolean', operands: [{ meshPath: '/Game/Kit/SM_Wall', location: { x: 0, y: 0, z: 0 } }, { meshPath: '/Engine/BasicShapes/Cube', location: { x: 0, y: 0, z: 100 }, scale: { x: 1, y: 0.4, z: 2 }, op: 'subtract' }], outputPath: '/Game/Kit/SM_Wall_Door' },
    exampleOutput: { success: true, kernel: 'manifold', manifold: true, genus: 1, assetPath: '/Game/Kit/SM_Wall_Door.SM_Wall_Door', triangles: 28 },
  }),
  buildWorldRecord({
    parentTool: 'manage_geometry', action: 'winding_number', plugins: PLUGIN,
    family: F, summary: 'Whether points lie inside a mesh (a placed actor, or a static mesh asset at location, rotation and scale), by its generalized winding number computed fast (Barill et al. 2018: about 1 inside a closed surface, 0 outside, graded for open or broken soups, which ray tests get wrong). Each point gets a result in order: its winding number, inside (|w| >= threshold, default 0.5), and with exact true the direct sum too, with the largest difference as a check. Up to 1,000 points go in one call, so the reply fits whole; more go in batches, and the tree is kept between calls on an unchanged mesh (treeReused), so later batches pay only the query. Build and query times come back. It only reads.',
    topics: ['is point inside mesh', 'inside outside test', 'winding number', 'point containment', 'point in mesh'],
    whenToUse: ['Points must be classified inside or outside a mesh, even one with holes or flipped faces.'],
    whenNotToUse: ['Whole props buried in others must be found in a level; use audit_placement.'],
    inputProps: {
      points: { type: 'array', minItems: 1, maxItems: 1000, items: VEC('A world-space point {x, y, z}.'), description: 'Points to classify (world space), at most 1,000 a call.' },
      actorName: ACTOR, targetActor: P.targetActor, meshPath: MESH_PATH,
      location: VEC('World location {x, y, z} of a meshPath mesh.'), rotation: ROT, scale: VEC('Scale {x, y, z} of a meshPath mesh.'),
      threshold: { type: 'number', minimum: 0, maximum: 1, description: 'Inside when |winding number| >= threshold (default 0.5).' },
      exact: { type: 'boolean', description: 'Also compute the exact O(n) sum per point and report the largest difference (default false).' },
    },
    required: ['points'], requiredOneOf: ['actorName', 'targetActor', 'meshPath'], effect: 'read', costLatency: 'interactive', costResources: 'low',
    outputProps: {
      mesh: { type: 'string', description: 'The actor or asset tested.' },
      triangles: { type: 'integer', description: 'Triangles in the tree.' },
      points: { type: 'integer', description: 'Points classified.' },
      insideCount: { type: 'integer', description: 'Points inside.' },
      threshold: { type: 'number', description: 'The threshold used.' },
      maxError: { type: 'number', description: 'With exact: the largest difference between fast and exact.' },
      results: { type: 'array', description: 'Per point, in order: winding (its winding number), inside, and with exact the direct sum (exact).',
        items: { type: 'object', additionalProperties: false, properties: { winding: { type: 'number' }, inside: { type: 'boolean' }, exact: { type: 'number' } } } },
      buildMs: { type: 'number', description: 'Tree build time (near 0 when reused).' },
      treeReused: { type: 'boolean', description: 'True when the tree built for this mesh by an earlier call was used.' },
      queryMs: { type: 'number', description: 'Query time for all points.' },
    },
    outputRequired: ['results'],
    exampleInput: { action: 'winding_number', actorName: 'DM_Box', points: [{ x: 0, y: 0, z: 50 }, { x: 500, y: 0, z: 0 }] },
    exampleOutput: { success: true, mesh: 'DM_Box', points: 2, insideCount: 1, results: [{ winding: 1, inside: true }, { winding: 0, inside: false }] },
  }),
];
