/**
 * Hard-surface modeling records (2 actions): compile_hard_surface (a CSG/SubD program evaluated through Manifold and
 * written as a static mesh) and audit_hard_surface (a mesh checked against its program's exact signed distance),
 * answered by the EngineWireCharacter domain pack (plugins/EngineWire/Source/EngineWireCharacter/Private/HardSurface/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildWorldRecord } from './builder.js';
import { num as NUM } from '../shared/schema-props.js';

const F = 'hard_surface';
const PLUGIN = ['GeometryScripting'] as const;

const VEC = (d: string): JsonObject => ({ type: 'object', description: d, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false });
const BOUNDARY = (d: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: d });

const PART: JsonObject = {
  type: 'object', additionalProperties: false,
  description: 'One part of the program. It combines with everything before it by op; the first part is the base.',
  properties: {
    name: { type: 'string', description: 'A name for messages (default partN).' },
    shape: { type: 'string', enum: ['box', 'cylinder', 'sphere', 'capsule', 'prism', 'lathe', 'tube', 'cage', 'mesh'], description: 'box (size, bevel), cylinder (radius, height along local Z, bevel), sphere (radius), capsule (radius, height end to end), prism (a plate: profile extruded height along Z, cornerRadius, bevel), lathe (profile turned about local Z, cornerRadius), tube (points and radius or radii), cage (a polygon cage refined by Catmull-Clark with semi-sharp creases), mesh (a static mesh asset).' },
    op: { type: 'string', enum: ['union', 'add', 'subtract', 'difference', 'intersect', 'intersection'], description: 'union (default), subtract or intersect, with everything before it.' },
    location: VEC('Where the part\'s centre sits in the model, in cm.'),
    rotation: { type: 'object', additionalProperties: false, description: 'Rotation {pitch, yaw, roll} in degrees.', properties: { pitch: { type: 'number' }, yaw: { type: 'number' }, roll: { type: 'number' } } },
    size: VEC('box: full extents in cm (default 100 each).'),
    bevel: { type: 'number', minimum: 0, description: 'box: radius of its rounded edges in cm; cylinder, prism: of the rims at both its ends (default 0, sharp). A larger one than the shape has room for is held there.' },
    radius: { type: 'number', minimum: 0, description: 'cylinder, sphere, capsule: radius in cm (default 50); tube: the same at every point.' },
    height: { type: 'number', minimum: 0, description: 'cylinder, capsule, prism: length along local Z in cm (default 100).' },
    profile: { type: 'array', items: { type: 'array', items: { type: 'number' } }, description: 'prism: a simple polygon [[x, y], ...] in local XY (either winding), extruded along Z, so it lies flat. rotation {roll: -90} stands it up with its y pointing up (roll 90 points it down). lathe: a simple polygon of [distance from the axis, z] points: [[0, 0], [20, 0], [14, 30], [0, 30]] is a solid foot, one that keeps off the axis a ring.' },
    cornerRadius: { type: 'number', minimum: 0, description: 'prism, lathe: rounds the profile\'s corners by this radius in cm (default 0, sharp), less where two corners are too close.' },
    points: { type: 'array', items: { type: 'array', items: { type: 'number' } }, maxItems: 256, description: 'tube: [[x, y, z], ...] in cm, at least two; it runs in a smooth curve through them, straight between two. A bend sharper than its thickness allows is eased by up to that thickness.' },
    radii: { type: 'array', items: { type: 'number' }, maxItems: 256, description: 'tube: a radius for each point instead of radius; 0 at an open end runs out to a tip.' },
    closed: { type: 'boolean', description: 'tube: joined to a ring, of three points or more (default false).' },
    flatEnds: { type: 'boolean', description: 'tube: cut straight at its ends (default false: rounded).' },
    cageVertices: { type: 'array', items: { type: 'array', items: { type: 'number' } }, description: 'cage: vertices [[x, y, z], ...] in cm.' },
    cageFaces: { type: 'array', items: { type: 'array', items: { type: 'integer' } }, description: 'cage: faces as vertex index loops, counter-clockwise seen from outside (all the other way round, they are turned); together a closed surface.' },
    creases: { type: 'array', items: { type: 'array', items: { type: 'number' } }, description: 'cage: [a, b, sharpness] per creased edge. Sharpness s keeps the edge sharp for s levels and blends a fraction (DeRose 1998); 10 or more is sharp at every level.' },
    corners: { type: 'array', items: { type: 'integer' }, description: 'cage: vertices that stay sharp corners.' },
    levels: { type: 'integer', minimum: 0, maximum: 5, description: 'cage: Catmull-Clark levels (default 2; each multiplies faces by 4).' },
    meshPath: { type: 'string', description: 'mesh: a static mesh asset; closed by the exact repair when it is not a closed manifold, refused when it cannot be. Never the output: compile_hard_surface refuses its own outputPath here (INVALID_ARGUMENT).' },
    count: { type: 'integer', minimum: 1, maximum: 256, description: 'Copies in a line, step apart (default 1).' },
    step: VEC('Offset between copies in a line, in cm.'),
    radialCount: { type: 'integer', minimum: 1, maximum: 256, description: 'Copies turned evenly about radialAxis through radialCenter (default 1).' },
    radialAxis: VEC('Axis of the radial copies (default Z).'),
    radialCenter: VEC('A point on the radial axis (default the model origin).'),
    material: { type: 'integer', minimum: 0, maximum: 63, description: 'Material slot of the part\'s faces (default 0); a cut face takes the cutter\'s slot.' },
  },
};

const PROGRAM_INPUT: Record<string, JsonObject> = {
  parts: { type: 'array', items: PART, minItems: 1, maxItems: 256, description: 'The program, in order: each part united with, cut from or intersected with everything before it.' },
  tolerance: { type: 'number', minimum: 0.001, maximum: 10, description: 'Chord tolerance of curved parts in cm (default 0.05): a circle gets the segments that keep its polygon within this (8 to 512), and enough of them that a round part shades round (each turns less than hardAngle). A finer tolerance multiplies the triangles the program\'s budget counts.' },
  hardAngle: { type: 'number', minimum: 1, maximum: 179, description: 'Edges whose faces turn more than this many degrees are hard: their normals split (default 30).' },
};

const AUDIT_INPUT: Record<string, JsonObject> = {
  surfaceSamples: { type: 'integer', minimum: 16, maximum: 200000, description: 'Points sampled on the surface (default 4096).' },
  volumeSamples: { type: 'integer', minimum: 100, maximum: 1000000, description: 'Points sampled in the bounds for the solid check (default 20000).' },
  auditTolerance: { type: 'number', minimum: 0, description: 'How far the surface may lie from the program\'s, in cm (default the program\'s tolerance, or the measured chord error when that is larger, plus 1e-4 of the size).' },
  minThickness: { type: 'number', minimum: 0, description: 'Thinnest wall allowed in cm, measured straight into the solid from each sample (default 0: not checked).' },
  minAngle: { type: 'number', minimum: 0, maximum: 30, description: 'A triangle with a smaller angle is a sliver (default 1 degree).' },
  maxSliverShare: { type: 'number', minimum: 0, maximum: 1, description: 'Share of sliver triangles allowed (default 0.02). A sliver is under minAngle and under a thousandth of the model\'s size across: what a boolean leaves along a seam, not a strip of a tessellated curve or bevel, however narrow, nor a thin triangle within a wider face it shades as one with.' },
};

const PROOF_OUTPUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule held.' },
  failed: NUM('Rule checks that failed.'),
  rules: BOUNDARY('Per rule {checked, failed}: manifold, program_surface, program_solid, hard_edges, normals_outward, slivers, thickness.'),
  violations: { type: 'array', items: BOUNDARY('A violation.'), description: 'The first 50 violations: {rule, where}, each with the point that proves it.' },
  topology: BOUNDARY('triangles, boundaryEdges, nonManifoldEdges, inconsistentEdges, nonManifoldVertices, selfIntersections, shells, genus, volume, area, manifold.'),
  surfaceMaxDeviation: NUM('With a program: the largest |signed distance| of a surface sample to the program\'s surface, in cm.'),
  symmetricDifferenceVolume: NUM('With a program: the estimated volume solid in one and not the other (cm^3), from the probes.'),
  symmetricDifferenceError: NUM('Its 95% interval half-width.'),
  programVolume: NUM('The program\'s volume estimated from the probes.'),
  tolerance: NUM('The tolerance the program rules used.'),
  chordError: NUM('The largest gap measured between a tessellated part and its exact surface.'),
  sliverShare: NUM('Share of sliver triangles.'),
  needles: NUM('Triangles with an angle under minAngle, slivers or not.'),
  hardEdgeEndsChecked: NUM('Edge ends whose normals were compared.'),
  surfaceWorstAt: { type: 'array', items: { type: 'number' }, description: 'Where the surface lies farthest from the program\'s [x, y, z].' },
  thinnestAt: { type: 'array', items: { type: 'number' }, description: 'Where the thinnest wall was measured [x, y, z].' },
  meshVolumeSampled: NUM('The mesh\'s volume estimated from the same probes.'),
  thinnest: NUM('With minThickness: the thinnest wall measured, in cm.'),
  seconds: NUM('Time the audit took.'),
};

export const GEOMETRY_HARD_SURFACE_RECORDS: readonly CapabilityRecordSource[] = [
  buildWorldRecord({
    parentTool: 'manage_geometry', action: 'compile_hard_surface', plugins: PLUGIN,
    family: F, summary: 'Model a hard-surface prop (a crate, a weapon body, a panel, a machine part) from a program of parts and write it as one static mesh asset. Parts are boxes, cylinders and plates of any outline with rounded edges, spheres, capsules, profiles turned on a lathe, tubes along a curve, subdivision cages and existing static meshes, each placed, repeated in a line or around an axis (bolt rings, vents), and united with, cut from or intersected with everything before it. Curved parts are tessellated within tolerance; a cage is refined by Catmull-Clark with DeRose\'s semi-sharp creases (an edge of sharpness s stays sharp for s levels, a fraction blends); a mesh part that is not a closed manifold is closed by the exact repair first. The chain runs exactly through Manifold (kernel engine runs the engine\'s own mesh boolean instead, for comparison), normals split at edges sharper than hardAngle, UVs are box-projected, and the asset (outputPath, default /Game/GeneratedMeshes/SM_HardSurface; replaced in place) is read back and proved by audit_hard_surface against the program\'s exact signed distance: closed manifold with no crossing faces, surface within tolerance of the program\'s, solid exactly where the program is, hard edges split, no slivers, walls at least minThickness. Refused before anything is built: a program over its budget (BUDGET_EXCEEDED: at most 4096 copies and 2 million triangles of copies before the booleans, counted by the rule the tessellation uses), and an outputPath that is a mesh part\'s own asset (INVALID_ARGUMENT, nothing changed). The parts are tessellated and the chain run on a worker thread, so the editor keeps drawing (kernel engine runs its booleans on the game thread), and the proof too; a call still running at the transport\'s answer window is answered with its task (manage_tools get_task_result), whose progress names the step, and cancelling it (manage_tools cancel_task) stops it (CANCELLED): nothing is written when it stops before the write; stopped during the proof, the asset stays written. placeActor places it as one undo step: a new actor at location (default the origin); a rerun reuses only the actor a compile of this asset placed (tagged by it, or showing this mesh) and moves it only when location is given, and an actor of another kind or mesh under that label is left as it is and refused (ACTOR_NAME_TAKEN); when another level is open by the time the asset is proved, nothing is placed (WORLD_CHANGED).',
    topics: ['hard surface modeling', 'model a prop with booleans', 'csg modeling', 'subdivision surface with creases', 'bevel and boolean a mesh', 'bolt holes around a ring', 'catmull clark creases', 'procedural sci-fi panel', 'turn a profile on a lathe', 'tube along a curve'],
    whenToUse: ['A hard-surface prop or part must be modeled from primitives, cuts and subdivision cages, as one clean closed mesh.', 'A boolean chain must be proved correct, not only run.'],
    whenNotToUse: ['Two placed meshes only need one boolean; use mesh_boolean.', 'An imported mesh only needs closing; use repair_manifold.'],
    inputProps: {
      ...PROGRAM_INPUT,
      uvScale: { type: 'number', minimum: 0.001, description: 'cm per UV unit of the box projection (default 100).' },
      materials: { type: 'array', items: { type: 'string' }, maxItems: 64, description: 'Material per slot (by part material index). In plain colours a model reads as clay: asset.process_asset process=finish on it afterwards gives worn rims, dirt in the cracks and a grain.' },
      outputPath: { type: 'string', description: 'Where the asset is written: a full /Game path or a folder ending in / (default /Game/GeneratedMeshes/SM_HardSurface). A static mesh there is replaced in place; a mesh part\'s own asset (INVALID_ARGUMENT) or any other asset there (ASSET_EXISTS) is refused before anything is built, and checked again before the write.' },
      collision: { type: 'string', enum: ['box', 'complex', 'none'], description: 'Collision of the asset (default complex).' },
      repair: { type: 'boolean', description: 'Collapse or turn the degenerate and sliver triangles the booleans leave, each change within half the tolerance and the sliver pass kept only where it adds no open, non-manifold or crossing edge (default true). False keeps the kernel\'s raw output, to audit a kernel by itself.' },
      precision: { type: 'number', minimum: 0.0000001, maximum: 1, description: 'The booleans\' tolerance in cm (default 2e-6 of the model\'s size): faces coplanar to within it meet as coplanar, and slivers thinner are collapsed.' },
      kernel: { type: 'string', enum: ['manifold', 'engine'], description: 'manifold (default): exact booleans through Manifold; engine: the engine\'s own mesh boolean, for comparison (its result is audited the same way).' },
      placeActor: { type: 'boolean', description: 'Place the asset in the level as one undo step (default false). A rerun reuses the actor a compile of this asset placed under actorLabel; any other actor answering to that label is left as it is and refused (ACTOR_NAME_TAKEN) before anything is built.' },
      location: VEC('Where to place it: a new actor goes here (default the origin); a reused one moves only when it is given.'),
      actorLabel: { type: 'string', description: 'Label of the placed actor (default the asset name).' },
      ...AUDIT_INPUT,
    },
    required: ['parts'], effect: 'write', behavior: { longRunning: true }, costLatency: 'long-running', costResources: 'high',
    outputProps: {
      assetPath: { type: 'string', description: 'The static mesh written.' },
      replaced: { type: 'boolean', description: 'A static mesh at assetPath was replaced in place.' },
      kernel: { type: 'string', description: 'The boolean kernel that ran.' },
      instances: NUM('Copies of parts after repetition.'),
      parts: NUM('Parts in the program.'),
      inputTriangles: NUM('Triangles of all copies before the booleans.'),
      triangles: NUM('Triangles of the result.'),
      genus: NUM('Genus of the result (manifold kernel).'),
      shells: NUM('Closed shells of the result (manifold kernel).'),
      materialSlots: NUM('Material slots written.'),
      actorName: { type: 'string', description: 'With placeActor: the actor.' },
      actorSpawned: { type: 'boolean', description: 'With placeActor: true when a new actor was placed, false when the one an earlier compile placed was reused.' },
      changedAssets: { type: 'array', items: { type: 'string' }, description: 'Assets written.' },
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'The proof\'s verdict.' },
      proof: BOUNDARY('audit_hard_surface\'s answer on the asset as stored.'),
      precision: NUM('The tolerance the booleans used, in cm.'),
      degenerateFixed: NUM('Collapses and flips that removed what the booleans left degenerate.'),
      sliversFixed: NUM('Collapses and turns that removed seam slivers (kept only where they left the mesh no worse).'),
      chordError: NUM('The largest gap between a tessellated part and its exact surface, in cm.'),
      seconds: NUM('Time the evaluation took.'),
    },
    outputRequired: ['assetPath', 'verdict', 'proof'],
    exampleInput: { action: 'compile_hard_surface', parts: [
      { name: 'plate', shape: 'prism', profile: [[-40, -30], [40, -30], [40, 30], [-40, 30]], cornerRadius: 10, height: 8, bevel: 2 },
      { name: 'holes', shape: 'cylinder', op: 'subtract', radius: 3, height: 20, location: { x: 32, y: 22, z: 0 }, radialCount: 2 },
      { name: 'knob', shape: 'lathe', profile: [[0, 3], [18, 3], [15, 14], [17, 22], [0, 24]], cornerRadius: 2, material: 1 },
      { name: 'handle', shape: 'tube', points: [[-30, 0, 3], [-34, 0, 20], [0, 0, 34], [34, 0, 20], [30, 0, 3]], radius: 3, material: 2 },
    ], outputPath: '/Game/Props/SM_Panel' },
    exampleOutput: { success: true, assetPath: '/Game/Props/SM_Panel.SM_Panel', kernel: 'manifold', parts: 4, instances: 5, materialSlots: 3, verdict: 'pass', proof: { verdict: 'pass', failed: 0 } },
  }),
  buildWorldRecord({
    parentTool: 'manage_geometry', action: 'audit_hard_surface', plugins: PLUGIN,
    family: F, summary: 'Check a static mesh (meshPath, or the mesh of a static mesh actor by actorName) as a hard-surface model, reading it as stored. It only reads. manifold: closed and oriented, no fins, touching fans, crossing, degenerate or repeated triangles, facing out. With the program it was built from (parts, as compile_hard_surface takes them): program_surface, every surface sample within tolerance of the program\'s exact signed distance (Quilez\'s primitive distances folded by min and max stay 1-Lipschitz, so a sample farther off proves the mesh is off by at least that much); program_solid, probes over the bounds solid in the mesh by winding number exactly where the program\'s distance is negative (a disagreement farther than the tolerance from the surface proves a missing or extra piece). hard_edges: across edges sharper than hardAngle the normals split, across gentler ones they are shared; normals_outward; slivers (triangles with an angle under minAngle, at most maxSliverShare); thickness (with minThickness, rays straight into the solid). Each failure names the point that proves it. actorName is found as the actor tools find it (one the caller may not reach is not found); a program over compile_hard_surface\'s budget is refused (BUDGET_EXCEEDED). The program is tessellated and the mesh audited on a worker thread; a call still running at the transport\'s answer window is answered with its task (manage_tools get_task_result), and cancelling it stops it (CANCELLED; it changes nothing).',
    topics: ['audit hard surface mesh', 'check boolean result', 'verify mesh matches csg', 'check hard edge normals', 'mesh wall thickness check', 'check mesh for slivers'],
    whenToUse: ['A hard-surface mesh must be checked before use: watertight, shaded right, walls thick enough, and the shape its program describes.'],
    whenNotToUse: ['Only topology is needed; check_manifold is cheaper.'],
    inputProps: {
      meshPath: { type: 'string', description: 'A static mesh asset.' },
      actorName: { type: 'string', description: 'A static mesh actor, instead of meshPath.' },
      ...PROGRAM_INPUT,
      ...AUDIT_INPUT,
    },
    requiredOneOf: ['meshPath', 'actorName'], effect: 'read', behavior: { longRunning: true }, costLatency: 'long-running', costResources: 'medium',
    outputProps: {
      mesh: { type: 'string', description: 'The asset checked.' },
      programChecked: { type: 'boolean', description: 'A program was given and its rules checked.' },
      triangles: NUM('Triangles checked.'),
      ...PROOF_OUTPUT,
    },
    outputRequired: ['mesh', 'verdict'],
    exampleInput: { action: 'audit_hard_surface', meshPath: '/Game/Props/SM_Panel', minThickness: 2 },
    exampleOutput: { success: true, mesh: '/Game/Props/SM_Panel.SM_Panel', verdict: 'pass', failed: 0, programChecked: false },
  }),
];
