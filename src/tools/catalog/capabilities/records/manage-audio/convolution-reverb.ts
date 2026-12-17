/**
 * Convolution reverb records: each room's impulse response synthesized from its tracing and played through the
 * engine's own Convolution Reverb, and the audit that judges what a level's convolution volumes play against its rooms.
 * Native Domains/Audio/Convolution (McpConvolutionSynth, McpConvolutionPlay, McpConvolutionJudge, McpConvolutionBake).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';
import { REGION_INPUTS } from './room-acoustics.js';
import { OUTPUT_PATH, OWN_LEVELS } from './refusals.js';

const GATE = { compiled: ['CONVOLUTION_REVERB'] } as const;

const bands = (description: string) => ({ type: 'array', items: { type: 'number' }, description: `${description} Six octave bands: 125, 250, 500, 1000, 2000, 4000 Hz.` });
const MEASURE = {
  type: 'object', additionalProperties: false,
  properties: {
    t30: bands('T30 in s; where a band did not fall 35 dB, its T20 estimate (t30Measured false).'), edt: bands('EDT in s.'), c80: bands('C80 in dB (reflections before 80 ms over after).'),
    t30Measured: { type: 'array', items: { type: 'boolean' }, description: 'Per band, true where t30 is a measured T30 and false where it is the T20 estimate.' },
    levelDb: { type: 'number', description: 'Mid-band reflected sound over the direct sound 1 m from the source, dB.' },
    onsetMs: { type: 'number', description: 'The first reflection after the direct sound, ms.' },
    iacc: { type: 'number', description: 'Early interaural cross-correlation IACC_E (0-80 ms).' },
  },
};
const ROOM = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'One room: room, volumeM3, outdoors, source, traced (its reflections as traced: t30, edt, c80, levelDb, onsetMs) and played (what the convolution reverb of the volume over most of its air plays, measured the same way; absent when that one was not played).',
  properties: { traced: MEASURE, played: MEASURE },
};
const RULES = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'verdict (pass or fail) and rules: each {rule, room, pass, unchecked, detail}: coverage, conflict, decay, early, clarity, level, onset, insulation. unchecked marks a rule with no measurement behind it (a route other than one send to one convolution at its submix\'s default levels with no plate reverb or chain override, one outside the caller\'s paths, an impulse response over 8 s at 48 kHz, a T30 only estimated): it does not pass.',
};

export const CONVOLUTION_REVERB_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'bake_impulse_response', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    summary: 'Give each room of a level the reverb its geometry makes, as a convolution reverb: the region is read as rooms and traced as compile_acoustics does, and each room\'s stereo impulse response is synthesized from the tracing (each image source a Dirac at its delay split into octave bands by its energy in each and panned by where it arrives from; the ray-traced part a Poisson Dirac sequence at the room\'s reflection density, one per ear, weighted per 1 ms bin so every band carries the energy traced there; the bands are zero-phase spectral masks that add up to one, and the response is measured as it will be judged and its band weights corrected until each band carries what the tracing found as the bands can hear it). It is written as an Audio Impulse Response with a Convolution Reverb preset on a submix, and Audio Volumes over the room send to that submix before distance attenuation (the plate reverb off there), their interior settings from the walls and openings. The engine\'s own convolution plays each response offline and its level is set from what it plays, so the room\'s reflected sound stands over the direct sound at 1 m as traced. Plays what the plate reverb cannot (short or very hard rooms, the high bands\' own decay). A rerun with the same prefix replaces what it made. The reply ends with proof: audit_impulse_response on what was placed. ' + OWN_LEVELS + ' A rerun that would leave an indoor room it cannot trace without its reverb is refused (INVALID_ARGUMENT), keeping the earlier volumes; no running audio device, or a response the engine\'s convolution cannot play, is BAKE_FAILED before anything is written; a volume no priority can put above one already there, or one that cannot be spawned, is SPAWN_FAILED, and an asset that cannot be saved SAVE_FAILED, each putting back what the call wrote.',
    topics: ['convolution reverb for rooms', 'bake impulse responses', 'realistic room reverb', 'impulse response from geometry', 'IR baking', 'reverb from level geometry'],
    whenToUse: [
      'Rooms should sound as their geometry and materials make them, including short, dead or very live rooms the plate reverb cannot play.',
      'Baking convolution reverbs for a building, cave or hall from its level geometry.',
    ],
    whenNotToUse: ['The lighter plate reverb is enough: use compile_acoustics.', 'Checking what is placed: use audit_impulse_response.'],
    inputProps: { ...REGION_INPUTS, prefix: { type: 'string', description: 'Names the volumes, impulse responses, presets and submixes this bake owns (default Convolution; letters, digits and underscores, else INVALID_ARGUMENT); a rerun with the same prefix replaces them.' }, folder: { type: 'string', description: `Where the impulse responses, presets and submixes go (default /Game/Audio/Acoustics/<the map's name>). An asset already at an output's path that this bake did not make in this map is refused (ASSET_EXISTS), and one of its own with unsaved changes too (UNSAVED_CHANGES). ${OUTPUT_PATH}` } },
    required: ['center', 'size'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'bake_impulse_response', center: { x: 0, y: 0, z: 200 }, size: { x: 2400, y: 1200, z: 500 } },
    exampleOutput: {
      success: true, message: '2 rooms read (2 indoors); 2 impulse responses baked and played through the engine\'s convolution reverb from 2 Audio Volumes; proof pass (0 rules missed).',
      volumes: ['Convolution_Room0', 'Convolution_Room1'], impulseResponses: ['/Game/Audio/Acoustics/IR_Convolution_Room0.IR_Convolution_Room0'], submixes: ['/Game/Audio/Acoustics/SM_Convolution_Room0.SM_Convolution_Room0'],
      rooms: [{ room: 0, volumeM3: 180, traced: { t30: [2.1, 2.0, 1.8, 1.6, 1.3, 0.9], levelDb: 3.2 }, played: { t30: [2.1, 2.0, 1.8, 1.6, 1.3, 0.9], levelDb: 3.2 } }],
      proof: { verdict: 'pass', rules: [{ rule: 'decay', room: 0, pass: true, detail: 'Convolution_Room0 plays T30 within 2.1% of the room\'s in every band' }] },
    },
    outputProps: {
      volumes: { type: 'array', items: { type: 'string' }, description: 'The Audio Volumes placed, by label.' },
      impulseResponses: { type: 'array', items: { type: 'string' }, description: 'The Audio Impulse Responses written, one a room.' },
      submixes: { type: 'array', items: { type: 'string' }, description: 'The submixes running each room\'s Convolution Reverb.' },
      removed: { type: 'number', description: 'Volumes an earlier bake with this prefix had placed that the editor destroyed, once the new ones stood.' },
      notRemoved: { type: 'array', items: { type: 'string' }, description: 'Labels of earlier volumes the editor would not destroy: they stay beside the new ones.' },
      rooms: { type: 'array', items: ROOM, description: 'Every room read.' },
      seconds: { type: 'number', description: 'How long reading the rooms took.' },
      proof: RULES,
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back.' },
    },
    outputRequired: ['rooms', 'proof'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'audit_impulse_response', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring', ...GATE,
    editorStates: ['edit'],
    summary: 'Check that a level\'s convolution reverbs make its rooms sound like themselves: the region is read as rooms and traced as bake_impulse_response does, and for each room the Audio Volume over most of its air that sends to a submix running a Convolution Reverb has its impulse response played offline through the engine\'s own convolution and measured: coverage (95% of the room\'s air), conflict (no spot under two top-priority volumes with different convolutions), decay (T30 in every octave band within 5% of the room\'s, both read over the time span the room\'s was read over), early (EDT in every band within 5%), clarity (C80 in every band within 1 dB), level (reflected sound within 1 dB of the room\'s, over the direct sound at 1 m), onset (first reflection within 2 ms), insulation (as audit_acoustics). ' + OWN_LEVELS + ' Reads only.',
    topics: ['check convolution reverb', 'audit impulse responses', 'do the baked reverbs match the rooms'],
    whenToUse: ['Checking baked or hand-made convolution reverbs against the rooms they cover.'],
    whenNotToUse: ['Baking them: use bake_impulse_response.', 'Plate reverbs (Reverb Effects): use audit_acoustics.'],
    inputProps: REGION_INPUTS,
    required: ['center', 'size'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_impulse_response', center: { x: 0, y: 0, z: 200 }, size: { x: 2400, y: 1200, z: 500 } },
    exampleOutput: { success: true, message: '2 rooms read (2 indoors); audit fail: 2 rules missed.', rooms: [{ room: 0, volumeM3: 180 }], audit: { verdict: 'fail', rules: [{ rule: 'coverage', room: 1, pass: false, detail: '0% of the room\'s air is under a volume sending to a convolution reverb' }] } },
    outputProps: { rooms: { type: 'array', items: ROOM, description: 'Every room read.' }, seconds: { type: 'number' }, audit: RULES },
    outputRequired: ['rooms', 'audit'],
  }),
];
