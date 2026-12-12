/**
 * Room acoustics compiler records: a region read as rooms, each traced in octave bands and given an Audio Volume whose
 * reverb is fitted to the engine's own reverb, and the audit that judges a level's Audio Volumes against its rooms.
 * Native Domains/Audio/Acoustics (McpAcousticRooms, McpAcousticTrace, McpAcousticReverb, McpAcousticJudge).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';
import { OUTPUT_PATH, OWN_LEVELS } from './refusals.js';

const point = (description: string) => ({
  type: 'object', additionalProperties: false, required: ['x', 'y', 'z'],
  properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, description,
});
const bands = (description: string) => ({ type: 'array', items: { type: 'number' }, description: `${description} Six octave bands: 125, 250, 500, 1000, 2000, 4000 Hz.` });

export const REGION_INPUTS = {
  center: point('The middle of the region to read, in cm.'),
  size: point('The region\'s size in cm along its own axes (turned by yaw): enclose the building or space with a little air around it. Air on its edge counts as outside. A region of more than 6 million cells at its cellSize is refused (INVALID_ARGUMENT).'),
  yaw: { type: 'number', description: 'The region\'s turn in degrees; left out, the direction the walls run (read from rays across the middle).' },
  cellSize: { type: 'number', minimum: 10, maximum: 200, description: 'The air grid\'s cell in cm (default: from the region\'s size, at least 20). A doorway narrower than about three cells closes.' },
  mergeRatio: { type: 'number', minimum: 0.1, maximum: 1, description: 'How narrow a passage parts two rooms (default 0.6): rooms meeting where the air is less than this share of the smaller room\'s own half-width stay two rooms.' },
  minRoomVolume: { type: 'number', minimum: 0.5, maximum: 10000, description: 'Rooms smaller than this many cubic metres are left out (default 4).' },
  rays: { type: 'integer', minimum: 500, maximum: 50000, description: 'Rays traced per room (default 4000).' },
  imageOrder: { type: 'integer', minimum: 0, maximum: 3, description: 'Image sources up to this reflection order (default 2).' },
  temperature: { type: 'number', minimum: -20, maximum: 50, description: 'Air temperature in C for the air\'s absorption (ISO 9613-1, default 20).' },
  humidity: { type: 'number', minimum: 1, maximum: 100, description: 'Relative humidity in % (default 50).' },
  surfaces: {
    type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
    description: 'What surfaces are made of, by a word in a component\'s material, physical material, mesh, component or actor label: a built-in surface (concrete, brick, plaster, gypsum, wood, glass, carpet, curtain, tile, grass, water, metal, acoustic, earth, rock, snow, foliage, seating) or {absorption: [6 values from 0 to 0.99, 125 Hz to 4 kHz], scattering (0 to 1, default 0.1), density (kg/m3 over 0, default 1200)}. Left out, each component reads as the built-in surface its names carry, plaster when none does (landscape: earth). An unknown surface, or a value outside its range, is refused (INVALID_ARGUMENT).',
  },
};

const ROOM = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  properties: {
    t30: bands('Reverberation time T30 in s (Schroeder regression -5 to -35 dB); where a band did not fall 35 dB, its T20 estimate (t30Measured false).'),
    t30Measured: { type: 'array', items: { type: 'boolean' }, description: 'Per band, true where t30 is a measured T30 and false where it is the T20 estimate.' },
    edt: bands('Early decay time in s (0 to -10 dB).'),
    c80: bands('Clarity C80 in dB.'),
  },
  description: 'One room: room (its number), volumeM3, surfaceM2 (4V over the traced mean free path), meanFreePathM, openShare (sound energy that flies out), outdoors, source, receivers, imageSources, t30, t30Measured, edt, c50, c80, d50 (ISO 3382-1 per band), mixingTimeMs, reflectionsDelayMs, reverb (the fitted Reverb Effect values and volume), engineReverb (what the engine\'s reverb plays against the room: t30Mid, t30HighRatio, earlyLateDb with their targets), insulation (openAreaM2, wallAreaM2, levelDifferenceDb per band, exteriorVolume, exteriorLpfHz), boxes, covered, notes.',
};
const RULES = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'verdict (pass, limited or fail), limited (rules missed only at the plate reverb\'s reach, as far as its own best fit misses them: a convolution reverb plays those) and rules: each {rule, room, pass, limit, unchecked, detail}: coverage, conflict, decay, high, balance, level, delay, insulation. unchecked marks a rule with no measurement behind it (a T30 only estimated, a Reverb Effect outside the caller\'s paths, a room whose decay could not be read): it does not pass.',
};

export const ROOM_ACOUSTICS_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'compile_acoustics', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    summary: 'Make a level sound like its rooms: the air inside a region is cut into rooms where it narrows (a doorway parts two rooms, an alcove stays in its room), each room is traced in six octave bands from its own middle (image sources for the early reflections, then rays losing each surface\'s absorption and the air\'s, scattering by each surface\'s share, the scattered share of every reflection reaching the listener by diffuse rain), and its decay, clarity and reflections are read as ISO 3382-1 measures them. Each room then gets an Audio Volume over its air whose Reverb Effect is fitted by listening: the engine\'s own reverb is run on an impulse and its decay time, high-frequency decay, early and late balance and high-frequency level are bisected until what it plays matches the room (the plate\'s damping shortens every band, so the most damping that still lets DecayTime reach the room\'s decay is taken); the volume\'s level is the room\'s reflected sound over the direct sound 1 m from the source, at a full reverb send; its exterior volume and low-pass come from its openings and the mass of its walls. Surfaces are read from material, physical material and mesh names (or surfaces). A rerun with the same prefix replaces what it made. The reply ends with proof: audit_acoustics on what was placed. Outdoors rooms (half their sound flies out) get no reverb. The plate reverb cannot play every room (its shortest T30 is about 0.6 s, and very hard rooms are louder than its loudest): what it cannot reach is said in the room\'s notes and the proof marks it limited. ' + OWN_LEVELS + ' A rerun that would leave an indoor room it cannot read without its reverb is refused (INVALID_ARGUMENT), keeping the earlier volumes; a volume no priority can put above one already there, or one that cannot be spawned, is SPAWN_FAILED, and a Reverb Effect that cannot be saved SAVE_FAILED, each putting back what the call wrote.',
    topics: ['acoustics for a level', 'make rooms sound right', 'reverb for every room', 'room reverb zones', 'audio volumes for a building', 'realistic reverb', 'cave reverb', 'sound insulation between rooms'],
    whenToUse: [
      'A level\'s rooms, halls, corridors or caves should each sound like their size and materials.',
      'Placing Audio Volumes with reverbs and interior settings for a whole building at once.',
    ],
    whenNotToUse: [
      'Only reading one spot\'s decay: use analyze_acoustics.',
      'Checking volumes already placed: use audit_acoustics.',
    ],
    inputProps: { ...REGION_INPUTS, prefix: { type: 'string', description: 'Names the volumes and reverbs this compile owns (default Acoustics; letters, digits and underscores, else INVALID_ARGUMENT); a rerun with the same prefix replaces them.' }, folder: { type: 'string', description: `Where the Reverb Effects go (default /Game/Audio/Acoustics/<the map's name>). A Reverb Effect already at an output's path that this compile did not make in this map is refused (ASSET_EXISTS), and one of its own with unsaved changes too (UNSAVED_CHANGES). ${OUTPUT_PATH}` } },
    required: ['center', 'size'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'compile_acoustics', center: { x: 0, y: 0, z: 200 }, size: { x: 2400, y: 1200, z: 500 } },
    exampleOutput: {
      success: true, message: '2 rooms read (2 indoors); 2 Audio Volumes placed with reverbs fitted to the engine\'s own reverb; proof pass (0 rules missed, 0 at the plate reverb\'s reach).',
      volumes: ['Acoustics_Room0', 'Acoustics_Room1'], reverbEffects: ['/Game/Audio/Acoustics/RE_Acoustics_Room0.RE_Acoustics_Room0', '/Game/Audio/Acoustics/RE_Acoustics_Room1.RE_Acoustics_Room1'],
      rooms: [{ room: 0, volumeM3: 180, t30: [2.1, 2.0, 1.8, 1.6, 1.3, 0.9], reverb: { decayTime: 1.9, volume: 0.62 } }], cellSize: 25, portals: 3,
      proof: { verdict: 'pass', limited: 0, rules: [{ rule: 'decay', room: 0, pass: true, detail: 'Acoustics_Room0 plays T30 1.69 s; the room\'s is 1.70 s (0.6% off)' }] },
    },
    outputProps: {
      volumes: { type: 'array', items: { type: 'string' }, description: 'The Audio Volumes placed, by label.' },
      reverbEffects: { type: 'array', items: { type: 'string' }, description: 'The Reverb Effects written, one a room.' },
      removed: { type: 'number', description: 'Volumes an earlier compile with this prefix had placed that the editor destroyed, once the new ones stood.' },
      notRemoved: { type: 'array', items: { type: 'string' }, description: 'Labels of earlier volumes the editor would not destroy: they stay beside the new ones.' },
      rooms: { type: 'array', items: ROOM, description: 'Every room read.' },
      cellSize: { type: 'number', description: 'The air grid\'s cell in cm.' },
      yaw: { type: 'number', description: 'The region\'s turn in degrees.' },
      portals: { type: 'number', description: 'Openings between rooms and to the outside.' },
      seconds: { type: 'number', description: 'How long reading the rooms took.' },
      proof: RULES,
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back.' },
    },
    outputRequired: ['rooms', 'proof'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'audit_acoustics', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    editorStates: ['edit'],
    summary: 'Check that a level\'s Audio Volumes make its rooms sound like themselves: the region is read as rooms, traced and the plate reverb fitted as compile_acoustics does, and each room\'s volumes are judged by listening to the engine\'s own reverb for each volume\'s Reverb Effect: coverage (95% of the room\'s air under a volume with a reverb), conflict (no spot under two top-priority volumes with different reverbs or wet levels), decay (the mid-band T30 it plays within 5% of the room\'s, the just noticeable difference), high (high over mid decay within 10%), balance (early over late within 2 dB), level (wet within 2 dB of the room\'s reflected sound, both over the direct sound at 1 m), delay (first reflection within 2 ms), insulation (exterior volume within 1.5 dB and low-pass within a third of an octave of what the walls and openings give). A rule missed only as far as the plate\'s own best fit misses it is marked limit (verdict limited). ' + OWN_LEVELS + ' Reads only.',
    topics: ['check room reverb', 'are the audio volumes right', 'audit acoustics', 'does this room sound right'],
    whenToUse: ['Checking hand-placed or older Audio Volumes and reverbs against the rooms they cover.'],
    whenNotToUse: ['Placing them: use compile_acoustics.'],
    inputProps: REGION_INPUTS,
    required: ['center', 'size'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_acoustics', center: { x: 0, y: 0, z: 200 }, size: { x: 2400, y: 1200, z: 500 } },
    exampleOutput: { success: true, message: '2 rooms read (2 indoors); audit fail: 1 rules missed, 0 at the plate reverb\'s reach.', rooms: [{ room: 0, volumeM3: 180 }], audit: { verdict: 'fail', limited: 0, rules: [{ rule: 'decay', room: 1, pass: false, detail: 'Hall plays T30 2.40 s; the room\'s is 1.10 s (118.2% off)' }] } },
    outputProps: { rooms: { type: 'array', items: ROOM, description: 'Every room read.' }, cellSize: { type: 'number' }, yaw: { type: 'number' }, portals: { type: 'number' }, seconds: { type: 'number' }, audit: RULES },
    outputRequired: ['rooms', 'audit'],
  }),
];
