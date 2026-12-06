/**
 * PCG biome records (2 actions): compile_biome, which solves a biome of
 * species under rules (slope, height, spacing, footprints, road verges,
 * sightlines) and writes it as a PCG graph, and verify_biome, which judges a
 * biome in the level against the same rules on the level itself.
 *
 * Grounded in the EngineWirePCG pack (Private/Biome/): McpBiomeSolve.cpp,
 * McpBiomeVerify.cpp, McpBiomeCompile.cpp.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildWorldRecord } from './builder.js';

const F = 'pcg-biome';
const PLUGIN = ['PCG'] as const;
const RANGE = (what: string) => ({ type: 'array', items: { type: 'number' }, minItems: 2, maxItems: 2, description: what });
const XYZ_OR_ACTOR = (what: string) => ({ description: `${what}: {x, y, z} in world cm, or an actor label (its location).` });
const LINE_END = (what: string) => ({ description: `${what}: {x, y, z} in world cm, or an actor label (the centre of the top of its bounds, where one stands on it; the check of the rest of the level passes through it).` });

const BIOME_INPUT = {
  bounds: {
    type: 'object', additionalProperties: false, description: 'The area the biome covers, {min: {x, y}, max: {x, y}} in world cm (1 m to 400 km2).',
    properties: {
      min: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' } }, required: ['x', 'y'], additionalProperties: false },
      max: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' } }, required: ['x', 'y'], additionalProperties: false },
    },
    required: ['min', 'max'],
  },
  species: {
    type: 'array', minItems: 1, maxItems: 16, description: 'The plants or props that grow, each a static mesh with its rules; the largest footprint is placed first.',
    items: {
      type: 'object', additionalProperties: false, required: ['meshPath'],
      properties: {
        name: { type: 'string', description: 'What the reply calls it (default the mesh name).' },
        meshPath: { type: 'string', description: 'The static mesh (/Game/...).' },
        densityPerHa: { type: 'number', minimum: 0, maximum: 200000, description: 'Wanted instances per hectare of the ground it may grow on (default 100).' },
        spacingCm: { type: 'number', minimum: 0, description: 'Nearest one of the same species, pivot to pivot (default twice radiusCm).' },
        radiusCm: { type: 'number', minimum: 1, description: 'Its footprint at scale 1, which no other instance\'s footprint overlaps (default half the larger of the mesh\'s width and depth).' },
        slope: RANGE('[min, max] ground slope in degrees it grows on (default [0, 90]).'),
        height: RANGE('[min, max] ground height in world cm it grows at (default any).'),
        scale: RANGE('[min, max] uniform scale, picked at random per instance (default [1, 1]).'),
        alignToNormal: { type: 'boolean', description: 'Tilt each instance to the ground\'s normal (default false: upright).' },
        clumping: { type: 'number', minimum: 0, maximum: 1, description: '0 spreads it evenly (default); 1 grows it only in clumps of a smooth random field.' },
        clumpSizeCm: { type: 'number', minimum: 100, description: 'Size of a clump (default 2000).' },
      },
    },
  },
  roads: {
    type: 'array', description: 'Roads whose verges stay bare: each {actor: a spline actor, clearanceCm (default 300) from its centre line to the nearest footprint}.',
    items: { type: 'object', additionalProperties: false, required: ['actor'], properties: { actor: { type: 'string', description: 'An actor with a spline (a road from plan_road, a landscape spline).' }, clearanceCm: { type: 'number', minimum: 0, description: 'Distance kept from the spline to any footprint (default 300).' } } },
  },
  sightlines: {
    type: 'array', description: 'Lines that must stay in view: nothing the biome places stands in one (what its mesh draws, so grass under a line is fine).',
    items: { type: 'object', additionalProperties: false, required: ['from', 'to'], properties: { from: LINE_END('One end'), to: LINE_END('The other end'), radiusCm: { type: 'number', minimum: 1, maximum: 5000, description: 'The line\'s own thickness (default 50).' } } },
  },
  groundActors: { type: 'array', items: { type: 'string' }, description: 'Actors that count as ground besides landscapes (a floor mesh); anything else solid is an obstacle nothing grows on.' },
  cellCm: { type: 'number', minimum: 25, maximum: 5000, description: 'Spacing of the ground samples (default 1 m, wider to keep 250,000 samples); one that samples the bounds over 1,000,000 times is refused.' },
  seed: { type: 'integer', minimum: 0, description: 'The same seed gives the same biome (default 0).' },
  maxInstances: { type: 'integer', minimum: 1, maximum: 200000, description: 'Most instances in all (default 20000).' },
  landmarks: {
    type: 'array', maxItems: 16, description: 'Landmarks laid by their relations before the plants grow (constraint layout): a camp near the road, a tower far from it and seen from the gate, a well beside the camp. Each its own static mesh (not a species\' mesh); its footprint ground within slopeMaxDeg and height, off the roads and sightlines; at least landmarkGapCm between two footprints; reachable on foot unless told not to. Plants never grow on a footprint nor on the walkway to it, and stay out of each view a landmark must be seen in.',
    items: {
      type: 'object', additionalProperties: false, required: ['name', 'meshPath'],
      properties: {
        name: { type: 'string', description: 'Its name, which other landmarks\' relations use.' },
        meshPath: { type: 'string', description: 'Its static mesh (/Game/...), one of its own.' },
        radiusCm: { type: 'number', minimum: 1, maximum: 100000, description: 'Its footprint (default the mesh bounds\' farthest reach in plan).' },
        slopeMaxDeg: { type: 'number', minimum: 0, maximum: 90, description: 'Steepest ground under its footprint (default 8).' },
        height: RANGE('[min, max] ground height in world cm it stands at (default any).'),
        near: { type: 'array', items: { type: 'object', additionalProperties: false, required: ['to', 'withinCm'], properties: { to: { description: '"road", another landmark\'s name, {x, y, z} or an actor.' }, withinCm: { type: 'number', minimum: 0, description: 'At most this far (plan distance, centre to the road\'s centre line, a point or the other\'s centre).' } } }, description: 'What it stands near.' },
        far: { type: 'array', items: { type: 'object', additionalProperties: false, required: ['to', 'atLeastCm'], properties: { to: { description: '"road", another landmark\'s name, {x, y, z} or an actor.' }, atLeastCm: { type: 'number', minimum: 0, description: 'At least this far.' } } }, description: 'What it stands away from.' },
        faces: { description: 'What it turns to face: "road" (the nearest point of the nearest road), another landmark\'s name, {x, y, z} or an actor.' },
        seenFrom: { type: 'array', items: XYZ_OR_ACTOR('An eye'), description: 'Eyes with an open line over the ground to its top; the plants keep out of each line too.' },
        reachable: { type: 'boolean', description: 'Walked to from a road (or walkFrom) over ground no steeper than walkSlopeDeg, round every other landmark (default true).' },
      },
    },
  },
  walkFrom: { type: 'array', items: XYZ_OR_ACTOR('A start'), description: 'Where walks to the landmarks start (default the roads\' verges).' },
  walkSlopeDeg: { type: 'number', minimum: 0, maximum: 90, description: 'Steepest ground a walk climbs (default 30).' },
  walkwayCm: { type: 'number', minimum: 0, maximum: 2000, description: 'Width kept bare of plants along the walk to each landmark (default 120).' },
  landmarkGapCm: { type: 'number', minimum: 0, description: 'Room between two landmarks\' footprints (default 200).' },
  landmarkSeconds: { type: 'number', minimum: 0.1, maximum: 120, description: 'Time the layout solver has (default 5).' },
  landmarkAnnealSteps: { type: 'integer', minimum: 0, maximum: 10000, description: 'Annealing steps off the grid; 0 keeps the solver\'s grid spots (default 400).' },
  navRounds: { type: 'integer', minimum: 0, maximum: 12, description: 'Landmark layouts walked on a Recast nav mesh of the ground with the level\'s agent before one is kept (default 4; 0: the grid walk alone).' },
} as const;

const SIGHTLINES_OUT = { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each sightline: name, status clear, blocked_by_biome (blockedBy: the instances in it) or blocked_by_scene (sceneActor: something else in the level blocks it first, not counted against the biome).' } as const;
const RULES_OUT = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Each rule judged (on_ground, slope, height, road, spacing, sightline, and with landmarks landmark_*): {checked, failed}.' } as const;

export const PCG_BIOME_RECORDS: readonly CapabilityRecordSource[] = [
  buildWorldRecord({
    parentTool: 'manage_pcg', action: 'compile_biome', plugins: PLUGIN, dispatchAction: 'compile_biome',
    topics: ['biome', 'scatter vegetation', 'forest', 'procedural foliage', 'trees on slopes', 'keep roads clear', 'keep sightline open', 'pcg biome'],
    family: F, summary: 'Grow a biome over the level\'s ground from rules, and build it as a PCG graph: species (each a static mesh) grow only on their slope and height range, at their density, at least their spacing from their own kind and with no two footprints overlapping, never within a road\'s clearance, and never in a sightline that must stay open (grass may grow under one, a tree may not). The ground is read by vertical traces over bounds (landscapes, plus groundActors; anything else solid is an obstacle). With landmarks, they are laid first by constraint layout: each landmark\'s candidate spots are ground samples (about 400 each, a grid refined to half its spacing while no layout holds on it, down to every sample) where it holds its own rules and a walk could reach it; CP-SAT picks one spot each so every pair holds (footprints apart, near and far between them), flattest footprints and nearest to what each must be near first, and with every pair under an assumption, so a layout that cannot exist answers LANDMARKS_INFEASIBLE naming the pairs that rule it out; the walk is checked on the layout (another landmark may wall one off) and a layout that fails it is cut and solved again; simulated annealing then moves each off the grid, every rule and the walk held at each step; the layout is then walked on a Recast nav mesh built in a probe world for the level\'s own agent (its steepest slope walkSlopeDeg) on the ground as read, each landmark\'s mesh standing where it was laid, from the roads or walkFrom, and a landmark it reaches no ground beside is cut and the layout solved again, up to navRounds layouts (layout: each landmark\'s location, yaw, candidates and walk; solver, gridOptimal (CP-SAT proved its grid choice optimal; annealing then moves it off the grid), walkCuts, solverCost, cost, annealAccepted; navmesh: rounds, cuts, reached, unreached, agentRadiusCm, maxSlopeDeg, polysReached, buildSeconds). The plants\' solve is multi-class dart throwing (Wei 2010): each dart goes to the species least filled so far, and a dart meeting only smaller, better-filled species takes their place (species[].evicted), so every rule holds by construction on the ground as sampled, and each solved instance is then judged on the ground traced under it as verify_biome judges it and dropped if that breaks a rule (species[].offGround); a density the rules cannot hold comes back short with why (species[].stop: reached, no_room, no_ground, budget; with no_room, stoppedBy names the rule that turned most darts away: clumping, ground, roads, sightlines or spacing). The layout is written to graphPath as Create Points nodes (the solved points) feeding Static Mesh Spawners, on actor actorName (made with a box of the bounds, in folder Biomes, one undo step), generated, and proved by verify_biome on what it spawned (proof, verdict pass, fail or not_run when the generation outlasts 20 s). The same seed gives the same biome; compile again to change it. dryRun solves and builds nothing. Refused: INVALID_ARGUMENT, ASSET_NOT_FOUND (a mesh), ACTOR_NOT_FOUND (a road, sightline end, landmark point or ground actor), ACTOR_NAME_TAKEN (actorName is an actor compile_biome did not make), WORLD_CHANGED (the editor\'s level changed while the plants were solved), LANDMARKS_INFEASIBLE, SOLVER_UNAVAILABLE (the CP-SAT library is not installed), NOTHING_PLACED.',
    whenToUse: ['A forest, meadow or scatter of props must follow rules: where each kind grows, how far apart, roads kept clear, a view kept open.'],
    whenNotToUse: ['Hand-placing a few instances (build_environment add_foliage).', 'Authoring a PCG graph node by node (add_pcg_node).'],
    inputProps: {
      ...BIOME_INPUT,
      actorName: { type: 'string', description: 'The biome\'s actor (default Biome): made when absent; an earlier biome of that name is compiled again in place; any other actor of that name is refused ACTOR_NAME_TAKEN.' },
      graphPath: { type: 'string', description: 'The PCG graph written (default /Game/PCG/<actorName>_Biome); a graph there is replaced only when it is the graph of the biome being compiled again, else refused ASSET_ALREADY_EXISTS.' },
      save: { type: 'boolean', description: 'Save the graph asset (default true); the level is left unsaved.' },
      dryRun: { type: 'boolean', description: 'Solve and report, building nothing (default false).' },
    },
    required: ['bounds', 'species'], effect: 'write', behavior: { longRunning: true, safeToRetry: false }, costLatency: 'long-running', costResources: 'high',
    exampleInput: { action: 'compile_biome', bounds: { min: { x: -5000, y: -5000 }, max: { x: 5000, y: 5000 } }, species: [{ meshPath: '/Game/Trees/SM_Pine', densityPerHa: 80, slope: [0, 30] }, { meshPath: '/Game/Grass/SM_Grass', densityPerHa: 3000, spacingCm: 60 }], roads: [{ actor: 'Road', clearanceCm: 400 }] },
    exampleOutput: { success: true, message: 'Compiled 3240 instance(s) into /Game/PCG/Biome_Biome; proof: pass, all 3240 instance(s) hold every rule.', verdict: 'pass', instances: 3240 },
    outputProps: {
      species: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each species: name, wanted (density x suitableHa), placed, suitableHa (the ground its slope and height rules allow, off the roads), stop, stoppedBy (with no_room), evicted (instances a larger species took the place of), offGround (solved, then dropped before writing: the level\'s own ground traced under it broke its on_ground, slope or height rule, a fold or lip between the samples the solve read).' },
      instances: { type: 'number', description: 'Instances placed in all.' },
      ground: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'samples, groundSamples, obstacleSamples and cellCm of the ground read.' },
      graphPath: { type: 'string', description: 'The PCG graph written.' },
      graphSaved: { type: 'boolean', description: 'Whether the graph reached disk.' },
      actorName: { type: 'string', description: 'The biome actor\'s label.' },
      generated: { type: 'boolean', description: 'Whether the PCG generation finished within 20 s.' },
      verdict: { type: 'string', enum: ['pass', 'fail', 'inconclusive', 'not_run'], description: 'verify_biome\'s verdict on what was spawned.' },
      proof: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'verify_biome\'s full answer on the spawned instances.' },
      layout: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With landmarks: landmarks (name, location, yaw, candidates, walkSamples), solver, placed, gridOptimal (the grid choice was proved optimal; annealing moves it after), walkCuts, stride, refinements, solverCost, cost, annealAccepted, ms, why, navmesh (rounds, cuts, reached, unreached, agentRadiusCm, maxSlopeDeg, starts, polysReached, buildSeconds, why).' },
      ms: { type: 'number', description: 'Milliseconds the call took.' },
    },
  }),
  buildWorldRecord({
    parentTool: 'manage_pcg', action: 'verify_biome', plugins: PLUGIN, dispatchAction: 'verify_biome',
    topics: ['check biome', 'vegetation rules', 'trees on road', 'foliage blocking view', 'scatter spacing check', 'verify biome'],
    family: F, summary: 'Judge a biome in the level against its rules, reading only: every instance on actorName\'s instanced static mesh components whose mesh is a listed species (a compile_biome actor, or any actor holding instances) is checked where it stands. on_ground: within 15 cm of the ground traced under it (the biome itself passed through); slope and height: that ground within the species\' range (2 degrees and 15 cm of slack); spacing: no nearer its own kind than spacingCm, no footprint overlapping another\'s; road: no footprint within clearanceCm of the road\'s own spline; sightline: no instance\'s mesh bounds (oriented, so what it draws) cut the line, and whether anything else in the level blocks it (blocked_by_scene, not counted against the biome). With landmarks, each is found by its mesh and judged where it stands on the ground read again: landmark_placed (one of it), landmark_clear (no plant on its footprint), landmark_rules (its own rules: footprint ground, slope, height, roads, sightlines, views over the ground, road and point relations), landmark_on_ground, landmark_pair (room between two, their relations), landmark_faces (within 2 degrees), landmark_reach (the walk from the roads with every plant\'s footprint in the way) and landmark_seen (each view past the plants\' mesh bounds and through the level). verdict pass (every rule holds on every instance), fail (violations: rule, species, instance, location, detail; 50 at most) or inconclusive (nothing listed to judge, or an instance with no ground under it). Refused: INVALID_ARGUMENT, ASSET_NOT_FOUND, ACTOR_NOT_FOUND.',
    whenToUse: ['After moving a road, a camera or the terrain: does the vegetation still keep to its rules?', 'Checking hand-placed or imported scatter against a biome\'s rules.'],
    whenNotToUse: ['Placing the biome (compile_biome).'],
    inputProps: { ...BIOME_INPUT, actorName: { type: 'string', description: 'The actor whose instanced meshes are the biome.' } },
    required: ['bounds', 'species', 'actorName'], effect: 'read', costLatency: 'interactive', costResources: 'medium',
    exampleInput: { action: 'verify_biome', actorName: 'Biome', bounds: { min: { x: -5000, y: -5000 }, max: { x: 5000, y: 5000 } }, species: [{ meshPath: '/Game/Trees/SM_Pine', slope: [0, 30] }] },
    exampleOutput: { success: true, message: 'Biome on Biome: pass, all 812 instance(s) hold every rule.', verdict: 'pass', instances: 812 },
    outputProps: {
      verdict: { type: 'string', enum: ['pass', 'fail', 'inconclusive'], description: 'What the check found.' },
      rules: RULES_OUT,
      violations: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'fail: each broken rule (rule, species, component, instance, location, detail), 50 at most.' },
      sightlines: SIGHTLINES_OUT,
      landmarks: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'With landmarks: each judged (name, slopeDeg).' },
      landmarkViews: SIGHTLINES_OUT,
      instances: { type: 'number', description: 'Instances of listed species judged.' },
      unlistedInstances: { type: 'number', description: 'Instances of other meshes on the actor, not judged.' },
      unjudged: { type: 'number', description: 'Instances with no ground under them to judge.' },
      ms: { type: 'number', description: 'Milliseconds the call took.' },
    },
  }),
];
