/**
 * Soundscape records: a level's ambience placed by a 0-1 program (CP-SAT) over listeners standing on its floors, each
 * layer held to a band of levels in its zone and under a quiet level elsewhere, under a voice budget, as the engine
 * hears it (attenuation curve, cull at reach, occlusion trace, Audio Volume interior and exterior volumes).
 * Native Domains/Audio/Soundscape (McpSoundscape, McpSoundscapeHandlers).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';
import { REGION_INPUTS } from './room-acoustics.js';
import { OUTPUT_PATH, OWN_LEVELS } from './refusals.js';

const VECTOR = { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, required: ['x', 'y', 'z'] };
const LAYER = {
  type: 'object',
  additionalProperties: false,
  properties: {
    name: { type: 'string', description: 'The layer (wind, hum, water...).' },
    sound: { type: 'string', description: 'The looping sound its emitters play (Sound Wave, Sound Cue or MetaSound source); none there is ASSET_NOT_FOUND, and one outside the caller\'s paths PATH_NOT_PERMITTED.' },
    anchors: { type: 'string', description: 'Emitters stand on and above actors whose label, name, tags or class contain this (never an emitter a soundscape or sweetener compile placed); left out, anywhere in the air at emitterHeight over the floors. None in the region matching is NO_ANCHORS.' },
    zone: { type: 'string', enum: ['all', 'inside', 'outside', 'near'], description: 'Where it should be heard: everywhere (default), in rooms, under open sky, or within near cm of its anchors.' },
    near: { type: 'number', minimum: 0, maximum: 200000, description: 'With zone near: cm from the anchors\' bounds (default 1000).' },
    heard: { type: 'object', additionalProperties: false, properties: { minDb: { type: 'number', minimum: -80, maximum: 20 }, maxDb: { type: 'number', minimum: -80, maximum: 20 } }, description: 'The band of levels in its zone, dB re one emitter at volume 1 inside its radius, each -80 to 20 (default -12 to 0).' },
    quietDb: { type: 'number', minimum: -80, maximum: 20, description: 'The level it should stay under outside its zone, at most minDb (default -30).' },
    radius: { type: 'number', minimum: 0, maximum: 100000, description: 'The attenuation\'s inner radius, cm (default 200).' },
    falloff: { type: 'number', minimum: 100, maximum: 200000, description: 'The attenuation\'s falloff distance, cm (default 1500); an emitter is a voice within radius + falloff.' },
    volumes: { type: 'array', minItems: 1, maxItems: 8, items: { type: 'number', minimum: 0.01, maximum: 4 }, description: 'The volume multipliers an emitter may take, 1 to 8 of them, each 0.01 to 4 (default 1, 0.71, 0.5, 0.35, 0.25).' },
    occlusion: { type: 'boolean', description: 'The engine\'s occlusion trace applies (default true).' },
    occlusionVolume: { type: 'number', minimum: 0, maximum: 1, description: 'Volume when occluded (default 0.35).' },
    occlusionLpf: { type: 'number', minimum: 0, maximum: 20000, description: 'Low-pass when occluded, Hz (default 2000).' },
    ambientZones: { type: 'boolean', description: 'The Audio Volumes\' interior and exterior volumes apply (default true; a sound class is made when the sound\'s own says otherwise).' },
    share: { type: 'number', minimum: 0, maximum: 1, description: 'Share of its zone\'s listeners to hold within the band (default 0.95).' },
  },
  required: ['name', 'sound'],
};
const INPUT = {
  center: { ...VECTOR, description: 'The region\'s centre, cm.' },
  size: { ...VECTOR, description: 'The region\'s size, cm: the level part to fill, with air around it.' },
  yaw: { type: 'number', description: 'The region\'s yaw, degrees (default the walls\' own).' },
  cellSize: { type: 'number', description: 'Air cell, cm (default from the region\'s size); a region of more than 6 million cells is refused (INVALID_ARGUMENT).' },
  mergeRatio: REGION_INPUTS.mergeRatio,
  minRoomVolume: REGION_INPUTS.minRoomVolume,
  layers: { type: 'array', items: LAYER, description: 'The ambience layers (up to 16). Two of one name (case aside), a zone near with no anchors, or a band, quiet level or near field it cannot hold is refused (INVALID_ARGUMENT).' },
  voiceBudget: { type: 'integer', minimum: 1, maximum: 64, description: 'Most emitters within reach of any listener (default 6).' },
  listenerHeight: { type: 'number', minimum: 50, maximum: 300, description: 'Ear height over the floor, cm (default 170).' },
  listenerSpacing: { type: 'number', minimum: 50, maximum: 2000, description: 'Listener lattice, cm (default 200). A region with no floor to stand a listener on is NO_LISTENERS; more than 20000 listeners, or more listener pairs than are heard (with the emitters an audit hears, or the spots a compile weighs), is INVALID_ARGUMENT.' },
  candidateSpacing: { type: 'number', minimum: 100, maximum: 5000, description: 'Candidate emitter lattice, cm (default 400). A layer with no candidate spot in its zone is NO_CANDIDATES; more than 4000 spots, or more emitter-listener terms than the program holds, is INVALID_ARGUMENT.' },
  emitterHeight: { type: 'number', minimum: 0, maximum: 2000, description: 'Height of air emitters over the floor, cm (default 250).' },
  seconds: { type: 'number', minimum: 1, maximum: 300, description: 'CP-SAT time limit, s, shared by its phases (default 20); no placement found within it is TIMEOUT.' },
  prefix: { type: 'string', description: 'Names and tags this soundscape\'s actors (default Soundscape; an empty one is INVALID_ARGUMENT); a recompile with it replaces them.' },
};
const COMPILE_INPUT = { ...INPUT, folder: { type: 'string', description: `Where the attenuations and sound classes go, under a folder named by the prefix (default /Game/Audio/Soundscape/<open map>, the map's package path with / as _). ${OUTPUT_PATH}` } };
const RULES = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'verdict, listeners, maxVoices, layers [{name, emitters, zoneListeners, covered, leaking, medianDb}], rules [{rule, pass, detail}]: coverage:<layer>, leakage:<layer>, voices, emitters, and on a compile solver and model.' };

export const SOUNDSCAPE_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'compile_soundscape', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    summary: 'Place a level\'s ambience: listeners stand at ear height over every floor of a region (its air read as rooms and outside, on the navmesh when there is one), and each layer has candidate emitter spots (in the air of its zone, or on its anchor actors) and a few volumes to choose from. What a listener hears of an emitter is what the engine gives it: the attenuation\'s own curve, its cull at the attenuation\'s reach (a voice), its occlusion trace from the sound, and the Audio Volumes\' interior and exterior volumes by the engine\'s rules. Intensities add, so a layer\'s level is linear in which emitters play, and CP-SAT solves the 0-1 program: the most listeners in each layer\'s zone within its band of levels, then the fewest above its quiet level elsewhere, then the fewest emitters, with at most voiceBudget emitters within reach of any listener. Writes Ambient Sounds with an attenuation per layer (and a sound class where the Audio Volumes must apply; one with unsaved changes (UNSAVED_CHANGES), made by hand or by another prefix\'s or map\'s compile, or used by anything but this soundscape\'s emitters (ASSET_EXISTS), is refused before anything is written, as is a placement of no emitter (NO_PLACEMENT); a compile refused after that (an asset that cannot be saved, SAVE_FAILED, or an emitter that cannot be placed, SPAWN_FAILED) puts each back as it was before the call), then hears the placed actors again for the proof: coverage and leakage per layer, the voice budget, the solver\'s optimum, and the program\'s prediction against what the actors give. CP-SAT solves on a worker, so the editor is not held for its seconds; the level or its current level changed meanwhile (NO_WORLD), or a layer\'s sound deleted or reloaded (ASSET_NOT_FOUND), refuses the compile before anything is written. ' + OWN_LEVELS + ' A build without CP-SAT is SOLVER_UNAVAILABLE, and a program CP-SAT proves has no placement NO_PLACEMENT.',
    topics: ['place ambient sounds', 'ambience layout', 'soundscape design', 'ambient emitter placement', 'voice budget', 'where to put ambient sound actors'],
    whenToUse: ['Filling a level or area with ambience layers that should be heard at the right level where players stand, and not elsewhere.'],
    whenNotToUse: ['One ambient sound at a known spot: use create_ambient_sound.', 'Reverb for rooms: use compile_acoustics.', 'Checking placed ambience: use audit_soundscape.'],
    inputProps: COMPILE_INPUT,
    required: ['center', 'size', 'layers'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'compile_soundscape', center: { x: 0, y: 0, z: 200 }, size: { x: 4000, y: 3000, z: 800 }, layers: [{ name: 'Wind', sound: '/Game/Audio/Wind_Loop', zone: 'outside', heard: { minDb: -18, maxDb: -6 } }, { name: 'Hum', sound: '/Game/Audio/Machine_Hum', anchors: 'Generator', zone: 'near', near: 600, heard: { minDb: -12, maxDb: 0 } }], voiceBudget: 4 },
    exampleOutput: { success: true, message: 'Placed 7 emitters for 2 layers (proof passes)', listeners: 412, emitters: [{ actor: 'Soundscape_Wind_01', layer: 'Wind', volume: 0.71 }], solver: { status: 'optimal' }, proof: { verdict: 'pass', maxVoices: 4 } },
    outputProps: {
      listeners: { type: 'number', description: 'Listeners standing in the region.' },
      onNavmesh: { type: 'boolean', description: 'Listeners were kept to the navmesh.' },
      rooms: { type: 'number', description: 'Rooms the air was read as.' },
      emitters: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each placed Ambient Sound: actor, layer, location, volume.' },
      assets: { type: 'array', items: { type: 'string' }, description: 'The attenuations and sound classes written.' },
      removed: { type: 'number', description: 'Emitters of an earlier compile with this prefix that the editor destroyed, once the new ones stood.' },
      notRemoved: { type: 'array', items: { type: 'string' }, description: 'Labels of earlier emitters the editor would not destroy: they stay beside the new ones.' },
      solver: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'status (optimal or feasible), objective, bound, seconds, candidates, variables, constraints.' },
      proof: RULES,
      verdict: { type: 'string', description: 'pass or fail.' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back.' },
    },
    outputRequired: ['emitters', 'proof'],
  }),
  buildCoreRecord({
    parentTool: 'manage_audio', action: 'audit_soundscape', dispatchAction: 'manage_audio', domain: 'audio', family: 'authoring',
    editorStates: ['edit'],
    summary: 'Check a level\'s ambience against its layers: listeners stand over the region\'s floors as compile_soundscape stands them, and the Ambient Sounds tagged with the prefix are heard as the engine plays them (each component\'s own attenuation, volume, occlusion and sound class, the Audio Volumes; one that does not start by itself, Auto Activate off, is a note, not a voice): each layer within its band for its share of its zone, under its quiet level elsewhere, and no listener within reach of more emitters than the voice budget. ' + OWN_LEVELS + ' Reads only.',
    topics: ['check ambience levels', 'audit ambient sounds', 'ambience coverage', 'too many ambient voices'],
    whenToUse: ['Checking placed or hand-moved ambience against the levels each layer should be heard at.'],
    whenNotToUse: ['Placing it: use compile_soundscape.'],
    inputProps: INPUT,
    required: ['center', 'size', 'layers'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_soundscape', center: { x: 0, y: 0, z: 200 }, size: { x: 4000, y: 3000, z: 800 }, layers: [{ name: 'Wind', sound: '/Game/Audio/Wind_Loop', zone: 'outside', heard: { minDb: -18, maxDb: -6 } }] },
    exampleOutput: { success: true, message: 'Soundscape audit passes (0 rules missed)', audit: { verdict: 'pass' } },
    outputProps: {
      listeners: { type: 'number', description: 'Listeners standing in the region.' },
      onNavmesh: { type: 'boolean', description: 'Listeners were kept to the navmesh.' },
      rooms: { type: 'number', description: 'Rooms the air was read as.' },
      audit: RULES,
      verdict: { type: 'string', description: 'pass or fail.' },
    },
    outputRequired: ['audit'],
  }),
];
