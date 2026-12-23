// The e-graph Blueprint simplifier: equality saturation over a Blueprint graph's pure math (KismetMathLibrary
// semantics), the graph with the fewest pure calls extracted and written back as graph IR edits, checked on a
// compiled copy and, for function graphs with plain parameters, by calling the function before and after.

import type { CapabilityBehaviorSource } from '../../../model.js';
import type { RecordSpec } from '../builder.js';
import { arr, arrObj, bool, ex, HIGH, r, str, WRITE_POLICY } from '../builder.js';
import { schema } from '../../shared/record-presets.js';

const LONG_WRITE: CapabilityBehaviorSource = { effect: 'write', idempotency: 'idempotent', longRunning: true, safeToRetry: true };

export const BLUEPRINT_EGRAPH_RECORDS: readonly RecordSpec[] = [
  r('simplify_blueprint_graph', 'asset', 'Simplify the pure math of a Blueprint\'s graphs by equality saturation: KismetMathLibrary calls (double, int and bool arithmetic, comparisons, min, max, clamp, lerp, select) are modelled with the VM\'s own semantics (a divide by zero is 0, int32 wraps), every equivalent form the rules find is kept in an e-graph, and the graph with the fewest pure calls is extracted, so duplicated pure nodes are shared and identities such as x*1 removed. Variable reads and other deterministic pure nodes are merged when equal; random and impure nodes never are. Each rewrite is applied to a transient copy, which must compile; a function graph whose parameters are double, float, int or bool values and whose nodes are all pure (besides its entry, result and reroutes) is also called before and after on the same inputs, on two transient copies so the asset\'s own defaults are never touched, and kept only when every output agrees. A dry run unless apply is true.',
    schema({
      assetPath: str('Canonical /Game path of a Blueprint.'),
      graphs: arr('Graph names to simplify (default: every graph).'),
      graph: str('Or one graph name.'),
      apply: bool('Make the accepted rewrites on the asset (default false: report only).'),
      save: bool('Save the asset after applying (default false).'),
      fastMath: bool('On function graphs the run check covers, also use rules exact in real arithmetic but not bit for bit in doubles: reassociation, distribution, x+0, x*0, x-x, lerp of equal ends, x/c as x*(1/c) (default true; checked to 1e-9 relative). Other graphs get only rules exact for every value, infinities and NaN included.'),
      samples: { type: 'number', minimum: 8, maximum: 4096, description: 'Calls per function in the run check (default 64): edge values first (0, -0, 1, -1, huge, tiny, and with exact rules infinities and NaN), then seeded random ones.' },
      extraction: { type: 'string', enum: ['exact_dag', 'greedy_dag', 'tree'], description: 'exact_dag (default): fewest pure calls with shared nodes paid once, proven by an answer-set solver within extractSeconds; greedy_dag: the same measure, greedy; tree: egg\'s tree-cost extraction.' },
      extractSeconds: { type: 'number', minimum: 0.1, maximum: 120, description: 'Budget for exact extraction (default 5 s).' },
      maxIterations: { type: 'number', minimum: 1, maximum: 200, description: 'Saturation rounds at most (default 16).' },
      maxNodes: { type: 'number', minimum: 100, maximum: 2000000, description: 'Stop saturating past this many e-nodes (default 20000).' },
      maxSeconds: { type: 'number', minimum: 0.1, maximum: 300, description: 'Stop saturating after this long (default 4 s).' },
    }, ['assetPath']),
    schema({
      success: bool('Operation succeeded.'),
      improves: bool('At least one graph has an accepted rewrite.'),
      applied: bool('The accepted rewrites were made on the asset.'),
      saved: bool('The asset was saved.'),
      graphs: arrObj('Per graph: graph, pureNodesModelled, mathNodes, opaqueNodes, fastMath, saturation {stop, iterations, eNodes, analysisConflicts, rules}, pureCallsBefore, pureCallsAfter, provenOptimal, optimalWithin (how far below pureCallsAfter the optimum can lie, the solver costing in integers), nodesKept, nodesAdded, nodesRemoved, ops (apply_graph_ir form), runCheck {samples, mismatches, tolerance}, accepted, verdict.'),
    }, ['success']),
    LONG_WRITE, { ...WRITE_POLICY, consentRaisedBy: { apply: 'explicit' } }, HIGH,
    { topics: ['simplify blueprint', 'blueprint cleanup', 'duplicate pure nodes', 'blueprint math', 'e-graph', 'equality saturation'],
      whenToUse: ['A Blueprint graph repeats pure math or variable reads, or has identities (multiply by one, add zero) that cost VM calls each time an impure node reads them.'],
      whenNotToUse: ['Nodes should be laid out or wired by hand (use asset.apply_graph_ir).', 'A material graph should be simplified (use asset.simplify_material_graph).'],
      examples: [ex('Simplify a Blueprint\'s functions and keep what the run check accepts', { assetPath: '/Game/Blueprints/BP_Mover', apply: true }, {
        success: true, improves: true, applied: true,
        graphs: [{ graph: 'ComputeSpeed', pureCallsBefore: 9, pureCallsAfter: 6, nodesRemoved: 3, accepted: true, verdict: '9 -> 6 pure calls, same outputs on 64 runs' }],
      })] }
  ),
];
