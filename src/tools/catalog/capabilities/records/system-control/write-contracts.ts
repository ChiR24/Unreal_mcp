/**
 * system_control write contracts: mine_write_contracts, list_write_contracts, snapshot_objects. A write can answer
 * success while the engine did something else or kept the change only until a save or a restart; every write call is
 * observed (its request, its reply and the reflected state of the objects they name), contracts are mined from the
 * observed runs the way Daikon mines likely invariants, and a call that breaks one answers CONTRACT_VIOLATED. The
 * plugin's Domains/Debug/WriteContracts holds the observer, the miner and the judge.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const ROW = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const NAMES = { type: 'array', items: { type: 'string', maxLength: 128 }, maxItems: 64 } as const;

export const WRITE_CONTRACT_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'system_control',
    action: 'mine_write_contracts',
    domain: 'project',
    family: 'audit',
    editorStates: ['edit'],
    topics: ['mine write contracts', 'learn what each write must leave', 'likely invariants', 'silent write failures', 'postconditions from runs', 'daikon'],
    summary: 'Mine the contracts each write capability\'s calls kept in every observed run, from the traces Record Write Traces (or the editor\'s ENGINEWIRE_WRITE_TRACES=1) wrote under Saved/MCP/WriteContracts/Traces, one folder per run (ENGINEWIRE_WRITE_TRACES_RUN). ' +
      'Each traced call holds its request, its reply, the reflected state of the objects they name (asset paths, actor labels, the elements of a list of objects such as a widget tree\'s children) and what the change journal says it touched and saved. ' +
      'A relation is kept when no observed call broke it and its chance of holding in all of them by coincidence is below alpha: a state value that reads back a request value (equal), a value no call left at its class default (const), a reference always set (nonNull, allNonNull over a list), a count or amount that follows a request size or the value before the call (linear), touched rows always named by the request or reply (frame), packages always saved together (save). ' +
      'Relations that hold only when a field is sent, or sent as one value, are kept with that guard. The contracts go to Saved/MCP/WriteContracts/contracts.json and are judged from the next call on. Runs off the game thread.',
    whenToUse: ['After recording traces of correct runs (test suites, a build session), to make every later write call check that it did what was asked.', 'After a fix, to mine again so the contracts reflect the fixed behaviour.', 'Measuring the contracts: hold a clean run out (evaluateRuns, dryRun) to count false alarms.'],
    whenNotToUse: ['Stating what one call must leave: use options.expect on that call.', 'Listing what is mined: use list_write_contracts.'],
    inputProps: {
      runs: { ...NAMES, description: 'Trace runs to mine (folders under Traces); default all.' },
      excludeRuns: { ...NAMES, description: 'Trace runs to leave out (a run whose calls are to be judged, not learned from).' },
      evaluateRuns: { ...NAMES, description: 'Trace runs held out of the mining and judged with what was mined, as the reply funnel judges a live call: a clean run measures false alarms, a run of a broken build what the contracts catch. Use with dryRun to keep the contracts in use.' },
      capabilities: { type: 'array', items: { type: 'string', maxLength: 128 }, maxItems: 256, description: 'Only these capabilities; default all traced. The contracts file keeps every other capability\'s contracts as they were (keptCapabilities), and a named capability that yields none loses its old ones.' },
      alpha: { type: 'number', minimum: 1e-9, maximum: 0.1, description: 'Largest chance of coincidence a kept contract may have (default 0.01).' },
      maxPerCapability: { type: 'integer', minimum: 1, maximum: 4096, description: 'Most contracts kept for one capability, relations first (default 128).' },
      dryRun: { type: 'boolean', description: 'Report what would be mined without writing or loading it.' },
    },
    required: [],
    outputProps: {
      observations: { type: 'integer', description: 'Traced calls read.' },
      samples: { type: 'integer', description: 'Scope samples (a call\'s root, and each element of a list of objects in it).' },
      capabilities: { type: 'integer', description: 'Capabilities that got contracts.' },
      contracts: { type: 'integer' },
      byKind: { type: 'object', additionalProperties: { type: 'integer' }, description: 'Contracts by kind (equal, const, nonNull, allNonNull, linear, shape).' },
      keptCapabilities: { type: 'integer', description: 'With capabilities: other capabilities whose contracts were kept from the file.' },
      runs: { type: 'array', items: { type: 'string' }, description: 'The runs mined.' },
      path: { type: 'string', description: 'The contracts file written.' },
      evaluation: { ...ROW, description: 'With evaluateRuns: {runs, calls, flaggedCalls, flaggedRate, unjudgedCalls, byCapability {calls, flagged}, byRun {calls, flagged} of each held-out run, fired [{capability, states, calls, examples}]}.' },
    },
    outputRequired: ['observations', 'contracts'],
    effect: 'write',
    behavior: { longRunning: true },
    costLatency: 'long-running',
    costResources: 'medium',
    dispatchAction: 'mine_write_contracts',
    exampleInput: { action: 'mine_write_contracts', excludeRuns: ['prefix-check'] },
    exampleOutput: { success: true, message: '412 contract(s) mined for 96 capabilities from 5210 observed call(s).', observations: 5210, samples: 7340, capabilities: 96, contracts: 412, byKind: { equal: 180, const: 150, nonNull: 40, allNonNull: 12, linear: 30 }, runs: ['suites', 'showcase'], path: 'C:/Projects/MyGame/Saved/MCP/WriteContracts/contracts.json' },
  }),
  buildCoreRecord({
    parentTool: 'system_control',
    action: 'list_write_contracts',
    domain: 'project',
    family: 'audit',
    editorStates: ['edit', 'pie'],
    topics: ['write contracts', 'what does this write check', 'mined postconditions', 'contract violations'],
    summary: 'The contracts mined for a capability, each with what it states in words, its kind, the variables it reads, its guard, the runs it held in and its chance of coincidence; without capability, how many each capability has. Also whether traces are being recorded and whether calls are judged (Check Write Contracts; a call\'s options.verify false skips it).',
    whenToUse: ['A call answered CONTRACT_VIOLATED and the contract behind it must be read.', 'Checking what a write capability is held to.'],
    whenNotToUse: ['Mining them: use mine_write_contracts.'],
    inputProps: {
      capability: { type: 'string', maxLength: 128, description: 'The capability (as execute names it, such as manage_widget_authoring.add_widget); omitted, counts per capability.' },
    },
    required: [],
    outputProps: {
      contracts: { type: 'array', items: ROW, description: 'With capability: {scope, kind, var, other, value, a, b, guard, guardValue, samples, chance, states}.' },
      capabilities: { type: 'object', additionalProperties: { type: 'integer' }, description: 'Without capability: contracts per capability.' },
      tracesOn: { type: 'boolean' },
      checking: { type: 'boolean' },
    },
    outputRequired: ['tracesOn', 'checking'],
    effect: 'read',
    dispatchAction: 'list_write_contracts',
    exampleInput: { action: 'list_write_contracts', capability: 'manage_geometry.create_primitive' },
    exampleOutput: { success: true, message: 'manage_geometry.create_primitive has 1 mined contract(s).', tracesOn: false, checking: true, contracts: [{ scope: '', kind: 'const', var: '@in.name/DynamicMeshComponent.CollisionType', value: 'CTF_UseComplexAsSimple', samples: 41, chance: 1e-9, states: '@in.name/DynamicMeshComponent.CollisionType reads CTF_UseComplexAsSimple' }] },
  }),
  buildCoreRecord({
    parentTool: 'system_control',
    action: 'snapshot_objects',
    domain: 'project',
    family: 'audit',
    editorStates: ['edit'],
    topics: ['snapshot asset state', 'did my change survive a restart', 'restart equivalence', 'compare state after restart', 'lost on save'],
    summary: 'Read the saved state of named assets and level actors (every reflected property that is not transient, their subobjects and components; a Blueprint\'s class defaults are left out, being compiled from it again on load) into a snapshot kept under Saved/MCP/WriteContracts/Snapshots, and compare it with an earlier one (compareWith). ' +
      'Taken after a save and again after the editor restarts, every difference is a change that lasted only until the restart (a skeleton saved without its new bones, a default a compile threw away). An asset not loaded yet is loaded to be read; a level actor needs its level open.',
    whenToUse: ['Proving that edits survive a save and an editor restart.', 'Seeing what changed in an asset between two points.'],
    whenNotToUse: ['One property must be read now: use inspect get_property.', 'What changed recently in the level: use inspect changes_since.'],
    inputProps: {
      objects: { type: 'array', items: { type: 'string', maxLength: 1024 }, minItems: 1, maxItems: 64, description: 'Asset paths (/Game/...) or level actor labels or names.' },
      name: { type: 'string', maxLength: 64, description: 'The snapshot\'s name: letters, digits, - and _ (replaces one of the same name).' },
      compareWith: { type: 'string', maxLength: 64, description: 'An earlier snapshot to compare with (letters, digits, - and _), never name itself (INVALID_ARGUMENT). It is read and checked first: when it is missing (NOT_FOUND) or holds objects outside the caller\'s paths (PATH_NOT_PERMITTED), no snapshot is written.' },
    },
    required: ['objects', 'name'],
    outputProps: {
      objects: { type: 'integer', description: 'Objects read.' },
      values: { type: 'integer', description: 'Saved values read.' },
      notFound: { type: 'array', items: { type: 'string' } },
      path: { type: 'string', description: 'The snapshot file.' },
      differences: { type: 'array', items: ROW, description: 'With compareWith: {object, variable, before, after} (up to 100).' },
      differenceCount: { type: 'integer' },
      unchanged: { type: 'boolean', description: 'With compareWith: nothing differs.' },
    },
    outputRequired: ['objects', 'values'],
    effect: 'write',
    dispatchAction: 'snapshot_objects',
    exampleInput: { action: 'snapshot_objects', objects: ['/Game/Heroes/SK_Hero', '/Game/Heroes/SKEL_Hero'], name: 'after-restart', compareWith: 'before-restart' },
    exampleOutput: { success: true, message: 'Snapshot after-restart: 2 object(s), 1840 saved value(s). 1 value(s) differ from before-restart.', objects: 2, values: 1840, notFound: [], path: 'C:/Projects/MyGame/Saved/MCP/WriteContracts/Snapshots/after-restart.json', differences: [{ object: '/Game/Heroes/SKEL_Hero', variable: 'BoneTree#', before: 24, after: 1 }], differenceCount: 1, unchanged: false },
  }),
];
