/**
 * The project's budget manifest (enginewire.manifest.json beside the .uproject): read, written, and the loaded level
 * audited against it. The plugin's Foundation/Budget holds the grammar; Domains/Performance/Manifest the handlers.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const PT = 'system_control';
const DOM = 'performance';
const FAM = 'performance';
const BOUNDARY_ROW = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const ALL_STATES = ['edit', 'pie', 'simulate'] as const;

export const PLATFORM = {
  type: 'string',
  maxLength: 64,
  description: 'Which platform\'s budgets apply: its own overrides over the base budgets. Left out, the manifest\'s defaultPlatform, else the base budgets. One the manifest does not list refuses PLATFORM_NOT_IN_MANIFEST.',
} as const;

/** The budgets a manifest holds, one line each, for the descriptions that list them. */
const BUDGET_FIELDS =
  'frameTimeMs (1-1000: the longest a frame may take on its busiest thread, game, render, RHI or GPU), ' +
  'textureMemoryMB (1-1048576: what the loaded level\'s textures may take at every mip), ' +
  'texelsPerMetre (1-1000000: the texel density every material slot aims at), ' +
  'texelTolerance (1.1-100: how many times over or under it a slot may be), ' +
  'maxTextureSize (whole pixels, 1-16384: a texture\'s largest side), ' +
  'maxTrianglesPerMesh (whole, 1 or more: first-LOD triangles of a mesh Nanite does not draw), ' +
  'maxShadowCastingLights (whole, 0-10000: movable and stationary lights casting dynamic shadows), ' +
  'meshMemoryMB (1-1048576: what the loaded level\'s static and skeletal meshes may take), ' +
  'audioMemoryMB (1-1048576: what the sounds on its audio components may take), ' +
  'assetMemoryMB (1-1048576: its textures, meshes and sounds together), ' +
  'maxDrawCalls (whole, 1-10000000: mesh draw calls before culling), ' +
  'maxTrianglesPerView (whole, 1 or more: triangles one view draws at the LODs it picks, after frustum culling), ' +
  'maxDrawCallsPerView (whole, 1-10000000: mesh draw calls one view makes, after frustum culling), ' +
  'allowNanite (true or false: whether the platform draws Nanite), ' +
  'allowLumen (true or false: whether it renders Lumen global illumination and reflections), ' +
  'allowVirtualShadowMaps (true or false: whether it renders virtual shadow maps), ' +
  'maxFoliageCullDistanceCm (100-10000000: the farthest a foliage type in use may draw; one never culled is over) and ' +
  'maxFoliageInstances (whole, 0 or more: foliage instances the loaded level may hold)';

const DEFAULTS =
  'A budget the manifest leaves out falls back to the engine\'s own figure: frameTimeMs to the project\'s fixed frame rate or 60 frames a second, ' +
  'textureMemoryMB to r.Streaming.PoolSize, texelTolerance to 4; the others are then not budgeted.';

const BUDGETS_OUT = {
  ...BOUNDARY_ROW,
  description: 'The budgets that apply, by name: {value, source (manifest: the base budgets, platform: the platform\'s own, default: the engine\'s), from (which engine figure a default is)}. A budget nobody sets is absent.',
} as const;

const MANIFEST_OUT = {
  path: { type: 'string', description: 'The manifest file, absolute: enginewire.manifest.json in the project folder.' },
  exists: { type: 'boolean', description: 'Whether the file exists; without it every budget is a default.' },
  valid: { type: 'boolean', description: 'Whether it reads as a manifest. False: errors says why, and the audits refuse BUDGET_MANIFEST_INVALID until it is fixed.' },
  errors: { type: 'array', items: { type: 'string' }, description: 'Each problem as where: what (budgets.frameTime: not a budget), when valid is false.' },
  platforms: { type: 'array', items: { type: 'string' }, description: 'The platforms the manifest lists, by name.' },
  defaultPlatform: { type: 'string', description: 'The platform used when a call names none, when the manifest sets one.' },
  platform: { type: 'string', description: 'The platform the budgets were resolved for, when one applied.' },
  budgets: BUDGETS_OUT,
  manifest: { ...BOUNDARY_ROW, description: 'The file\'s content as read: version, defaultPlatform, budgets, platforms.' },
} as const;

export const BUDGET_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: PT,
    action: 'get_budgets',
    domain: DOM,
    family: FAM,
    editorStates: ALL_STATES,
    topics: ['project budgets', 'budget manifest', 'performance budget', 'what are the budgets', 'platform budgets'],
    summary: `Read the project's budget manifest (enginewire.manifest.json beside the .uproject) and the budgets that apply for a platform, each with where it came from. The manifest holds base budgets and per-platform overrides: ${BUDGET_FIELDS}. ${DEFAULTS} The file is read fresh on every call, so an edit applies at once; one that does not read answers valid false with its errors. Read only.`,
    whenToUse: [
      'Finding what frame time, texture memory, texel density or platform caps the project holds itself to before building or optimizing a level.',
      'Checking a hand-edited manifest reads, and which budgets come from it and which are engine defaults.',
    ],
    whenNotToUse: [
      'Judging the level against the budgets: use audit_budgets.',
      'Changing a budget: use set_budgets.',
    ],
    inputProps: { platform: PLATFORM },
    required: [],
    outputProps: MANIFEST_OUT,
    outputRequired: ['path', 'exists', 'valid'],
    effect: 'read',
    dispatchAction: 'get_budgets',
    exampleInput: { action: 'get_budgets', platform: 'Mobile' },
    exampleOutput: {
      success: true, message: '6 budget(s) for Mobile: 4 from the manifest, 2 engine default(s).',
      path: 'C:/Projects/MyGame/enginewire.manifest.json', exists: true, valid: true, platforms: ['Desktop', 'Mobile'], platform: 'Mobile',
      budgets: { frameTimeMs: { value: 33.3, source: 'platform' }, textureMemoryMB: { value: 1000, source: 'default', from: 'r.Streaming.PoolSize' } },
    },
  }),
  buildCoreRecord({
    parentTool: PT,
    action: 'set_budgets',
    domain: DOM,
    family: FAM,
    editorStates: ALL_STATES,
    topics: ['set budgets', 'set a performance budget', 'set the frame time budget', 'budget manifest', 'platform caps', 'texture size cap'],
    summary: `Write budgets into the project's budget manifest (enginewire.manifest.json beside the .uproject), creating it when missing and removing it when it is left setting nothing: budgets merges into the base budgets, or with platform into that platform's overrides; a budget set to null is removed. The budgets are ${BUDGET_FIELDS}. defaultPlatform sets the platform calls use when they name none (empty clears it); removePlatform with platform removes that platform. The whole manifest is checked before it is written (in one move, never half written) and nothing is written on a refusal: INVALID_ARGUMENT names each bad budget, BUDGET_MANIFEST_INVALID leaves a file that does not read as it is unless replace is true (start from an empty manifest). The reply is get_budgets' for the platform, with changed. A file, not an asset: no undo step.`,
    whenToUse: [
      'Setting the frame time, texture memory, texel density or platform caps the project\'s audits judge against.',
      'Adding a platform (Mobile, Switch) with tighter caps than the base budgets.',
    ],
    whenNotToUse: [
      'Changing an engine setting (frame rate cap, texture pool, scalability): use set_frame_rate_limit, configure_texture_streaming or set_scalability.',
    ],
    inputProps: {
      budgets: {
        type: 'object',
        additionalProperties: { type: ['number', 'boolean', 'null'] },
        description: `Budgets to set, by name, or null to remove one: ${BUDGET_FIELDS}. Any other name refuses INVALID_ARGUMENT.`,
      },
      platform: { type: 'string', maxLength: 64, description: 'The platform whose overrides budgets go into (1-64 letters, digits, spaces, _ or -), added when new; left out, the base budgets. With removePlatform, the one to remove.' },
      defaultPlatform: { type: 'string', maxLength: 64, description: 'The platform calls use when they name none; it must be listed. An empty string clears it.' },
      removePlatform: { type: 'boolean', description: 'Remove platform and its overrides (a defaultPlatform naming it is cleared). Takes no budgets.' },
      replace: { type: 'boolean', description: 'Start from an empty manifest instead of the file (default false): the way to rewrite a file that does not read.' },
    },
    required: [],
    outputProps: {
      ...MANIFEST_OUT,
      changed: { type: 'array', items: { type: 'string' }, description: 'The budgets and keys the call changed.' },
      written: { type: 'boolean', description: 'True: the change was saved: the file written, or removed when the manifest now sets nothing (exists then reads false).' },
    },
    outputRequired: ['path', 'written'],
    effect: 'write',
    dispatchAction: 'set_budgets',
    exampleInput: { action: 'set_budgets', platform: 'Mobile', budgets: { frameTimeMs: 33.3, maxTextureSize: 2048, allowNanite: false } },
    exampleOutput: {
      success: true, message: 'Wrote C:/Projects/MyGame/enginewire.manifest.json. 6 budget(s) for Mobile: 4 from the manifest, 2 engine default(s).',
      path: 'C:/Projects/MyGame/enginewire.manifest.json', exists: true, valid: true, written: true, changed: ['frameTimeMs', 'maxTextureSize', 'allowNanite'],
    },
  }),
  buildCoreRecord({
    parentTool: PT,
    action: 'audit_budgets',
    domain: DOM,
    family: FAM,
    editorStates: ALL_STATES,
    topics: ['audit budgets', 'check the level against the budget', 'over budget', 'platform budget audit', 'texture memory budget', 'triangle budget per mesh', 'mesh memory budget', 'audio memory budget', 'draw call budget', 'lumen on mobile', 'virtual shadow maps budget'],
    summary: 'Judge the loaded level (the game\'s while Play runs) against the project\'s budgets (get_budgets: its budget manifest for platform over the engine defaults), one row per check: frame_time (the busiest thread of the last frame drawn, against frameTimeMs; the GPU only where the RHI times it), texture_memory (every texture the level\'s materials load, as their expressions reference them and their instances override them, at every mip as built for the running platform, against textureMemoryMB, the largest listed; a texture with no built data counts as notBuilt, never as zero), texture_size (the largest side of each, against maxTextureSize, offenders listed), texel_density (each static mesh material slot as audit_materials reckons it, against texelsPerMetre within texelTolerance; without a target against the level\'s median), triangles (first-LOD triangles of each static and skeletal mesh against maxTrianglesPerMesh; Nanite meshes are not counted unless allowNanite is false, when their fallback is what draws), nanite (the Nanite meshes, over when allowNanite is false), shadow_lights (movable and stationary lights casting dynamic shadows against maxShadowCastingLights), mesh_memory and audio_memory (the estimated total resource size of the meshes and of the sounds on audio components the level uses, each asset once as the memreport counts it, largest listed, against meshMemoryMB and audioMemoryMB), asset_memory (textures, meshes and sounds together against assetMemoryMB), draw_calls (mesh sections drawn at the first LOD before culling, plus one per Nanite material, against maxDrawCalls), lumen and virtual_shadow_maps (whether the project renders with them, over when allowLumen or allowVirtualShadowMaps is false). Each row says limit, source, measured and status: within, over, not_budgeted (nothing sets it; measured still says what is there) or not_measured (with why, as a minimized editor, or textures none of which has built data in an editor running without rendering). Loaded actors only. Read only. Refusals: BUDGET_MANIFEST_INVALID (the manifest does not read: nothing is judged against a file it could not read), PLATFORM_NOT_IN_MANIFEST.',
    whenToUse: [
      'Checking a level fits the project\'s budgets before shipping, or for a platform with tighter caps (Mobile, Switch).',
      'Finding which textures, meshes or lights break a platform\'s caps.',
    ],
    whenNotToUse: [
      'Bringing the GPU frame time under budget: use fit_frame_budget, which measures and turns down knobs.',
      'Judging the materials in the view (physically based values): use inspect audit_materials.',
      'A timed capture of many frames: use start_profiling and read_profile.',
    ],
    inputProps: {
      platform: PLATFORM,
      checks: {
        type: 'array',
        items: { type: 'string', enum: ['frame_time', 'texture_memory', 'texture_size', 'texel_density', 'triangles', 'nanite', 'shadow_lights', 'mesh_memory', 'audio_memory', 'asset_memory', 'draw_calls', 'lumen', 'virtual_shadow_maps', 'foliage_cull', 'foliage_instances'] },
        description: 'Which checks to run (default all). Any other name refuses INVALID_ARGUMENT.',
      },
    },
    required: [],
    outputProps: {
      checks: { type: 'array', items: BOUNDARY_ROW, description: 'One row per check, in the order listed: {check, budget (its manifest name), unit, limit, source, from, measured, measuredAs, status (within, over, not_budgeted, not_measured), note} with its evidence: frame_time threads and busiestThread; texture_memory textures, notBuilt and largest; texture_size textures, notBuilt and offenders; triangles offenders; texel_density outliers, tolerance and detail (as audit_materials\' texelDensity); nanite meshes or offenders; shadow_lights lights; mesh_memory and audio_memory assets and largest (asset, sizeMB); asset_memory textureMB, meshMB and audioMB; draw_calls meshDraws and naniteMaterials. Lists hold 20 at most, with moreNotShown.' },
      summary: { ...BOUNDARY_ROW, description: 'How many rows are within, over, not_measured and not_budgeted.' },
      world: { type: 'string', description: 'The level audited.' },
      platform: { type: 'string', description: 'The manifest platform judged against, when one applied.' },
      manifest: { type: 'string', description: 'The manifest file\'s path (it need not exist).' },
    },
    outputRequired: ['checks', 'summary'],
    effect: 'read',
    dispatchAction: 'audit_budgets',
    exampleInput: { action: 'audit_budgets', platform: 'Mobile', checks: ['texture_size', 'triangles', 'nanite'] },
    exampleOutput: {
      success: true, message: '2 of 3 check(s) over budget for Mobile: texture_size, nanite.', platform: 'Mobile',
      checks: [
        { check: 'texture_size', budget: 'maxTextureSize', unit: 'px', limit: 2048, source: 'platform', measured: 4096, status: 'over', offenders: [{ texture: '/Game/T_Rock_4K.T_Rock_4K', width: 4096, height: 4096, sizeMB: 21.33, usedBy: 'Rock_01' }] },
        { check: 'triangles', budget: 'maxTrianglesPerMesh', unit: 'triangles', limit: 50000, source: 'manifest', measured: 12000, status: 'within' },
        { check: 'nanite', budget: 'allowNanite', unit: 'meshes', limit: false, source: 'platform', measured: 3, status: 'over' },
      ],
      summary: { within: 1, over: 2, not_measured: 0, not_budgeted: 0 },
    },
  }),
  buildCoreRecord({
    parentTool: PT,
    action: 'allocate_budgets',
    domain: DOM,
    family: FAM,
    editorStates: ['edit'],
    topics: ['fit texture memory', 'texture budget allocation', 'which textures to shrink', 'lod bias per texture', 'over texture memory budget', 'texture streaming budget', 'fit mesh memory', 'mesh min lod per mesh', 'over asset memory budget'],
    summary: 'Bring the loaded level\'s textures and static meshes within the memory budgets (the manifest\'s textureMemoryMB, meshMemoryMB and assetMemoryMB over both, or ones sent) and the per-view budgets (maxTrianglesPerView, maxDrawCallsPerView, and frameTimeMs through a frameModel) at once, by choosing how many mips each texture drops (its LODBias) and how many LODs each mesh drops (its MinLOD), where the picture loses least. ' +
      'Each 2D texture and each static mesh (not Nanite) is one choice however many components share it. With views (views sent, else the level\'s camera actors and each player start looking four ways at eye height), a use wants what they see: a texture surface, triangle by triangle, wants the texels a metre the pixels of the nearest view whose frustum holds it resolve at its distance (density as the texture streamer reckons it, area from the mesh\'s source triangles); a mesh use wants the LOD the engine draws it at in each view (its bounds\' screen size against the mesh\'s LOD screen sizes), and a coarser one costs the octaves of screen pixels its surface strays from the first LOD there (each LOD\'s measured deviation), so a LOD no view draws costs nothing to drop and a surface no view sees wants nothing. What a view sees is traced: a surface in its frustum but behind a nearer one (complex collision) wants nothing. Each weighs the screen pixels it covers there, so with views loss is in pixels an octave short and meanOctavesLost is per pixel of the picture. Without views (views: [] or none in the level), each texture surface wants texelsPerMetre (else the median) and each mesh surface trianglesPerMetre (else the median). A drop costs the surface\'s area for each halving of linear detail it falls short of what it wants (a mip, or a LOD at a quarter of the triangles), so texture and mesh loss are alike: square metres an octave short. ' +
      'Per view, triangles drawn and draw calls (sections, base pass) count each visible mesh at the coarser of the LOD the view picks and its MinLOD; frame time is frameModel.baseMs plus its per-triangle and per-draw costs (fit them to traces of the level). A Lagrangian dual decomposition prices every budget and picks the drops, with a lower bound on what any pick could lose; a texture costs its bytes at its drop whatever LOD its meshes draw, as the texture streamer wants its mips by each component\'s bounds and every slot\'s UV density, so a coarser LOD frees no texture (a slot only coarser LODs draw loads whole once drawn); the per-asset caps (one maxTextureSize and one maxTrianglesPerMesh for all, the pair that fits with least loss) are priced beside it, so lossCutPercent says what the allocation saves over the caps. Read only unless apply: then the chosen strategy\'s LODBias and MinLOD are set as one undo step. Needs built texture and mesh data (an editor with rendering).',
    whenToUse: ['The level is over its texture, mesh or total asset memory budget and assets must shrink with the least visible loss.', 'Comparing a per-asset allocation with blanket maxTextureSize and maxTrianglesPerMesh caps.'],
    whenNotToUse: ['Only judging the level against the budgets: use audit_budgets.', 'Frame time is over budget: use fit_frame_budget.'],
    inputProps: {
      platform: PLATFORM,
      textureMemoryMB: { type: 'number', minimum: 1, description: 'The texture budget to fit, in MB, instead of the manifest\'s.' },
      meshMemoryMB: { type: 'number', minimum: 1, description: 'The static mesh budget to fit, in MB, instead of the manifest\'s.' },
      assetMemoryMB: { type: 'number', minimum: 1, description: 'The budget over textures and meshes together, in MB, instead of the manifest\'s.' },
      texelsPerMetre: { type: 'number', minimum: 1, description: 'The texel density each surface wants, instead of the manifest\'s.' },
      trianglesPerMetre: { type: 'number', minimum: 0.01, description: 'Without views: the triangles across a metre each mesh surface wants, instead of the median of the level\'s surfaces at their first LOD.' },
      views: { type: 'array', items: { type: ['object', 'string'] }, description: 'Where the level is seen from, instead of its cameras and player starts: each {location: [x, y, z] cm, rotation: [pitch, yaw, roll], fov (degrees, default 90), width, height (pixels, default 1920 by 1080), name}, or "viewport" for the level viewport. [] judges by the density targets instead.' },
      maxTrianglesPerView: { type: 'integer', minimum: 1, description: 'The most triangles each view may draw, instead of the manifest\'s.' },
      maxDrawCallsPerView: { type: 'integer', minimum: 1, description: 'The most mesh draw calls each view may make, instead of the manifest\'s.' },
      frameModel: { type: 'object', description: 'Budget each view\'s frame time (frameTimeMs, the manifest\'s or sent) as baseMs + msPerMillionTriangles per million triangles drawn + msPerThousandDraws per thousand draw calls, fitted to traces of the level.', properties: { baseMs: { type: 'number' }, msPerMillionTriangles: { type: 'number' }, msPerThousandDraws: { type: 'number' } }, additionalProperties: false },
      frameTimeMs: { type: 'number', minimum: 1, description: 'With frameModel: the frame time each view may take, instead of the manifest\'s.' },
      strategy: { type: 'string', enum: ['allocate', 'cap'], description: 'Which plan changes lists and apply sets: allocate (default) or cap, the per-asset caps, for comparison.' },
      apply: { type: 'boolean', description: 'Set the plan\'s LODBias on each texture, MinLOD on each mesh and variant material on each swapped slot (one undo step). Default false: plan only.' },
      measure: { type: 'boolean', description: 'Render each drop instead of modelling it (needs views and an editor with rendering): every view captured as the game shows it at full detail, then with each texture drop (LODBias) and each mesh LOD drop (MinLOD) alone; a drop\'s loss is the squared luminance error it adds over the views\' pixels, less the renderer\'s own noise, and meanOctavesLost reads as the mean squared error per pixel. One capture a frame: textures times their mips plus meshes times their LODs, times the views. Default false.' },
      variants: { type: 'boolean', description: 'With measure (default then true): each slot group (the components drawing one material in the same slot of one mesh) may draw a variant material instead, one the level already draws that the views see and that renders the same way (blend mode, shading model, sidedness): those sampling the most identical images first (copies, as repeated imports leave), then those sharing its base material, then the most seen. Each swap is rendered like a drop. The plan is then an e-graph extraction: a texture several picked materials sample is paid once, one none samples is not paid (the level no longer references it). Refusal without measure: NEEDS_MEASURE.' },
      maxVariants: { type: 'integer', minimum: 1, maximum: 8, description: 'Variant materials offered per slot group (default 3).' },
      limit: { type: 'integer', minimum: 1, maximum: 500, description: 'Rows of changes at most (default 25), largest saving first.' },
    },
    required: [],
    outputProps: {
      budgetMB: { type: 'number', description: 'The texture budget (0: none).' },
      budgetSource: { type: 'string', description: 'manifest, platform, default or request.' },
      meshBudgetMB: { type: 'number', description: 'The mesh budget (0: none).' },
      meshBudgetSource: { type: 'string' },
      assetBudgetMB: { type: 'number', description: 'The budget over both (0: none).' },
      assetBudgetSource: { type: 'string' },
      texelsPerMetre: { type: 'number', description: 'The density each texture surface wants.' },
      texelsPerMetreSource: { type: 'string' },
      trianglesPerMetre: { type: 'number', description: 'The detail each mesh surface wants.' },
      trianglesPerMetreSource: { type: 'string' },
      views: { type: 'array', items: BOUNDARY_ROW, description: 'The views judged: name, location, texelsPerMetreAt1m (what its pixels resolve a metre away).' },
      viewSource: { type: 'string', description: 'request, level (its cameras and player starts) or none (the density targets judged).' },
      sightTraces: { type: 'integer', description: 'Line traces cast to find what each view sees of each surface (complex collision; a surface behind a nearer one wants nothing).' },
      sightHidden: { type: 'integer', description: 'Of them, those something nearer blocked.' },
      loss: { type: 'string', description: 'How losses were judged: density (no views), views (modelled from what they see) or rendered (measure).' },
      measureCaptures: { type: 'integer' },
      measureSeconds: { type: 'number' },
      trianglesPerViewBudget: { type: 'number' },
      drawCallsPerViewBudget: { type: 'number' },
      frameTimeMsBudget: { type: 'number', description: 'The frame time budgeted through the frame model (0: none).' },
      textures: { type: 'integer', description: 'Textures judged (with built data).' },
      meshes: { type: 'integer', description: 'Static meshes judged (built, not Nanite).' },
      notBuilt: { type: 'integer', description: 'Textures without built data, left out.' },
      fullMemoryMB: { type: 'number', description: 'What the textures take at full size.' },
      fullMeshMemoryMB: { type: 'number', description: 'What the meshes take with every LOD.' },
      fixedMeshMemoryMB: { type: 'number', description: 'Skeletal meshes, which the allocation does not change: counted against meshMemoryMB and assetMemoryMB first, as audit_budgets counts them.' },
      fixedSoundMemoryMB: { type: 'number', description: 'Sounds on audio components: counted against assetMemoryMB first.' },
      fitsAlready: { type: 'boolean' },
      smallestFits: { type: 'boolean', description: 'Whether every texture at its smallest and every mesh at its last LOD fits: some plan fits.' },
      viewBudgetsSkipped: { type: 'string', description: 'Set when the manifest\'s per-view budgets were left out because the level has no view (a memory budget was still fitted).' },
      allocation: { ...BOUNDARY_ROW, description: 'The allocation: memoryMB (textures), meshMemoryMB, assetMemoryMB, fits, lostAreaM2 (square metres times the octaves each fell short of its target), lostMipAreaM2 and lostMeshAreaM2 (the textures\' and meshes\' parts), meanOctavesLost (per square metre of the surfaces), texturesReduced, meshesReduced, lowerBoundAreaM2 (no pick loses less), rounds, solver (choice: multiple-choice Lagrangian; egraph: with variants, a Lagrangian e-graph extraction), extractionRounds, slotGroups, variantsOffered, materialsSwapped, swapLoss, lossWithoutVariants (the loss of the multiple-choice plan), swaps (each: mesh, slot, components, seenM2, from, to, swapLoss), renderedJointLoss (with measure: the plan set whole and rendered, since summed drop losses misjudge drops that meet on the same pixels), renderedJointLossWithoutVariants, renderedJointLossWithVariants, pickedBy (with variants and measure, the plan with the lower rendered joint loss is the allocation), lowerBoundNote (why there is no bound), provenOptimal (an exact search over what the bound left open proved no pick within the budgets loses less), budgets (each budget: budget textureMemory, meshMemory, assetMemory (MB), triangles, drawCalls or frameMs, view for a per-view one, limit, used, price: the loss one more unit would save, 0 for one that does not bind).' },
      egraphPlanDeclined: { ...BOUNDARY_ROW, description: 'With variants and measure, when the e-graph plan rendered worse whole than the plan without variants: its rows as allocation, with lowerBoundAreaM2, provenOptimal, lowerBoundNote, materialsSwapped, swapLoss, swaps, renderedJointLoss and changes (as the reply\'s changes).' },
      cap: { ...BOUNDARY_ROW, description: 'The per-asset caps that fit with least loss: maxTextureSize, maxTrianglesPerMesh, renderedJointLoss (with measure), and the same rows as allocation.' },
      lossCutPercent: { type: 'number', description: 'How much less the allocation loses than the caps, in percent of the caps\' loss.' },
      strategy: { type: 'string' },
      changes: { type: 'array', items: BOUNDARY_ROW, description: 'Per asset the plan changes, largest saving first. A texture: texture, side, lodBiasFrom, lodBias, newSide, memoryMB, savedMB, lostMipAreaM2, uses. A mesh: mesh, lods, minLodFrom, minLod, triangles, newTriangles, memoryMB, savedMB, lostAreaM2, uses. A texture no picked material samples: unreferenced true, savedMB its whole size.' },
      applied: { type: 'boolean' },
      texturesChanged: { type: 'integer' },
      meshesChanged: { type: 'integer' },
      slotsChanged: { type: 'integer', description: 'Component slots apply gave a variant material.' },
    },
    outputRequired: ['budgetMB', 'textures', 'fullMemoryMB', 'allocation', 'cap'],
    effect: 'write', behavior: { longRunning: true },
    costLatency: 'long-running',
    costResources: 'high',
    dispatchAction: 'allocate_budgets',
    exampleInput: { action: 'allocate_budgets', textureMemoryMB: 256, meshMemoryMB: 96, assetMemoryMB: 320, views: [] },
    exampleOutput: {
      success: true, message: '540.2 MB of textures and meshes into the budgets: the allocation leaves the surfaces 0.034 octaves short of the detail they want on average, the per-asset caps (1024 px, 20000 triangles) 0.398.',
      budgetMB: 256, budgetSource: 'request', meshBudgetMB: 96, meshBudgetSource: 'request', assetBudgetMB: 320, assetBudgetSource: 'request',
      views: [], viewSource: 'none', texelsPerMetre: 512, texelsPerMetreSource: 'manifest or request', trianglesPerMetre: 41.5, trianglesPerMetreSource: "median of the level's surfaces",
      textures: 96, meshes: 58, notBuilt: 0, fullMemoryMB: 412.6, fullMeshMemoryMB: 127.6, fitsAlready: false,
      allocation: { memoryMB: 231.4, meshMemoryMB: 88.1, assetMemoryMB: 319.5, fits: true, lostAreaM2: 6.2, lostMipAreaM2: 3.9, lostMeshAreaM2: 2.3, meanOctavesLost: 0.034, texturesReduced: 33, meshesReduced: 12, lowerBoundAreaM2: 6.2, rounds: 61, provenOptimal: true, budgets: [{ budget: 'textureMemory', limit: 256, used: 231.4, price: 0 }, { budget: 'meshMemory', limit: 96, used: 88.1, price: 0 }, { budget: 'assetMemory', limit: 320, used: 319.5, price: 0.0412 }] },
      cap: { maxTextureSize: 1024, maxTrianglesPerMesh: 20000, memoryMB: 201.2, meshMemoryMB: 80.3, assetMemoryMB: 281.5, fits: true, lostAreaM2: 72.4, lostMipAreaM2: 41.2, lostMeshAreaM2: 31.2, meanOctavesLost: 0.398, texturesReduced: 40, meshesReduced: 21 },
      lossCutPercent: 91.4, strategy: 'allocate', applied: false, texturesChanged: 0, meshesChanged: 0,
      changes: [{ texture: '/Game/Props/T_Crate_D.T_Crate_D', side: 4096, lodBiasFrom: 0, lodBias: 2, newSide: 1024, memoryMB: 1.33, savedMB: 20, lostMipAreaM2: 0, uses: 14 }],
    },
  }),
  buildCoreRecord({
    parentTool: PT,
    action: 'audit_ship_readiness',
    domain: DOM,
    family: FAM,
    editorStates: ALL_STATES,
    topics: ['ship readiness', 'ready to ship', 'mobile ship check', 'google play target sdk', 'console certification controller', 'xr readiness', 'openxr', 'webgpu limits', 'web build check', 'platform requirements', 'level missing in packaged game', 'level not cooked'],
    summary: 'Judge whether the project ships on mobile (Android and iOS), console, XR and WebGPU, from its configuration (each setting as that platform\'s own ini hierarchy reads it, the renderer as the editor runs it, the plugins enabled), what the loaded level draws and how its input maps. Each platform answers status (not_ready with a blocker, ready_with_warnings, ready) and its findings, blockers first. Every platform: level_left_out (a level the game opens by its name alone, which the cook leaves out). mobile: package_name_default and bundle_id_default (the template\'s Android package name or iOS bundle identifier), target_sdk_low or target_sdk_unset (Google Play takes only apps targeting API level 36 since 31 August 2026), no_arm64 (no 64-bit build), texture_too_large (a texture cooking over 2048 px a side when the project builds for OpenGL ES 3.1, over 4096 for Vulkan alone: what every device takes), nanite_fallback (a Nanite mesh, drawn as its fallback by the mobile renderer). console: action_no_gamepad (an input action no gamepad key maps: certification needs the whole game on a controller), texture_streaming_off, io_store_off. xr: openxr_off (blocker), instanced_stereo_off, mobile_multiview_off (standalone headsets), deferred_shading (no MSAA), lumen_in_stereo. webgpu: this engine has no WebGPU RHI, so the level is judged against the W3C WebGPU default limits and core features: texture_too_large (over 8192, maxTextureDimension2D), material_textures (over 16 sampled textures, maxSampledTexturesPerShaderStage), buffer_too_large (a mesh buffer over 256 MiB, maxBufferSize), nanite_atomics (Nanite needs 64-bit atomics, which core WebGPU lacks). Loaded actors only. Read only.',
    whenToUse: [
      'Checking a project before a store submission, a console certification pass, a headset build or a web export.',
      'Finding which settings, textures, materials, meshes or input actions stop a platform from taking the game.',
    ],
    whenNotToUse: [
      'Judging the level against the project\'s own performance budgets: use audit_budgets.',
      'Checking input mappings for clashes and shadowed keys: use audit_input.',
    ],
    inputProps: {
      platforms: {
        type: 'array',
        items: { type: 'string', enum: ['mobile', 'console', 'xr', 'webgpu'] },
        description: 'Which platforms to judge (default all). Any other name refuses INVALID_ARGUMENT.',
      },
    },
    required: [],
    outputProps: {
      platforms: { type: 'array', items: BOUNDARY_ROW, description: 'One row per platform asked, in the order mobile, console, xr, webgpu: {platform, status (not_ready, ready_with_warnings, ready), blockers, warnings, findings: [{check, severity (blocker or warning), issue}], basis (webgpu: what it was judged against)}.' },
      world: { type: 'string', description: 'The level whose content was judged.' },
    },
    outputRequired: ['platforms'],
    effect: 'read',
    dispatchAction: 'audit_ship_readiness',
    exampleInput: { action: 'audit_ship_readiness', platforms: ['mobile', 'webgpu'] },
    exampleOutput: {
      success: true, message: 'Not ready for mobile; ready for webgpu.', world: 'Lobby',
      platforms: [
        { platform: 'mobile', status: 'not_ready', blockers: 1, warnings: 0, findings: [{ check: 'target_sdk_low', severity: 'blocker', issue: 'The Android build targets API level 34; Google Play takes only apps targeting 36 or higher. Raise Target SDK Version.' }] },
        { platform: 'webgpu', status: 'ready', blockers: 0, warnings: 0, findings: [], basis: 'This engine has no WebGPU RHI, so nothing was drawn through WebGPU: the level is judged against the W3C WebGPU default limits and core features.' },
      ],
    },
  }),
];
