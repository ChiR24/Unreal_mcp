/**
 * system_control check_reload: what a code reload (Live Coding, hot reload) or a rebuilt module left stale in the
 * editor, and its recovery. The plugin's Domains/SystemControl/Reload follows each reload and judges it.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const ROW = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;

export const RELOAD_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'system_control',
    action: 'check_reload',
    domain: 'project',
    family: 'diagnostics',
    editorStates: ['edit'],
    topics: ['after live coding', 'after a hot reload', 'did the reload work', 'stale class', 'REINST', 'HOTRELOAD', 'reinstance', 'module rebuilt', 'editor runs old code', 'reload recovery'],
    summary: 'What a code reload left wrong in the editor, and its recovery. A reload renames each changed class\'s old version (HOTRELOAD_, LIVECODING_, or REINST_ from a Blueprint compile) and re-instances what used it; ' +
      'what it missed stays an instance of a class nothing will load again. Reports level actors and objects of such stale classes (each with the class that replaced it), Blueprints whose parent class is stale (they compile against the old layout), ' +
      'and the project\'s and plugins\' modules whose binary on disk was rebuilt after the editor loaded it (the editor runs the old code until a reload or a restart; Linux and Mac have no Live Coding, so there the reload is a hot reload, Module Recompile <module> on the console, which the old library kept mapped makes safe: unmapping it crashed the class registry). ' +
      'Every reload this session is also judged as it completes (reloads). recover re-instances the stale objects with their newer classes through the editor\'s own re-instancer (references moved, level actors respawned with their properties), re-parents and compiles the Blueprints, then checks again.',
    whenToUse: ['After a Live Coding or hot reload compile, before trusting the level or a PIE session.', 'An actor or Blueprint behaves as if a C++ change never happened.', 'After rebuilding the project\'s modules outside the editor.'],
    whenNotToUse: ['Compiling C++: build it (Live Coding, or the project build) first, then check.', 'Blueprint compile errors of the Blueprint\'s own: use the Blueprint tools.'],
    inputProps: {
      recover: { type: 'boolean', description: 'Re-instance the stale objects and actors, re-parent and compile the stale-parent Blueprints, then check again. A rebuilt module is only reported: loading new code needs a reload or a restart.' },
    },
    required: [],
    outputProps: {
      stale: { type: 'array', description: 'What is stale now: kind (stale_actor, stale_object, stale_parent, module_rebuilt), object, class, newer (the class that replaced it) or binary (the rebuilt file).', items: ROW },
      clean: { type: 'boolean' },
      liveCoding: { type: 'boolean', description: 'Whether this editor build has Live Coding (Windows only).' },
      modulesFollowed: { type: 'integer', description: 'Project and plugin modules whose binary time is kept.' },
      modulesKeptMapped: { type: 'integer', description: 'Project and plugin libraries this editor keeps mapped for good (Linux, Mac): each is pinned as it loads, before any reload, so a hot reload that unloads one leaves its registration info where the engine\'s class registry reads it when the new library loads.' },
      reloads: { type: 'array', description: 'The reloads seen this session, newest last: at, reason, staleAfter (what was stale right after it).', items: ROW },
      before: { type: 'array', description: 'With recover: what was stale before it.', items: ROW },
      recovered: { type: 'integer', description: 'With recover: objects re-instanced and Blueprints re-parented.' },
      notes: { type: 'array', items: { type: 'string' }, description: 'With recover: what it could not do, and why.' },
    },
    outputRequired: ['stale', 'clean'],
    effect: 'write',
    dispatchAction: 'check_reload',
    exampleInput: { action: 'check_reload', recover: true },
    exampleOutput: {
      success: true, message: 'Recovered 2 stale item(s); nothing stale is left.',
      before: [
        { kind: 'stale_actor', object: '/Game/Maps/Hub.Hub:PersistentLevel.Turret_2', class: 'LIVECODING_ATurret_1', newer: '/Script/Arena.Turret' },
        { kind: 'stale_parent', object: '/Game/Blueprints/BP_Turret.BP_Turret', class: 'LIVECODING_ATurret_1', newer: '/Script/Arena.Turret' },
      ],
      stale: [], clean: true, liveCoding: true, modulesFollowed: 6, modulesKeptMapped: 0, recovered: 2, notes: [],
      reloads: [{ at: '2026-01-10T14:02:11.000Z', reason: 'reload', staleAfter: [] }],
    },
  }),
];
