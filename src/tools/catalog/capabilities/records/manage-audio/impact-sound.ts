/**
 * Impact sound records: what a static mesh made of a material sounds like when struck, from the vibration modes of the
 * mesh itself, written as a MetaSound and judged from the MetaSound played offline through the engine.
 * Native Domains/Audio/Modal (McpModalVoxels, McpModalFem, McpModalSynth, McpModalGraph, McpModalMeasure, McpModalHandlers).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';
import { NO_WORLD, OUTPUT_PATH } from './refusals.js';

// Written and played with the MetaSound document builder: a build without it leaves both out (MODAL_GRAPH).
const GATE = { plugins: ['MetaSound'], compiled: ['MODAL_GRAPH'] } as const;
const VEC = (description: string) => ({ type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, description });
const INPUTS = {
  actorName: { type: 'string', description: 'A level actor whose static mesh is struck (its scale applies; strikeAt and strikeDirection are then in the world). None of that name in the level (or in a level outside the caller\'s paths) is ACTOR_NOT_FOUND, and one with no static mesh INVALID_ARGUMENT.' },
  meshPath: { type: 'string', description: 'A static mesh asset, when no actor is named (strikeAt and strikeDirection are then in the mesh\'s own space); none there is ASSET_NOT_FOUND. Neither given is INVALID_ARGUMENT, and a mesh (an actor\'s too) outside the caller\'s paths PATH_NOT_PERMITTED.' },
  scale: VEC('With meshPath: the scale it is used at (default 1; each axis finite and not zero, negative to mirror; else INVALID_ARGUMENT).'),
  material: { type: 'string', description: 'What it is made of: steel (default), aluminium, brass, copper, lead, glass, concrete, brick, wood, plywood, acrylic; another name is INVALID_ARGUMENT.' },
  customMaterial: { type: 'object', additionalProperties: false, description: 'A material of its own instead: name, youngPa (Young\'s modulus, over 0), poisson (ratio, between -1 and 0.5 exclusive), densityKgM3 (over 0), lossFactor (structural damping, over 0); youngPa, densityKgM3 and lossFactor are required, and a value missing or outside its range is INVALID_ARGUMENT.', properties: { name: { type: 'string' }, youngPa: { type: 'number' }, poisson: { type: 'number' }, densityKgM3: { type: 'number' }, lossFactor: { type: 'number' } } },
  strikeAt: VEC('Where it is struck, cm (default the top centre of its bounds as placed: scaled, mirrored and turned); the nearest surface point of the solid is struck. With meshPath it is in the mesh\'s own space and scaled with it. A point outside the world\'s bounds is INVALID_ARGUMENT.'),
  strikeDirection: VEC('The hammer\'s motion (default straight down in the world; finite and not zero, else INVALID_ARGUMENT).'),
  contactMs: { type: 'number', minimum: 0.05, maximum: 20, description: 'How long the hammer touches, ms: the length of its half-sine force pulse (default 0.5, 0.05 to 20: a hard strike; 2 to 5 for a soft mallet, which leaves the high modes quieter).' },
  modes: { type: 'integer', minimum: 1, maximum: 64, description: 'Vibration modes solved (default 24, a whole number from 1 to 64).' },
  voxels: { type: 'integer', minimum: 200, maximum: 20000, description: 'Solid voxels the mesh is first solved on (default 3000, a whole number from 200 to 20000; made finer, to 20000, while the estimated error is over 2%): more resolves thin parts and high modes, slower.' },
  maxSeconds: { type: 'number', minimum: 0.2, maximum: 20, description: 'The longest a mode may ring, s (default 4, 0.2 to 20): a slower one is shortened to this and the reply says so.' },
  assetPath: { type: 'string', description: 'The MetaSound source, a package or object path (default /Game/Audio/Impacts/<map>/MS_<actor>_<material> for an actor, /Game/Audio/Impacts/MS_<mesh>_<material> for a mesh asset); a recompile replaces the graph of one compile_impact_sound made for the same source (that actor in its level, or that mesh), and a MetaSound there made by hand, by another compiler or for another source is refused (ASSET_EXISTS).' },
};
// What audit_impact_sound plays: an existing MetaSound, not an output.
const AUDIT_INPUTS = {
  ...INPUTS,
  assetPath: { type: 'string', description: 'The MetaSound source to play, a package or object path; no MetaSound source there is ASSET_NOT_FOUND.' },
};
const MODE = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'One resonator: hz, t60 (s), db (re the loudest), merged (degenerate modes it plays), and heard (hz, t60, db measured from the played MetaSound).',
};
const BODY = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'The solid solved: source, material, voxels, voxelCm, droppedVoxels (outside the largest face-connected body), degreesOfFreedom, massKg, solveSeconds, struckAt (the surface point struck, in strikeAt\'s space), contactMs, seconds (the sound\'s length: the contact, then the slowest mode 60 dB down), decayCapped, modesDropped (under 20 Hz, above the band pass\'s top frequency or 60 dB below the loudest).',
};
const RULES = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'verdict (pass or fail) and rules, each {rule, pass, detail}: solve, discretization, modes, pitch, decay, balance, fit, headroom.',
};
const OUTPUTS = {
  assetPath: { type: 'string', description: 'The MetaSound source.' },
  body: BODY,
  modes: { type: 'array', items: MODE, description: 'The resonators, lowest first.' },
};

export const IMPACT_SOUND_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'compile_impact_sound', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    summary: 'Make the sound of a mesh being struck from the mesh itself: its source mesh is voxelized (inside by the generalized winding number, the largest face-connected body kept) and its vibration modes solved by the finite element method (one hexahedron a voxel with incompatible bending modes, lumped mass, the free body\'s generalized eigenproblem by shift-invert Lanczos, the six rigid motions left out by their shape; voxels the surface cuts count by the share of them inside, the finite cell method; the voxels are made finer, the budget doubled or one more layer laid across a body one voxel thick, up to 20000, while a Richardson estimate from two voxel sizes puts the first mode\'s error over 2%, and the discretization rule says why when no finer solve was tried) for a material\'s stiffness, density and loss. A force pulse, a half sine over the contact time (contactMs), at the struck surface point drives each mode by its motion along the strike and the pulse\'s spectrum at its frequency; each mode decays at pi f times the loss factor and radiates by its surface normal velocity over the body\'s surface times a pulsating sphere\'s radiation efficiency. The modes are written as a MetaSound source: On Play fires an envelope pulse (a triangle of the contact time) into one Biquad Filter band pass a mode (its bandwidth found on the engine\'s own filter for the decay, its gain for the level the half sine gives), summed to the mono output, On Finished once the contact has ended and the slowest mode is 60 dB down. The engine\'s MetaSound generator plays it offline, each mode\'s level is corrected from what it plays and the peak set to -3 dBFS. The reply ends with proof: audit_impact_sound on what was written; the sound is kept whatever its verdict, and a failed rule says what it misses. A mode the engine\'s band pass cannot ring at its decay, or the contact cannot drive, is refused with SOLVE_FAILED before anything plays; an output with changes not saved yet with UNSAVED_CHANGES, and a MetaSound at assetPath this compiler did not make with ASSET_EXISTS; a bank the MetaSound cannot take with WRITE_FAILED and a render that fails with RENDER_FAILED, before anything is saved; a save that fails (SAVE_FAILED) takes the write back. A write taken back puts the asset back as it was before the call (one it made is deleted), inside an open editor transaction too. ' + NO_WORLD,
    topics: ['impact sound from a mesh', 'modal synthesis', 'procedural collision sound', 'what does this object sound like when hit', 'metal clang', 'struck object sound', 'MetaSound from geometry'],
    whenToUse: [
      'A prop, weapon, bell, pipe, plate or other solid needs the sound it makes when hit, from its own shape and material.',
      'Procedural impact sounds that differ by object size, shape and material without recorded samples.',
    ],
    whenNotToUse: ['Checking a made impact sound: use audit_impact_sound.', 'Hand-building a MetaSound graph: use edit_metasound.'],
    inputProps: { ...INPUTS, assetPath: { ...INPUTS.assetPath, description: `${INPUTS.assetPath.description} ${OUTPUT_PATH}` } },
    required: [],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'compile_impact_sound', actorName: 'Bell', material: 'brass' },
    exampleOutput: {
      success: true, message: 'Bell (brass): 2980 voxels, 24 modes solved, 17 resonators in /Game/Audio/Impacts/MS_Bell_brass.MS_Bell_brass; proof pass (0 rules missed).',
      assetPath: '/Game/Audio/Impacts/MS_Bell_brass.MS_Bell_brass',
      body: { source: 'Bell', material: 'brass', voxels: 2980, voxelCm: 1.2, degreesOfFreedom: 11532, massKg: 6.4, seconds: 4 },
      modes: [{ hz: 412.3, t60: 4, db: 0, merged: 2, heard: { hz: 412.3, t60: 3.95, db: 0 } }],
      proof: { verdict: 'pass', rules: [{ rule: 'pitch', pass: true, detail: 'every mode within 0.012% of its frequency' }] },
    },
    outputProps: { ...OUTPUTS, proof: RULES, undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back.' } },
    outputRequired: ['assetPath', 'modes', 'proof'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'audit_impact_sound', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    editorStates: ['edit'],
    summary: 'Check that a MetaSound sounds like a mesh of a material struck: the mesh\'s modes are solved as compile_impact_sound does, the MetaSound is played offline through the engine\'s generator, and every mode is read from what it plays by one joint least-squares fit of damped sinusoids after the strike (Levenberg-Marquardt over each mode\'s frequency, decay, amplitude and phase, started from the spectrum\'s peaks), which keeps overlapping resonances apart: solve (the modes satisfy their eigenproblem), discretization (the first mode\'s error under 2%, a Richardson estimate from two voxel sizes), modes (every one within 40 dB of the loudest heard), pitch (within 0.5%), decay (T60 within 10%), balance (levels re the loudest within 1.5 dB, for the modes within 40 dB of it), fit (the modes fitted past the contact explain 99% of the sound from there to the end of the render), headroom (peak between -12 and -1 dBFS); a render too short or silent past the strike fails the rules read from it, saying so. A MetaSound, or anything its graph reaches (a Sound Wave it plays, a MetaSound it plays as a node, a preset\'s parent), outside the caller\'s paths is refused with PATH_NOT_PERMITTED; a mode the engine\'s band pass cannot ring or the contact cannot drive is SOLVE_FAILED, and a render that fails RENDER_FAILED. ' + NO_WORLD + ' Reads only.',
    topics: ['check an impact sound', 'audit modal sound', 'does this MetaSound match the object'],
    whenToUse: ['Checking a compiled or hand-made impact MetaSound against the object and material it should sound like.'],
    whenNotToUse: ['Making one: use compile_impact_sound.'],
    inputProps: AUDIT_INPUTS,
    required: ['assetPath'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_impact_sound', actorName: 'Bell', material: 'brass', assetPath: '/Game/Audio/Impacts/MS_Bell_brass' },
    exampleOutput: { success: true, message: 'MS_Bell_brass played against the modes of Bell (brass): audit pass, 0 rules missed.', modes: [{ hz: 412.3, t60: 4, db: 0 }], audit: { verdict: 'pass', rules: [] } },
    outputProps: { ...OUTPUTS, audit: RULES },
    outputRequired: ['modes', 'audit'],
  }),
];
