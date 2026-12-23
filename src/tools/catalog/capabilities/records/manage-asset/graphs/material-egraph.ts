// The e-graph material simplifier: equality saturation over a material's graph IR, the cheapest equivalent graph
// extracted under measured shader costs, checked on a compiled twin before it touches the asset; the per-operator
// cost calibration it uses; and the search for materials (and static switches) that compute the same thing.

import type { CapabilityBehaviorSource } from '../../../model.js';
import type { RecordSpec } from '../builder.js';
import { arr, arrObj, bool, ex, HIGH, num, READ_POLICY, r, refObj, str, WRITE_POLICY } from '../builder.js';
import { schema } from '../../shared/record-presets.js';

const LONG_WRITE: CapabilityBehaviorSource = { effect: 'write', idempotency: 'idempotent', longRunning: true, safeToRetry: true };
// Each apply makes new assets (a parent and instances under fresh names): a retry makes another set.
const LONG_CREATE: CapabilityBehaviorSource = { effect: 'write', idempotency: 'non-idempotent', longRunning: true, safeToRetry: false };
const LONG_READ: CapabilityBehaviorSource = { effect: 'read', idempotency: 'idempotent', longRunning: true, safeToRetry: true };

const LIMITS = {
  maxIterations: { type: 'number', minimum: 1, maximum: 200, description: 'Saturation rounds at most (default 16; 12 for find_equivalent_materials).' },
  maxNodes: { type: 'number', minimum: 100, maximum: 2000000, description: 'Stop saturating past this many e-nodes (default 20000; 200000 for find_equivalent_materials).' },
  maxSeconds: { type: 'number', minimum: 0.1, maximum: 300, description: 'Stop saturating after this long (default 4 s; 20 s for find_equivalent_materials).' },
};


export const MATERIAL_EGRAPH_RECORDS: readonly RecordSpec[] = [
  r('simplify_material_graph', 'asset', 'Simplify a Material or Material Function\'s graph by equality saturation: every equivalent form the material rules find is kept in an e-graph, and the cheapest graph under the measured per-operator shader costs is extracted and written back as graph edits. The rewrite is first applied to a transient copy and both are compiled: it is kept only when the copy compiles with no more pixel or vertex shader instructions and no more texture samples. A Material Function has no shader of its own, so its rewrite is judged by the cost model and applied only with measure false. A dry run unless apply is true.',
    schema({
      assetPath: str('Canonical /Game path of a Material or Material Function.'),
      apply: bool('Make the change on the asset when it measures no worse (default false: report only).'),
      save: bool('Save the asset after applying (default false).'),
      measure: bool('Compile the original and the rewritten copy and accept only on the measured counts (default true). Off, the cost model alone decides. A Material Function compiles only inside a material, so it is never measured: applying to one needs measure false.'),
      fastMath: bool('Also use rules exact in real arithmetic but not bit for bit in floats: x*0=0, x-x=0, x/c=x*(1/c), a lerp of equal ends or by 0 or 1, sqrt(x*x)=|x|, reassociation, distribution, lerp expansion, powers 2 to 4 as products and 0.5 as a square root (default true). Large-world positions are never reassociated.'),
      interpolate: bool('Move per-pixel math that interpolates exactly (affine in texture coordinates or vertex colour, with constant, parameter or time coefficients: panners, rotators, UV tiling) to the vertex shader through Vertex Interpolators, which no shader compiler does itself; surface materials only, never what world position offset reads (default true).'),
      keepParameters: bool('Keep parameter expressions that no longer feed anything, so material instances keep their overrides (default true). Static switch parameters that select nothing are removed either way.'),
      extraction: { type: 'string', enum: ['exact_dag', 'greedy_dag', 'tree'], description: 'exact_dag (default): the cheapest graph with shared subexpressions paid once, proven by an answer-set solver within extractSeconds; greedy_dag: the same measure, greedy; tree: egg\'s tree-cost extraction.' },
      extractSeconds: { type: 'number', minimum: 0.1, maximum: 120, description: 'Budget for exact extraction (default 5 s); past it the best graph found is used and provenOptimal is false.' },
      ...LIMITS,
    }, ['assetPath']),
    schema({
      success: bool('Operation succeeded.'),
      improves: bool('The rewrite measured no worse and is smaller or cheaper.'),
      verdict: str('Why it was or was not accepted, with the measured counts.'),
      applied: bool('The change was made on the asset.'),
      saved: bool('The asset was saved.'),
      expressionsModelled: num('Expressions the outputs depend on (what the e-graph read).'),
      mathExpressions: num('Of those, modelled as math.'),
      opaqueExpressions: num('Of those, kept as they are (texture samples, parameters, function calls, scene inputs); their inputs are still simplified.'),
      saturation: refObj('stop (saturated, iteration_limit, node_limit, time_limit), iterations, eNodes, eClasses, seconds, analysisConflicts, rules [{rule, unions}].'),
      extraction: refObj('mode, modelCostBefore, modelCostAfter (pixel-shader instructions by the cost model, shared subexpressions paid once), modelCostAsCompiled (the graph as the shader compiler would simplify it itself: the baseline), predictedPixelGain (modelCostAsCompiled less modelCostAfter, plus what vertex interpolation moves off the pixel shader), provenOptimal, optimalWithin (how far below modelCostAfter the optimum can lie, the solver costing in integers), seconds, costModel (measured or default), note.'),
      outputs: arrObj('Each wired material output: before and after, as e-graph terms.'),
      expressionsKept: num('Expressions the new graph keeps.'),
      expressionsAdded: num('Expressions it adds.'),
      expressionsRemoved: num('Expressions it removes.'),
      interpolated: refObj('values (computed per vertex through a Vertex Interpolator), components (interpolated floats used), modelPixelSaving (pixel cost moved off the pixel shader by the cost model), considered (each affine value weighed: operator, width, saving).'),
      ops: arrObj('The graph IR edits (apply_graph_ir form).'),
      shader: refObj('platform, before and after, each compiled for this editor\'s shader platform: compiled, pixelInstructions, vertexInstructions, samplers, pixelTextureSamples, vertexTextureSamples, and errors when it did not compile.'),
    }, ['success']),
    LONG_WRITE, { ...WRITE_POLICY, consentRaisedBy: { apply: 'explicit' } }, HIGH,
    { topics: ['simplify material', 'optimize material', 'material instructions', 'shader cost', 'e-graph', 'equality saturation', 'material graph cleanup'],
      whenToUse: ['A material\'s shader should cost fewer instructions or texture samples with the same output.', 'Redundant math in a material graph (multiplying by one, a lerp of equal inputs, a power that is a square) should be found and removed.'],
      whenNotToUse: ['Only the instruction counts are wanted (use asset.audit_materials).', 'A material instance\'s parameters are tuned (use asset.set_material_parameter).'],
      examples: [ex('Simplify a material and keep it when the compiler agrees', { assetPath: '/Game/Materials/M_Rock', apply: true }, {
        success: true, improves: true, applied: true, verdict: 'pixel shader 212 -> 198 instructions, vertex 160 -> 160, texture samples 3 -> 2',
        expressionsKept: 14, expressionsAdded: 2, expressionsRemoved: 7,
        saturation: { stop: 'saturated', iterations: 6, eNodes: 412, eClasses: 151, rules: [{ rule: 'lerp-same', unions: 1 }, { rule: 'mul-0', unions: 1 }] },
        extraction: { mode: 'exact_dag', modelCostBefore: 31.2, modelCostAfter: 24.1, provenOptimal: true },
      })] }
  ),

  r('calibrate_material_costs', 'asset', 'Measure what each material math operator costs in pixel-shader instructions on this editor\'s shader platform, by compiling chains of it over per-pixel values, and save the table simplify_material_graph extracts by. Also measures the same chain over parameters, which the translator moves to the CPU (preshader).',
    schema({ steps: { type: 'number', minimum: 2, maximum: 32, description: 'Chain length per operator (default 8).' } }),
    schema({
      success: bool('Operation succeeded.'),
      platform: str('The shader format measured.'),
      baselinePixelInstructions: num('Pixel-shader instructions of the material with no chain.'),
      ops: refObj('Operator -> pixel-shader instructions per use.'),
      uniformMulPerStep: num('Instructions per multiply over parameters only (near 0: the preshader computes it).'),
      saved: bool('The table was saved.'),
      file: str('Where it was saved (Saved/EngineWire/material-op-costs.json).'),
      seconds: num('Time taken.'),
    }, ['success']),
    LONG_WRITE, WRITE_POLICY, HIGH,
    { topics: ['material cost model', 'shader instruction cost', 'calibrate'],
      whenToUse: ['simplify_material_graph should price operators by what this engine\'s shader compiler emits rather than the defaults.'],
      whenNotToUse: ['A material\'s own instruction count is wanted (use asset.audit_materials).'],
      examples: [ex('Calibrate the cost model', {}, { success: true, platform: 'SF_VULKAN_SM5', baselinePixelInstructions: 380, ops: { Mul: 1, Div: 1, Lerp: 1, PPow: 5 }, uniformMulPerStep: 0, saved: true })] }
  ),

  r('find_equivalent_materials', 'asset', 'Find materials that compute the same thing, and static switches that select nothing, for fewer shader maps and pipeline states to compile and precache. Every material is lowered into one e-graph and saturated under the material rules: materials whose outputs land in the same classes with the same shader settings are identical; with parameter defaults left out, they are one parent with material instances. A static switch whose two branches are one class only multiplies permutations.',
    schema({
      assetPaths: arr('Materials to compare.'),
      folder: str('Or every Material under this /Game folder.'),
      recursive: bool('Include subfolders of folder (default true).'),
      limit: { type: 'number', minimum: 1, maximum: 2000, description: 'Most materials read from folder (default 200).' },
      ...LIMITS,
    }, [], ['assetPaths', 'folder']),
    schema({
      success: bool('Operation succeeded.'),
      materialsRead: num('Materials lowered into the e-graph.'),
      truncated: bool('The folder held more materials than limit; materialsNotRead says how many were left out.'),
      materialsNotRead: num('Materials in the folder past limit, not read.'),
      skipped: arr('Materials that could not be read, with why.'),
      identical: arrObj('Groups of materials that compute the same values with the same settings: {materials, shaderMapsSaved}.'),
      sameExceptParameterDefaults: arrObj('Groups equal once parameter defaults are left out: one parent and material instances would do.'),
      shaderMapsSavedByMerging: num('Shader maps the identical groups would save.'),
      shaderMapsSavedAsInstances: num('Shader maps saved by turning the second-tier groups into instances.'),
      staticSwitches: num('Static switch parameters read.'),
      redundantStaticSwitches: arrObj('Static switches whose two branches are equal: {material, expression, parameter, because (the rules that proved it)}.'),
      saturation: refObj('stop, eNodes, eClasses, seconds.'),
    }, ['success']),
    LONG_READ, READ_POLICY, HIGH,
    { topics: ['duplicate materials', 'shader permutations', 'pso precaching', 'static switch', 'material equivalence'],
      whenToUse: ['Shader compile or PSO precache counts should drop by merging materials or removing switches that do nothing.'],
      whenNotToUse: ['One material should be simplified (use asset.simplify_material_graph).'],
      examples: [ex('Compare a folder of materials', { folder: '/Game/Materials' }, {
        success: true, materialsRead: 24, identical: [{ materials: ['/Game/Materials/M_Rock.M_Rock', '/Game/Materials/M_Rock_Copy.M_Rock_Copy'], shaderMapsSaved: 1 }],
        sameExceptParameterDefaults: [], staticSwitches: 3, redundantStaticSwitches: [{ material: '/Game/Materials/M_Wall.M_Wall', parameter: 'UseDetail', because: ['mul-1'] }],
      })] }
  ),
  r('share_material_parents', 'asset', 'Turn materials that compute the same thing up to their constants into one parent material with a material instance each, so they compile one shader map and one set of pipeline states instead of one per material. The first material of each group is lowered as a pattern whose constants are sites and e-matched against the others in one e-graph saturated under the material rules, so a material written another way still matches; the match is the proof that each member equals the parent with its own values. Constants that differ become scalar or vector parameters of the parent; parameters the materials already have are matched by name, and static parameters must agree (an instance that sets one compiles a permutation of its own). Dry run by default; apply makes the parent (a copy of the first member) and an instance per member beside it, leaves the originals in place, and measures shader maps, shaders and instructions.',
    schema({
      assetPaths: arr('Materials to group.'),
      folder: str('Or every Material under this /Game folder.'),
      recursive: bool('Include subfolders of folder (default true).'),
      limit: { type: 'number', minimum: 1, maximum: 2000, description: 'Most materials read from folder (default 200).' },
      apply: bool('Make each group\'s parent and instances (default false: report the groups only).'),
      destination: str('Folder for the parents and instances (default the first member\'s folder under /Game, else /Game/SharedMaterials).'),
      measure: bool('With apply, compile and measure shader maps, shaders and instructions before and after (default true with apply).'),
      save: bool('Save the parents and instances made (default false).'),
      explain: bool('Also say why each material left out of a group did not join it (default false).'),
      ...LIMITS,
    }, [], ['assetPaths', 'folder']),
    schema({
      success: bool('Operation succeeded.'),
      materialsRead: num('Materials lowered into the e-graph.'),
      truncated: bool('The folder held more materials than limit; materialsNotRead says how many were left out.'),
      materialsNotRead: num('Materials in the folder past limit, not read.'),
      skipped: arr('Materials that could not be read, with why.'),
      groups: arrObj('Each group: {materials, shaderMapsSaved, newParameters [{name, type, replaces, values by material}], sitesMatched, and with apply parent, instances [{instance, replaces, sets, ownShaderPermutation}], instancesShareParentShaders, measured {before, parent, shadersBefore, shadersAfter}}.'),
      materialsGrouped: num('Materials in some group.'),
      shaderMapsSaved: num('Shader maps fewer once every group is a parent with instances.'),
      shaderMapsBefore: num('With apply: shader maps the grouped materials compile.'),
      shaderMapsAfter: num('With apply: shader maps the parents (and any instance with a permutation of its own) compile.'),
      shadersBefore: num('With measure: shaders in the grouped materials\' shader maps on this platform.'),
      shadersAfter: num('With measure: shaders in the parents\' shader maps.'),
      changedAssets: arr('Assets made.'),
      matchSteps: num('Pattern-to-class steps e-matching took.'),
      unmatched: arr('With explain: each material compared and not grouped, and why (the shader setting that differs, or the output that computes something else).'),
      saturation: refObj('stop, eNodes, seconds.'),
      seconds: num('Time taken.'),
    }, ['success']),
    LONG_CREATE, { ...WRITE_POLICY, consentRaisedBy: { apply: 'explicit' } }, HIGH,
    { topics: ['material instances', 'shared parent', 'shader maps', 'pso precaching', 'master material', 'consolidate materials'],
      whenToUse: ['Many materials differ only in constants or parameter defaults and should become instances of one parent to cut shader compiles and PSOs.'],
      whenNotToUse: ['Materials are exact duplicates or a static switch does nothing (use asset.find_equivalent_materials).', 'One material should be made cheaper (use asset.simplify_material_graph).'],
      examples: [ex('Group a folder of tinted materials', { folder: '/Game/Props', apply: true }, {
        success: true, materialsRead: 9, materialsGrouped: 6, shaderMapsSaved: 5, shaderMapsBefore: 6, shaderMapsAfter: 1, shadersBefore: 1260, shadersAfter: 210,
        groups: [{ materials: ['/Game/Props/M_Crate_Blue.M_Crate_Blue', '/Game/Props/M_Crate_Red.M_Crate_Red'], shaderMapsSaved: 1, parent: '/Game/Props/M_Crate_Blue_Parent.M_Crate_Blue_Parent', instancesShareParentShaders: true }],
      })] }
  ),
  r('suggest_material_functions', 'asset', 'Find the subgraphs a set of materials repeats, as candidate Material Functions (babble library learning). A function holds at least one constant, swizzle or named input of its own. Every material is lowered into one e-graph and saturated under the material rules, so a subgraph written two ways is one candidate; pairs of e-classes are anti-unified into patterns, and beam extraction keeps the patterns that make the whole set smallest with each function body counted once. Read only: functions are reported with their bodies, inputs, uses and the materials that use them.',
    schema({
      assetPaths: arr('Materials to read.'),
      folder: str('Or every Material under this /Game folder.'),
      recursive: bool('Include subfolders of folder (default true).'),
      limit: { type: 'number', minimum: 1, maximum: 2000, description: 'Most materials read from folder (default 200).' },
      minUses: { type: 'number', minimum: 2, maximum: 1000, description: 'Fewest places a function must replace (default 2).' },
      maxInputs: { type: 'number', minimum: 1, maximum: 8, description: 'Most inputs a function takes (default 4).' },
      maxFunctions: { type: 'number', minimum: 1, maximum: 32, description: 'Most functions in the answer (default 12).' },
      ...LIMITS,
    }, [], ['assetPaths', 'folder']),
    schema({
      success: bool('Operation succeeded.'),
      materialsRead: num('Materials lowered into the e-graph.'),
      truncated: bool('The folder held more materials than limit; materialsNotRead says how many were left out.'),
      materialsNotRead: num('Materials in the folder past limit, not read.'),
      skipped: arr('Materials that could not be read, with why.'),
      functions: arrObj('Each function: {function, body (an e-graph term over ?x0.. inputs), inputs, uses, bodyNodes, nodesSaved, materials}.'),
      nodesBefore: num('Nodes of the set as it is, as trees (a shared node counted at each use): the measure functions are chosen by.'),
      nodesAfter: num('The same with the functions used, each body counted once.'),
      graphNodesBefore: num('Nodes of the set as graphs (each distinct node once).'),
      graphNodesAfter: num('The same with the functions used, each body counted once.'),
      pairsAntiUnified: num('E-class pairs anti-unified.'),
      candidates: num('Patterns that went on to beam extraction.'),
      seconds: num('Time learning took.'),
      phaseSeconds: refObj('antiUnify, match (e-matching the candidates, simplifying their bodies, adding the applications), beam (beam extraction).'),
      saturation: refObj('stop, eNodes, eClasses, seconds.'),
    }, ['success']),
    LONG_READ, READ_POLICY, HIGH,
    { topics: ['material functions', 'library learning', 'repeated subgraphs', 'anti-unification', 'babble'],
      whenToUse: ['Materials repeat the same math and it should become a shared Material Function.'],
      whenNotToUse: ['One material should be made cheaper (use asset.simplify_material_graph).', 'Whole materials are duplicates (use asset.find_equivalent_materials).'],
      examples: [ex('Repeated math across a folder', { folder: '/Game/Materials' }, {
        success: true, materialsRead: 12, functions: [{ function: 'Lib:0', body: '(Mul (Add ?x0 0.5) 2)', inputs: 1, uses: 6, bodyNodes: 4, nodesSaved: 14, materials: ['/Game/Materials/M_Rock.M_Rock'] }],
        nodesBefore: 410, nodesAfter: 371,
      })] }
  ),
];
