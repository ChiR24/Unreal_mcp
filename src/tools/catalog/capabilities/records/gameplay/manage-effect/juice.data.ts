/**
 * Game juice records (3 actions): compile_juice writes feedback bundles onto an Actor Blueprint, one
 * Juice_<Name>(Magnitude, Location) per event firing a Niagara burst, a camera shake, a hit pause and a sound, each
 * scaled by magnitude through a perceptual law, and proves them with audit_juice, which holds the compiled function
 * to its model call by call, and measure_juice, which measures it in the running game through the player's camera
 * and the main submix.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';

const T = 'manage_effect';
const F = 'effect';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const LOOK = {
  type: 'object',
  additionalProperties: false,
  description: 'The authored burst\'s look at burst scale 1, written into its system as user parameters (User.Juice*) a designer can retune there.',
  properties: {
    style: { type: 'string', enum: ['sparks', 'streaks', 'debris', 'ring', 'trails'], description: 'What the burst draws (default sparks): sparks (camera-facing sprites), streaks (sprites stretched along their motion, Scale Sprite Size by stretch under velocity-aligned sprites), debris (mesh pieces tumbling at spin, Update Mesh Orientation, size in cm across the mesh\'s widest side), ring (thrown flat from a small ring in the ground plane, Shape Location + Add Velocity from Point; spread is ignored) or trails (each spark sends location events to a second emitter that draws one ribbon per spark).' },
    mesh: { type: 'string', description: 'Debris only: the static mesh a piece draws (default /Engine/BasicShapes/Cube.Cube).' },
    stretch: { type: 'number', minimum: 1, maximum: 50, description: 'Streaks only: how many times longer than wide a streak is (default 4).' },
    spin: { type: 'number', minimum: 0, maximum: 7200, description: 'Debris only: how fast a piece tumbles, degrees per second about one tilted axis (default 540).' },
    particles: { type: 'integer', minimum: 1, maximum: 500, description: 'Particles thrown at once (default 36); a call throws this times the burst scale squared, so the density holds as it grows.' },
    speed: { type: 'number', minimum: 0, maximum: 10000, description: 'Their speed out of the cone, cm/s at full size (default 650); a call throws this times the burst scale.' },
    spread: { type: 'number', minimum: 0, maximum: 180, description: 'The largest angle off +Z a particle flies, degrees: Add Velocity in Cone\'s Cone Angle (default 180, every way).' },
    lifetime: { type: 'number', minimum: 0.05, maximum: 5, description: 'Seconds each lives (default 0.45).' },
    size: { type: 'number', minimum: 0.1, maximum: 200, description: 'A sprite\'s size, a debris piece\'s widest side or a trail\'s width, cm; a call scales it by the burst scale (default 8).' },
    drag: { type: 'number', minimum: 0, maximum: 50, description: 'Linear drag, 1/s (default 3).' },
    gravity: { type: 'number', minimum: -5000, maximum: 5000, description: 'Gravity along Z, cm/s^2 (default -980).' },
    color: { type: 'array', minItems: 3, maxItems: 4, items: { type: 'number', minimum: 0, maximum: 64 }, description: 'Linear [r, g, b] or [r, g, b, a] (default warm orange).' },
  },
} as const;
const EVENT = {
  type: 'object',
  additionalProperties: false,
  required: ['name'],
  properties: {
    name: { type: 'string', description: 'The event, an identifier unique in the bundle: Juice_<name> is the function a game calls.' },
    burst: { type: 'string', description: 'A Niagara system path for the burst to play instead of authoring one, or none. Left out, the burst is authored from look. A system that reads User.Magnitude gets the magnitude.' },
    look: LOOK,
    burstSize: { type: 'number', minimum: 0, maximum: 20, description: 'The burst\'s scale at magnitude 1 (default 1).' },
    shake: { type: 'number', minimum: 0, maximum: 4, description: 'Camera shake scale at magnitude 1; 0 for none (default 1).' },
    hitstop: { type: 'number', minimum: 0, maximum: 1000, description: 'Hit pause at magnitude 1, ms; 0 for none (default 90).' },
    sound: { type: 'string', description: 'Sound path played at the location (default none).' },
    loudness: { type: 'number', minimum: -40, maximum: 12, description: 'The sound\'s level at magnitude 1, dB (default 0).' },
    pitchDrop: { type: 'number', minimum: -12, maximum: 12, description: 'Semitones lower at magnitude 1: heavier hits sound deeper (default 2).' },
    pitchJitter: { type: 'number', minimum: 0, maximum: 12, description: 'Random semitones either way, for variety (default 1).' },
  },
} as const;

export const JUICE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_juice`, action: 'compile_juice', family: F,
    topics: ['game juice', 'game feel', 'hit feedback', 'impact feedback', 'screen shake', 'camera shake on hit', 'hit stop', 'hitstop', 'hit pause', 'freeze frame', 'impact vfx bundle', 'make hits feel punchy', 'feedback when something gets hit'],
    summary: 'Write feedback bundles onto an Actor Blueprint and prove them. Each event becomes Juice_<name>(Magnitude 0..1, Location), which fires its layers in the same frame: a Niagara burst at the location (pooled), a camera shake on the first player\'s camera, a hit pause (the world slowed to dilation, put back by JuiceRestore on a timer) and a sound. Magnitude drives each layer through the law that makes it feel in step: the burst\'s size by Stevens\' power law for area (m^(1/1.4)), the shake by trauma squared, the sound\'s amplitude by the sone scale (10 dB down for half as loud), the pause in proportion (none under a frame), and the pitch drops with weight, jittered for variety. Pauses never compound: the world is slowed once and the longer pause stands. Each burst left out is authored beside the Blueprint as NS_<Blueprint>_<event>: a Niagara system built module by module (no template): one CPU emitter (two for trails) whose Emitter State runs one loop, Spawn Burst Instantaneous throws User.JuiceCount particles, Initialize Particle sets lifetime, colour and a uniform sprite size, Add Velocity in Cone throws them at the look\'s speed and cone, then Particle State, Gravity Force, Drag and Solve Forces and Velocity, plus what the look\'s style adds (see look.style); every input is linked to the look\'s user parameters. The shake (unless shakeClass is given) is made beside the Blueprint, CS_<Blueprint>_Juice: Perlin noise, short, blending out to rest, one instance at a time. Every value is a Blueprint default a designer can edit. The proof is audit_juice. Refused: NOT_AN_ACTOR_BLUEPRINT, INVALID_ARGUMENT, SHAKE_NOT_MADE, BURST_NOT_AUTHORED, PIE_ACTIVE, NOT_FOUND; NO_RENDERER before anything is written when a burst is to be proved in an editor that does not render (-nullrhi), where Niagara runs no system.',
    whenToUse: ['Hits, landings, pickups or explosions should feel punchy: particles, screen shake, a freeze frame and a sound that all scale with how big the moment is.'],
    whenNotToUse: ['Checking one: audit_juice.', 'A melee moveset with frame data and its own hit pause: manage_combat compile_combat_feel.', 'Only a particle system: create_effect.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      events: { type: 'array', minItems: 1, maxItems: 16, items: EVENT, description: 'The events (default one, Hit, with an authored burst, a shake and a 90 ms pause).' },
      dilation: { type: 'number', minimum: 0.001, maximum: 1, description: 'World time dilation during a hit pause (default 0.05).' },
      shakeClass: { type: 'string', description: 'A CameraShakeBase class (or its Blueprint) to play instead of making one.' },
      shakeAngle: { type: 'number', minimum: 0, maximum: 45, description: 'The made shake\'s pitch and yaw at scale 1, degrees; roll is half (default 3).' },
      shakeOffset: { type: 'number', minimum: 0, maximum: 200, description: 'The made shake\'s movement at scale 1, cm (default 0).' },
      shakeFrequency: { type: 'number', minimum: 0.5, maximum: 60, description: 'The made shake\'s Perlin noise frequency (default 15).' },
      shakeDuration: { type: 'number', minimum: 0.05, maximum: 10, description: 'The made shake\'s length, s (default 0.35).' },
      shakeBlendOut: { type: 'number', minimum: 0, maximum: 10, description: 'The made shake\'s blend out to rest, s, at most its length (default 0.25).' },
    },
    required: ['blueprintPath'],
    effect: 'write', behavior: { idempotency: 'idempotent' }, latency: 'interactive', resources: 'medium', plugins: ['Niagara'],
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_juice on the class.' },
      shakeClass: { type: 'string', description: 'The shake class played; empty when no event shakes.' },
      madeShake: { type: 'boolean', description: 'The shake Blueprint was made or brought up to date.' },
      authoredBursts: { type: 'array', items: { type: 'string' }, description: 'The burst systems authored (made, or rebuilt in place).' },
      events: { type: 'array', items: { type: 'string' }, description: 'The functions a game calls, Juice_<name>.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
      functions: { type: 'array', items: { type: 'string' }, description: 'Functions it added.' },
    },
    exampleInput: { action: 'compile_juice', blueprintPath: '/Game/Gameplay/BP_Feedback', events: [{ name: 'Hit' }, { name: 'Explode', burstSize: 3, shake: 2, hitstop: 150 }] } }),
  buildRecord({ parentTool: T, id: `${T}.audit_juice`, action: 'audit_juice', family: F,
    topics: ['check game juice', 'is the camera shake too strong', 'hit stop too long', 'hit feedback check', 'does the hit pause restore time'],
    summary: 'Prove a juice bundle as the class holds it now (edited defaults included); the level is left as it was. Rules: tuning (a pause of at most 200 ms at full magnitude, a dilation of at most 0.25, pitch jitter of at most 3 semitones), wiring (PlayJuice, JuiceRestore and every Juice_<name> compiled), shake (played from C++: it moves the view, finishes, ends near rest and grows in proportion to its scale), conformance (a probe of the class placed out of the level\'s way has each Juice_<name> called at magnitudes 0 to 1 and held to the model: burst scale, shake scale, pause, volume, pitch inside its band, the burst\'s system, place and scale, the sound\'s volume and pitch, the world\'s dilation, the restore timer, and the dilation put back), immediate (the burst active and the pause in force when the call returns), burst (live particles six frames in, CPU emitters), flight (an authored burst\'s particles read back six frames in: as many as the call commanded, the throw the call set equal to the look\'s speed times the burst scale (a system\'s scale does not scale its particles\' velocity), each flying that throw once its drag and gravity are taken out, by speed and by distance out, inside its cone), look (the burst drawn as its style: the renderer it needs, streaks stretched by the look\'s ratio, debris at its size and tumbling, a ring\'s throws flat, trails fed by their sparks\' location events with one ribbon per spark), stacking (a light hit during a heavy pause neither compounds the dilation nor cuts it short; the shake plays one instance), variety (24 plays spread the pitch over half its band) and restored. Refused: NOT_A_JUICE_BUNDLE, PIE_ACTIVE, NOT_FOUND; NO_RENDERER for a bundle with a burst in an editor that does not render (-nullrhi), where Niagara runs no system.',
    whenToUse: ['A feedback bundle should be checked: does every layer fire, scale with magnitude, stay in a good range, and put time back after a hit pause.'],
    whenNotToUse: ['Making one: compile_juice.'],
    inputProps: { blueprintPath: P.blueprintPath }, required: ['blueprintPath'],
    effect: 'read', latency: 'interactive', resources: 'medium', plugins: ['Niagara'],
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive when the probe could not run.' },
      failed: { type: 'integer', description: 'Checks broken.' },
      events: { type: 'integer', description: 'Events.' },
      calls: { type: 'integer', description: 'Juice calls held to the model.' },
      dilation: { type: 'number', description: 'The pause\'s dilation.' },
      shakeClass: { type: 'string', description: 'The shake class played.' },
      shake: { ...BOUNDARY, description: 'The shake played at scale 1: {class, peakAngle, peakOffset, seconds, tailAngle}.' },
      bundle: { type: 'array', items: { ...BOUNDARY }, description: '{name, function, burst, sound, hitstopMs, burstScaleAtHalf, shakeScaleAtHalf, volumeAtHalf, volumeAtFull}.' },
      rules: { ...BOUNDARY, description: 'tuning, wiring, shake, conformance, immediate, burst, flight, look, stacking, variety and restored, each {checked, failed}.' },
      flight: { type: 'array', items: { ...BOUNDARY }, description: 'Each authored burst read back: {event, particles, commanded, throw, speed, reach, coneDeg, style, ribbons, trailParticles}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    exampleInput: { action: 'audit_juice', blueprintPath: '/Game/Gameplay/BP_Feedback' } }),
  buildRecord({ parentTool: T, id: `${T}.measure_juice`, action: 'measure_juice', family: F,
    topics: ['measure screen shake in game', 'is the hit sound loud enough', 'measure hit pause in play', 'juice feels wrong in game', 'measure feedback as the player sees it'],
    summary: 'Measure a juice bundle in the running game, as the player sees and hears it. The class is spawned before the first player\'s camera and each event is called at each magnitude, a quiet gap between, under a fixed step (fps, default 60: each frame advances the game exactly 1/fps, so the timings are the ones a player sees at that frame rate however fast the machine renders); every frame the camera\'s view is read (how far the shake turns and moves it from rest) and the world\'s time dilation, and the main submix\'s output is tapped for each call\'s sound (while it listens the game\'s audio device is the active one and the unfocused-window volume 1, as for a focused game window): its level (RMS) and its pitch by YIN (de Cheveigne and Kawahara 2002). Judged against what each call commanded (its receipt): shake (the camera turns, and its RMS turn grows as the commanded scale, within a factor of 1.5 of the strongest call\'s ratio), settle (back at rest at the end), pause (the world slowed for the commanded seconds within two frames, not at all without a pause), heard, loudness (level differences 20 log10 of the volume ratio, within 1.5 dB) and pitch (heard pitch over commanded pitch the same on every call, within 3%, and inside the model\'s band). Verdict inconclusive when the game has no audio device to listen on. Needs Play started with control_editor play. Refused: PIE_NOT_RUNNING, PLAY_NOT_STARTED_BY_MCP, MEASURE_RUNNING, NOT_FOUND, NO_CAMERA, SPAWN_FAILED, INVALID_ARGUMENT; RUN_INTERRUPTED when Play ends first or 900 real seconds pass.',
    whenToUse: ['A juice bundle passes audit_juice and should be confirmed in the running game: the shake on the real camera, the pause on the game clock, the sound through the mixer.'],
    whenNotToUse: ['Checking the bundle without Play: audit_juice.', 'Making one: compile_juice.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      events: { type: 'array', items: { type: 'string' }, description: 'The bundle\'s events to measure (default all).' },
      magnitudes: { type: 'array', minItems: 1, maxItems: 8, items: { type: 'number', minimum: 0, maximum: 1 }, description: 'Each event is called at each (default 0.25, 0.5, 1); at most 16 calls in all.' },
      fps: { type: 'number', minimum: 10, maximum: 240, description: 'The fixed frame rate the run holds (default 60).' },
    },
    required: ['blueprintPath'],
    effect: 'write', latency: 'long-running', behavior: { longRunning: true }, resources: 'medium', plugins: ['Niagara'], editorStates: ['pie'],
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive (no audio device to listen on).' },
      failed: { type: 'integer', description: 'Checks broken.' },
      listening: { type: 'boolean', description: 'The main submix was tapped.' },
      rules: { ...BOUNDARY, description: 'called (the class has the event\'s Juice_ function), shake, settle, pause, heard, loudness and pitch, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
      calls: { type: 'array', items: { ...BOUNDARY, description: '{event, magnitude, commandedShake, shakePeakDeg, shakeRmsDeg, shakeEndDeg, shakePeakCm, settledAt, commandedHitstop, pausedFor, frameSeconds, commandedVolume, commandedPitch, heard, samples (mixed during the watch), peakDb, levelDb, pitchHz}.' }, description: 'Each call measured.' },
      frames: { type: 'integer', description: 'Frames watched.' },
      fps: { type: 'number', description: 'The fixed frame rate held.' },
      seconds: { type: 'number', description: 'Real time the call took.' },
    },
    exampleInput: { action: 'measure_juice', blueprintPath: '/Game/Gameplay/BP_Feedback', magnitudes: [0.5, 1] } }),
];
