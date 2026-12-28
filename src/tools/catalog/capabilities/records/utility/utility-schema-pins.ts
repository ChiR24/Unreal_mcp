// Input types and descriptions are keyed by field name. Outputs use output-glossary.ts:
// a field with the same name need not have the same type on both sides.

import { PROSE_MAX_LENGTH } from '../../constants.js';
import type { JsonObject } from '../../model.js';

/** Field names whose JSON-Schema type is `boolean` on the wire. */
export const BOOLEAN_FIELDS = new Set([
  'enabled', 'enable', 'replicated', 'reliable', 'withValidation', 'alwaysRelevant',
  'onlyRelevantToOwner', 'usePushModel', 'enablePrediction', 'replicateMovement',
  'autoPlay', 'looping', 'save', 'muted', 'voiceEnabled', 'executeTravel', 'systemWide', 'makeDefault',
  'indefinite', 'bypass', 'applyToChildren', 'applyEQ', 'spatialize', 'replace',
  // Legacy input-mapping modifier flags. The native handler reads these with
  // TryGetBoolField (McpInputLegacyMappings.cpp), so
  // publishing them as strings made a schema-valid boolean unrepresentable.
  'shift', 'ctrl', 'alt', 'cmd',
  'smoothing', 'all', 'oneShot',
  'enableReverbSend', 'useOwnerNetRelevancy',
]);

/** Field names whose JSON-Schema type is `number` on the wire. */
export const NUMBER_FIELDS = new Set([
  'volume', 'pitch', 'startTime', 'fadeTime', 'fadeInTime', 'fadeOutTime',
  'targetVolume', 'innerRadius', 'falloffDistance', 'dopplerIntensity',
  'occlusionVolumeScale', 'occlusionFilterScale', 'occlusionInterpolationTime',
  'netUpdateFrequency', 'minNetUpdateFrequency', 'netPriority', 'netCullDistanceSquared', 'smoothingRate',
  'priority', 'serverPort', 'respawnDelay', 'teamIndex', 'scale', 'lowPassFilterFrequency',
  'loopCount', 'delay', 'childIndex', 'pitchAdjuster', 'eqPriority', 'lowFrequency', 'lowGain',
  'midFrequency', 'midGain', 'highMidFrequency', 'highMidGain', 'highFrequency', 'highGain',
  'density', 'diffusion', 'gain', 'gainHF', 'decayTime', 'decayHFRatio', 'lfeBleed',
  'voiceCenterChannelVolume', 'micInputGain', 'noiseGateThreshold', 'silenceDetectionThreshold', 'sampleRate',
  'maxSeconds', 'volumeAdjuster', 'reverbDistanceMin', 'reverbDistanceMax', 'reverbWetLevelMin', 'reverbWetLevelMax',
]);

/** Field names that are whole numbers on the wire, with the bounds their handler holds (each is cast to int32). */
export const INTEGER_FIELDS: Readonly<Record<string, { minimum: number; maximum?: number }>> = {
  maxPlayers: { minimum: 1 },
  controllerId: { minimum: -1 },
  playerIndex: { minimum: 0 },
  localPlayerNum: { minimum: 0, maximum: 255 },
};

/**
 * Three-number vectors. Declared as arrays so both gateways convert an {x, y, z}
 * (or {pitch, yaw, roll}) object into the array before validation; a free object
 * with no declared keys could not be converted the other way, so [x, y, z] was refused.
 */
export const VECTOR_FIELDS = new Set(['location', 'rotation', 'size']);

/** Field names whose JSON-Schema type is `array`. */
export const ARRAY_FIELDS = new Set(['targetVoices', 'inputs']);

/** String fields that carry prose, so they may run past the default string length (DEFAULT_STRING_MAX_LENGTH). */
export const PROSE_FIELDS = new Set(['spokenText']);

/**
 * Real descriptions for fields whose bare names read as placeholder text.
 * Descriptions are the one place the caller can learn what a value means
 * without reading the native handler, so echoing the field name is content-free
 * (the MCPBB-091 defect class).
 */
export const FIELD_DESCRIPTIONS: Readonly<Record<string, string>> = {
  name: 'Name of the asset, actor or mapping to create, or of the mapping to remove.',
  actionName: 'Legacy input action name. Overrides name when both are supplied.',
  key: 'Input key name, e.g. SpaceBar, W, LeftMouseButton.',
  shift: 'Whether the Shift modifier must be held.',
  ctrl: 'Whether the Ctrl modifier must be held.',
  alt: 'Whether the Alt modifier must be held.',
  cmd: 'Whether the Cmd modifier must be held.',
  axisName: 'Legacy input axis name. Overrides name when both are supplied.',
  scale: 'Axis scale value.',
  actorName: 'Target actor label or name in the current level.',
  assetPath: 'Canonical /Game asset path.',
  attachPointName: 'Socket or bone name to attach the sound to.',
  attenuationPath: 'Canonical /Game SoundAttenuation asset path.',
  attenuationShape: 'Attenuation shape (Sphere, Capsule, Box, Cone).',
  autoPlay: 'Whether the sound plays now and again every time the game starts (default true); false leaves starting it to a Blueprint.',
  componentName: 'Name of the component to create or address.',
  concurrencyPath: 'Canonical /Game SoundConcurrency asset path.',
  defaultValue: 'Default value for the input.',
  dopplerIntensity: 'Doppler pitch-shift strength (default 1, the normal shift; 0 turns the shift off; negative is refused).',
  smoothing: 'Smooth the Doppler pitch change instead of applying it each frame (default false).',
  effectType: 'Source effect preset class or short name.',
  enable: 'Whether the feature is enabled.',
  enableReverbSend: 'Whether the sound sends to reverb (left out, it stays as it is).',
  enabled: 'Whether the feature is enabled.',
  fadeInTime: 'Fade-in duration in seconds.',
  fadeOutTime: 'Fade-out duration in seconds.',
  fadeTime: 'Fade duration in seconds.',
  fadeType: 'Fade curve type (FadeTo, FadeIn, FadeOut).',
  falloffDistance: 'Distance over which attenuation falls off, in centimetres.',
  falloffMode: 'Attenuation falloff curve: Linear (the default), Logarithmic, Inverse or NaturalSound.',
  innerRadius: 'Inner radius of full volume, in centimetres: a Box shape takes it as its half-size on every axis, a Capsule as its radius (half height at least that), a Sphere or Cone as its radius.',
  inputName: 'Graph input name.',
  inputType: 'Graph input data type (Float, Int32, Bool, String, Trigger, Audio).',
  location: 'World location as [x, y, z] (an {x, y, z} object is accepted).',
  looping: 'Whether playback loops.',
  oneShot: 'Whether the MetaSound is a one-shot source that ends when On Finished fires; false is a continuous source the engine virtualizes like a loop.',
  lowPassFilterFrequency: 'Low-pass filter cutoff frequency in Hz.',
  maxSeconds: 'Longest the measurement runs, in seconds of the audio device\'s clock (default 5, 0.2 to 20). A sound that ends sooner ends it then; looping sounds, music and MetaSounds that never trigger On Finished play until this.',
  mixName: 'Sound Mix name.',
  nodeClassName: 'Node class name; short names such as Sine resolve against the MetaSound registry (UE.Sine.Audio).',
  nodeType: 'Node type or class short name.',
  occlusionFilterScale: 'Low-pass filter scale applied while occluded (0-1).',
  occlusionInterpolationTime: 'Seconds to interpolate occlusion changes.',
  occlusionVolumeScale: 'Volume scale applied while occluded (0-1).',
  outputName: 'Graph output name.',
  outputType: 'Graph output data type.',
  parentClass: 'Parent class path or short name.',
  path: 'Canonical /Game folder for the created asset.',
  pitch: 'Pitch multiplier.',
  reverbDistanceMax: 'Distance at which the reverb wet level reaches its maximum.',
  reverbDistanceMin: 'Distance at which the reverb send starts.',
  reverbEffect: 'Canonical /Game ReverbEffect asset path.',
  reverbWetLevelMax: 'Maximum reverb wet level (0-1).',
  reverbWetLevelMin: 'Minimum reverb wet level (0-1).',
  rotation: 'World rotation in degrees as [pitch, yaw, roll] (a {pitch, yaw, roll} object is accepted).',
  save: 'Persist the created or modified asset to disk.',
  size: 'Reverb zone box size in centimetres as [x, y, z] (default 500 each; an {x, y, z} object is accepted).',
  soundClassName: 'Sound Class name.',
  soundClassPath: 'Canonical /Game SoundClass asset path.',
  soundCue: 'Sound cue.',
  soundName: 'Actor label/name or AudioComponent name of the playing sound.',
  soundPath: 'Canonical /Game sound asset path (SoundWave, SoundCue or MetaSound).',
  sourceNodeId: 'Source graph node id.',
  nodeId: 'Graph node id (the id add_node returned, or one from get_metasound_graph).',
  nodeIds: 'Several graph node ids, in place of nodeId.',
  sourceOutputName: 'Output pin name on the source node.',
  spatialization: 'Spatialization algorithm: Default (the panner) or Binaural (HRTF). Left unchanged when omitted.',
  speakerPath: 'Canonical /Game DialogueVoice asset path of the speaker.',
  startTime: 'Playback start offset in seconds.',
  targetInputName: 'Input pin name on the target node.',
  targetNodeId: 'Target graph node id.',
  targetVolume: 'Target volume multiplier (0-1).',
  volume: 'Volume multiplier.',
  volumeAdjuster: 'Volume multiplier applied by the mix modifier.',
  wavePath: 'Canonical /Game SoundWave asset path.',
  all: 'Also act on every sound the editor and a running Play In Editor game play, game music included (default false: only the 2D sounds play_sound started). Stop silences every audio device; pause and resume take soundPath to narrow it to one sound.',
  applyEQ: 'Whether the mix applies its EQ (default true).',
  applyToChildren: 'Whether the modifier also applies to the child sound classes (default true).',
  bypass: 'Add the effect bypassed (default false).',
  childIndex: 'Input pin of the source node that receives the target (default 0); missing pins are added up to the node maximum.',
  decayHFRatio: 'Reverb high-frequency to mid-frequency decay time ratio (0.1 to 2, default 0.83).',
  decayTime: 'Reverb decay time in seconds (0.1 to 20, default 1.49).',
  delay: 'Delay in seconds, for a delay node.',
  density: 'Reverb modal density (0 to 1).',
  diffusion: 'Reverb echo density (0 to 1).',
  distanceAlgorithm: 'Distance falloff curve: Linear, Logarithmic, Inverse or NaturalSound. Left unchanged when omitted.',
  effectPresetPath: 'Canonical /Game source effect preset asset to add; an alternative to effectType.',
  eqPriority: 'EQ priority of the mix; the active mix with the highest priority supplies the EQ.',
  eqSettings: 'Four-band EQ as {frequencyCenter0..3, gain0..3, bandwidth0..3}; a missing key keeps its value.',
  gain: 'Reverb master volume (0 to 1, default 0.32).',
  gainHF: 'Reverb high-frequency gain (0 to 1, default 0.89).',
  gender: 'Grammatical gender of the voice: Masculine, Feminine or Neuter (default Masculine).',
  highFrequency: 'Centre frequency of EQ band 3 in Hz.',
  highGain: 'Linear gain of EQ band 3 (0 to 4).',
  highMidFrequency: 'Centre frequency of EQ band 2 in Hz.',
  highMidGain: 'Linear gain of EQ band 2 (0 to 4).',
  indefinite: 'Whether a looping node loops forever (default true); false plays loopCount extra times.',
  lfeBleed: 'Share of the sound sent to the LFE channel (0 to 1).',
  localizationKeyFormat: 'Localization key format of the context (default {ContextHash}).',
  loopCount: 'Extra plays of a looping node when indefinite is false.',
  lowFrequency: 'Centre frequency of EQ band 0 in Hz.',
  lowGain: 'Linear gain of EQ band 0 (0 to 4).',
  midFrequency: 'Centre frequency of EQ band 1 in Hz.',
  midGain: 'Linear gain of EQ band 1 (0 to 4).',
  pitchAdjuster: 'Pitch multiplier applied by the mix modifier.',
  plurality: 'Grammatical number of the voice: Singular or Plural (default Singular).',
  replace: 'Swap the context this speaker already has with these same listeners (its sound and key format) instead of refusing with CONTEXT_EXISTS (default false).',
  soundWavePath: 'Canonical /Game SoundWave asset spoken in this context.',
  spatialize: 'Whether the sound is spatialized (default true).',
  spokenText: 'Transcript of the spoken line.',
  targetVoices: 'Canonical /Game DialogueVoice asset paths the line is spoken to.',
  voiceCenterChannelVolume: 'Share of the sound sent to the centre speaker (0 to 1).',
  maxPlayers: 'Max players.',
  interfaceType: 'Online subsystem name: Null (LAN and local play), Steam, EOS, ... Its OnlineSubsystem<Name> plugin must be enabled; LAN (use Null) and Utils (a helper module) are refused.',
  splitScreenType: 'Split-screen layout name: None (off), TwoPlayer_Horizontal, TwoPlayer_Vertical, ThreePlayer_FavorTop, ThreePlayer_FavorBottom, ThreePlayer_Vertical, ThreePlayer_Horizontal, FourPlayer_Grid, FourPlayer_Vertical or FourPlayer_Horizontal.',
  controllerId: 'Controller id.',
  playerIndex: 'Player index.',
  serverPort: 'Game port, a whole number (engine default 7777). configure_lan_play takes 1024 to 65535; a join without it uses the project default port.',
  mapName: 'Map name.',
  travelOptions: 'Extra URL options appended to the travel URL, such as Name=Player1 or ?Team=2.',
  executeTravel: 'Execute travel.',
  serverAddress: 'IP address, or host name with a dot in it, of the server to join, such as 127.0.0.1 (not localhost; no port, which goes in serverPort).',
  voiceEnabled: 'Whether voice chat is on. settings writes the startup switches [Voice] bEnabled and [OnlineSubsystem] bHasVoiceEnabled; enable answers NOT_SUPPORTED.',
  playerName: 'Player name.',
  targetPlayerId: 'Target player id.',
  muted: 'Muted.',
  localPlayerNum: 'Local player num.',
  systemWide: 'System wide.',
  blueprintPath: 'Blueprint path (canonical /Game asset path).',
  propertyName: 'Property name.',
  replicated: 'Whether the variable replicates (default true).',
  condition: 'Condition.',
  netUpdateFrequency: 'Net update frequency.',
  minNetUpdateFrequency: 'Min net update frequency.',
  netPriority: 'Net priority.',
  dormancy: 'Dormancy.',
  spatiallyLoaded: 'Spatially loaded.',
  netLoadOnClient: 'Net load on client.',
  functionName: 'Function name.',
  rpcType: 'Rpc type.',
  reliable: 'Reliable.',
  withValidation: 'With validation.',
  inputs: 'RPC parameters, each {name, type}.',
  ownerActorName: 'Owner actor name.',
  isAutonomousProxy: 'Whether autonomous proxy applies.',
  netCullDistanceSquared: 'Net cull distance squared.',
  useOwnerNetRelevancy: 'Use owner net relevancy.',
  alwaysRelevant: 'Always relevant (default true).',
  onlyRelevantToOwner: 'Only relevant to its owner (default true).',
  repNotifyFunc: 'Rep notify func.',
  usePushModel: 'false clears each replicated variable\'s PushModel entry; true is refused (push model is set for the whole project).',
  enablePrediction: 'Whether prediction applies.',
  smoothingRate: 'Smoothing rate.',
  dataType: 'Data type.',
  variableName: 'Variable name.',
  networkSmoothingMode: 'Network smoothing mode.',
  networkMaxSmoothUpdateDistance: 'Network max smooth update distance.',
  networkNoSmoothUpdateDistance: 'Network no smooth update distance.',
  maxClientRate: 'Max client rate.',
  maxInternetClientRate: 'Max internet client rate.',
  netServerMaxTickRate: 'Net server max tick rate.',
  role: 'Role.',
  replicateMovement: 'Replicate movement (default true).',
  valueType: 'What the action carries, in any case: digital (pressed or not, the default), axis1d (a trigger, one direction), axis2d (a stick, the mouse, movement) or axis3d.',
  priority: 'Priority.',
  contextPath: 'Context path (canonical /Game asset path).',
  actionPath: 'Action path (canonical /Game asset path).',
  triggerType: 'An Enhanced Input trigger, with or without its InputTrigger prefix and with its default settings: Pressed (once, as the key goes down), Released, Down (every frame it is held), Hold, HoldAndRelease, Tap, Pulse or ChordAction, or another trigger class by its name.',
  modifierType: 'An Enhanced Input modifier, with or without its InputModifier prefix and with its default settings: Negate (S against W), SwizzleAxis (a key onto the Y axis of an axis2d action), DeadZone (a stick), Scalar, ScaleByDeltaTime, Smooth, ResponseCurveExponential, FOVScaling or ToWorldSpace, or another modifier class by its name. One a call.',
  replaceKey: 'A key the action is already mapped to: its mapping moves to key (the remap of a control), keeping its triggers and modifiers unless triggerType or modifierType is sent, and that key stops firing the action. A key the action is not mapped to fails NOT_FOUND and lists the keys it is.',
  defaultPawnClass: 'What a player starts as, a pawn: a class path or a Blueprint path.',
  playerControllerClass: 'The PlayerController to use: a class path or a Blueprint path.',
  gameStateClass: 'The GameState to use: a class path or a Blueprint path.',
  playerStateClass: 'The PlayerState to use: a class path or a Blueprint path.',
  hudClass: 'The HUD to use: a class path or a Blueprint path.',
  gameModeBlueprint: 'The game mode Blueprint, by its path; blueprintPath says the same.',
  pawnClass: 'Pawn class.',
  bDelayedStart: 'Whether delayed start applies.',
  makeDefault: 'Also make this game mode the project default game mode (DefaultEngine.ini); default false changes only the class on this game mode.',
  respawnDelay: 'Respawn delay.',
  teamIndex: '1-based team number; sets the PlayerStart tag TeamN (the engine picks no start by team; a game mode must read the tag). Give it or playerStartTag.',
  spectatorClass: 'Spectator class.',
  playerStartName: 'Label or name of the PlayerStart in the open level; optional only when the level has exactly one.',
  playerStartTag: 'Tag to set on the PlayerStart (PlayerStartTag); give it or teamIndex.',
  micInputGain: 'Microphone input gain as a linear multiplier, 0 to 10 (console variable voice.MicInputGain, default 1).',
  noiseGateThreshold: 'Noise gate threshold in linear amplitude, 0 to 1: quieter input is sent as silence (voice.MicNoiseGateThreshold).',
  silenceDetectionThreshold: 'Silence detection threshold in linear amplitude, 0 to 1: below it no voice packet is sent (voice.SilenceDetectionThreshold).',
  sampleRate: 'VoIP sample rate in Hz, 16000 or 24000 (Audio settings VoiPSampleRate).',
  action: 'Action.',
};

/**
 * A described property whose JSON-Schema type is inferred from the field name.
 * The description is always the pinned string; a name missing from the map is a
 * gap in this module, so it throws rather than returning `undefined` (which
 * `JSON.stringify` would drop, shipping a contract with no description at all).
 */
export function property(name: string): JsonObject {
  const description = FIELD_DESCRIPTIONS[name];
  if (description === undefined) throw new TypeError(`utility field has no pinned description: ${name}`);
  if (BOOLEAN_FIELDS.has(name)) return { type: 'boolean', description };
  const whole = INTEGER_FIELDS[name];
  if (whole !== undefined) return { type: 'integer', ...whole, description };
  if (NUMBER_FIELDS.has(name)) return { type: 'number', description };
  if (VECTOR_FIELDS.has(name)) return { type: 'array', description, items: { type: 'number' }, minItems: 3, maxItems: 3 };
  if (name === 'eqSettings') {
    return {
      type: 'object',
      description,
      additionalProperties: true,
      'x-unreal-reflection-boundary': true,
    };
  }
  if (ARRAY_FIELDS.has(name)) return { type: 'array', description, items: {} };
  if (PROSE_FIELDS.has(name)) return { type: 'string', maxLength: PROSE_MAX_LENGTH, description };
  return { type: 'string', description };
}
