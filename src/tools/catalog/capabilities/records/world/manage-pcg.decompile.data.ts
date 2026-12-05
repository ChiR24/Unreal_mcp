/**
 * PCG decompile record (1 action): decompile_placement, which reads hand-placed
 * static mesh actors back as PCG rules (rows, grids and rings as splines
 * sampled, the rest as points), generates them and proves the regrown set
 * matches what was placed.
 *
 * Grounded in the EngineWirePCG pack (Private/Decompile/) over the e-graph CAD
 * decompiler (EngineWire Public/McpEGraphCad.h).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildWorldRecord } from './builder.js';

export const PCG_DECOMPILE_RECORDS: readonly CapabilityRecordSource[] = [
  buildWorldRecord({
    parentTool: 'manage_pcg', action: 'decompile_placement', plugins: ['PCG'], dispatchAction: 'decompile_placement',
    topics: ['hand placed to pcg', 'convert placed actors to pcg', 'decompile placement', 'procedural from manual layout', 'fence row to spline', 'ring of chairs', 'grid of pillars'],
    family: 'pcg-decompile', summary: 'Turn hand-placed static mesh actors (named by actors, tag or folder) into PCG rules that regrow them. The placement is decompiled by equality saturation into the smallest program over closed forms (Szalinski-style: a row of equal steps, a grid of rows, a ring round a centre, each with its turn and scale lifted out), and each part becomes a rule with the closed form\'s own parameters: a row is a straight spline sampled N times, a grid is a row copied along another, a whole ring is a closed circular spline sampled N times; each passes a Transform Points node (the turn, absolute or along the spline, and the scale) into a Static Mesh Spawner. A part no rule reproduces within the tolerances (an arc short of a whole turn, random turns, scattered strays) stays as its own points, with why. The graph is written to graphPath on actor name (made with a box round the actors, in folder Decompiled), generated, and proved: each spawned instance against the nearest placed one of its mesh and back, matched one to one (no two placed share a nearest; unmatched counts them), counts per mesh equal, within twice the tolerances (proof, verdict pass, fail or not_run when the generation outlasts 20 s). replace removes the originals once the proof passes, as its own undo step. dryRun decompiles and reports only. A restricted caller\'s actors, tag and folder reach only actors in levels its paths hold. A failed build takes back the rules actor and graph. Refused: NOT_ENOUGH_ACTORS (fewer than 2 found), NAME_TAKEN (name is an actor this action did not make), ASSET_ALREADY_EXISTS (graphPath holds a graph the rules actor does not run), PATH_NOT_PERMITTED, DECOMPILE_FAILED.',
    whenToUse: ['A layout placed by hand (fence posts, columns, chairs round a table, street lamps) should become an editable procedural rule.', 'Finding the regular structure in a set of placed props.'],
    whenNotToUse: ['Growing vegetation from rules (compile_biome).', 'Authoring a PCG graph node by node (add_pcg_node).'],
    inputProps: {
      actors: { type: 'array', items: { type: 'string' }, description: 'Labels (or names) of static mesh actors to decompile.' },
      tag: { type: 'string', description: 'Every static mesh actor with this tag.' },
      folder: { type: 'string', description: 'Every static mesh actor in this outliner folder or below it.' },
      name: { type: 'string', description: 'The rules\' actor (default Decompiled); one this action made under that name is reused, any other actor of the name refused.' },
      graphPath: { type: 'string', description: 'The PCG graph written (default /Game/PCG/<name>_Rules); a graph there is rewritten only when it is the one the rules actor runs, else refused.' },
      positionToleranceCm: { type: 'number', minimum: 0, description: 'How far a rule point may lie from its placed actor (default 0.5).' },
      angleToleranceDeg: { type: 'number', minimum: 0, description: 'How far a rule turn may differ (default 0.1).' },
      scaleTolerance: { type: 'number', minimum: 0, description: 'How far a rule scale may differ (default 0.001).' },
      replace: { type: 'boolean', description: 'Remove the originals once the proof passes (default false).' },
      save: { type: 'boolean', description: 'Save the graph asset (default true).' },
      dryRun: { type: 'boolean', description: 'Decompile and report, building nothing (default false).' },
    },
    // replace deletes the hand-placed originals: a call that sends it needs the destructive scope, as a delete does.
    required: [], effect: 'write', policyOverride: { raisedBy: { replace: 'destructive' }, consentRaisedBy: { replace: 'explicit' } }, behavior: { longRunning: true, safeToRetry: false }, costLatency: 'long-running', costResources: 'medium',
    exampleInput: { action: 'decompile_placement', folder: 'Props/Fence', name: 'FenceRules' },
    exampleOutput: { success: true, message: 'Decompiled 24 actor(s) into 3 part(s) in /Game/PCG/FenceRules_Rules; proof: pass.', verdict: 'pass' },
    outputProps: {
      actors: { type: 'number', description: 'Actors read.' },
      program: { type: 'string', description: 'The decompiled program (s-expression).' },
      sizeBefore: { type: 'number', description: 'AST size of the flat placement.' },
      sizeAfter: { type: 'number', description: 'AST size of the program.' },
      parts: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each part: rule (row, grid, ring, points), mesh, instances, its parameters (start, step, rows, perRow, rowStep, centre, radius, startDeg, stepDeg), turn, rotation, scale, and why for points.' },
      instancesByRule: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Instances per rule kind.' },
      graphPath: { type: 'string', description: 'The PCG graph written.' },
      actorName: { type: 'string', description: 'The rules\' actor.' },
      verdict: { type: 'string', enum: ['pass', 'fail', 'not_run'], description: 'Whether the regrown instances match the placed ones.' },
      proof: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'placed, spawned, maxPositionErrorCm, maxAngleErrorDeg, maxScaleError, countsDifferFor, and worst: the instance farthest from its nearest in the other set (mesh, side placed or spawned, at, nearestOther).' },
      replaced: { type: 'number', description: 'Originals removed (replace).' },
      ms: { type: 'number', description: 'Milliseconds the call took.' },
    },
  }),
];
