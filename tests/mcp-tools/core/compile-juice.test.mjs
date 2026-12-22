#!/usr/bin/env node
// manage_effect compile_juice and audit_juice: an Actor gets the default Hit bundle (template burst, a made Perlin
// shake, a 90 ms pause) and the proof holds its compiled Juice_Hit to the model at every magnitude, with the shake
// played from C++ and the world's dilation put back. A three-event bundle with a sound, a quiet landing without a
// burst or pause, and a big explosion passes too. A 400 ms pause fails the tuning rule while the Blueprint still
// matches its model. In Play, measure_juice reads the shake off the player camera, times the pause on a fixed-step clock and hears a 1 kHz
// ping through the main submix at the level and pitch each call commanded. One burst of each other style (streaks,
// debris, ring, trails) is authored and its look rule passes on what the particles show; with its trails
// switched off, the trail burst fails it. Bad requests are refused.
// (tests/mcp-tools/core/compile-juice.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Juice_${ts}`;
const FX = `${DIR}/BP_Feedback`;
const BIG = `${DIR}/BP_Arena`;
const CHAR = `${DIR}/BP_NotActor`;
const BARE = `${DIR}/BP_Bare`;
const SOUND = '/Engine/EditorSounds/Notifications/CompileSuccess.CompileSuccess';
const LIVE = `${DIR}/BP_Live`;
const STYLES = `${DIR}/BP_Styles`;
const TONE = '/Engine/EngineSounds/1kSineTonePing.1kSineTonePing';
const PROVED = (events) => [
  { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  { path: 'structuredContent.result.compiled', equals: true, label: 'compiled' },
  { path: 'structuredContent.result.proof.events', equals: events, label: 'every event' },
  { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint agrees with its model' },
  { path: 'structuredContent.result.proof.rules.conformance.checked', gte: events * 5, label: 'every event at every magnitude' },
  { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'the level put back' },
  { path: 'structuredContent.result.proof.rules.stacking.failed', equals: 0, label: 'pauses and shakes do not pile up' },
];

const testCases = [
  { scenario: 'Setup: the feedback actor', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: FX, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: the arena actor', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BIG, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: an interface that is no actor', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: CHAR, blueprintType: 'Interface' }, expected: 'success' },
  { scenario: 'Setup: an actor with no juice', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BARE, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'COMPILE: the default Hit bundle, proved', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: FX }, expected: 'success', timeoutMs: 120000, assertions: [
    ...PROVED(1),
    { path: 'structuredContent.result.madeShake', equals: true, label: 'the shake made beside it' },
    { path: 'structuredContent.result.shakeClass', includes: 'CS_BP_Feedback_Juice', label: 'named for the Blueprint' },
    { path: 'structuredContent.result.events', length: 1, label: 'Juice_Hit' },
    { path: 'structuredContent.result.proof.rules.shake.failed', equals: 0, label: 'the shake moves, settles and scales' },
    { path: 'structuredContent.result.proof.shake.peakAngle', gte: 0.5, label: 'a visible turn' },
    { path: 'structuredContent.result.proof.shake.seconds', lte: 0.5, label: 'over in under half a second' },
    { path: 'structuredContent.result.proof.rules.immediate.failed', equals: 0, label: 'feedback in the same frame' },
    { path: 'structuredContent.result.proof.rules.variety.failed', equals: 0, label: 'the pitch varies' },
    { path: 'structuredContent.result.authoredBursts.0', includes: 'NS_BP_Feedback_Hit', label: 'its burst authored beside it' },
    { path: 'structuredContent.result.proof.rules.flight.checked', equals: 5, label: 'the burst read back: count, throw set, speed, reach, cone' },
    { path: 'structuredContent.result.proof.rules.flight.failed', equals: 0, label: 'it flies as its look throws it' },
    { path: 'structuredContent.result.proof.flight.0.particles', equals: 36, label: 'the look\'s 36 particles at full size' },
  ] },
  { scenario: 'COMPILE: a land, a crit with a sound and an explosion', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: BIG, dilation: 0.1, shakeAngle: 2, shakeOffset: 4, shakeFrequency: 20, shakeDuration: 0.5, shakeBlendOut: 0.3, events: [
    { name: 'Land', burst: 'none', shake: 0.4, hitstop: 0, pitchJitter: 0 },
    { name: 'Crit', burstSize: 1.5, look: { particles: 80, speed: 1200, spread: 60, drag: 5, gravity: -400, color: [0.3, 0.6, 1] }, sound: SOUND, loudness: -3, pitchDrop: 3, pitchJitter: 2, hitstop: 120 },
    { name: 'Explode', burst: '/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion', burstSize: 3, shake: 2, hitstop: 160 },
  ] }, expected: 'success', timeoutMs: 120000, assertions: [
    ...PROVED(3),
    { path: 'structuredContent.result.events', length: 3, label: 'three functions' },
    { path: 'structuredContent.result.proof.dilation', approximately: 0.1, tolerance: 1e-6, label: 'the dilation given' },
    { path: 'structuredContent.result.proof.bundle.1.sound', includes: 'CompileSuccess', label: 'the crit sounds' },
    { path: 'structuredContent.result.authoredBursts', length: 1, label: 'only the crit\'s burst authored' },
    { path: 'structuredContent.result.proof.rules.flight.failed', equals: 0, label: 'the crit\'s burst flies its look' },
    { path: 'structuredContent.result.proof.flight.0.commanded', equals: 180, label: '80 particles times 1.5 squared' },
    { path: 'structuredContent.result.proof.flight.0.throw', equals: 1800, label: '1200 cm/s times 1.5' },
  ] },
  { scenario: 'Setup: an actor for every burst style', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: STYLES, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'COMPILE: streaks, debris, a ring and trails, each drawn as its style', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: STYLES, events: [
    { name: 'Slash', look: { style: 'streaks', stretch: 6, speed: 900, spread: 50, size: 4 } },
    { name: 'Shatter', look: { style: 'debris', particles: 20, size: 6, spin: 720, gravity: -980 } },
    { name: 'Stomp', look: { style: 'ring', particles: 48, speed: 800, gravity: 0, drag: 2 } },
    { name: 'Zap', look: { style: 'trails', particles: 12, speed: 700, spread: 70 } },
  ] }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(4),
    { path: 'structuredContent.result.authoredBursts', length: 4, label: 'four bursts authored' },
    { path: 'structuredContent.result.proof.rules.flight.failed', equals: 0, label: 'every style flies its look' },
    { path: 'structuredContent.result.proof.rules.look.failed', equals: 0, label: 'every burst drawn as its style' },
    { path: 'structuredContent.result.proof.rules.look.checked', gte: 9, label: 'each style\'s own checks ran' },
    { path: 'structuredContent.result.proof.flight', includesObject: { style: 'streaks' }, label: 'streaks' },
    { path: 'structuredContent.result.proof.flight', includesObject: { style: 'debris' }, label: 'debris' },
    { path: 'structuredContent.result.proof.flight', includesObject: { style: 'ring' }, label: 'a ring' },
    { path: 'structuredContent.result.proof.flight', includesObject: { style: 'trails', ribbons: 12 }, label: 'twelve sparks, twelve ribbons' },
  ] },
  { scenario: 'Setup: the trails switched off in the Zap burst', dependsOn: 'COMPILE: streaks, debris, a ring and trails, each drawn as its style', toolName: 'manage_effect', arguments: { action: 'set_emitter_properties', systemPath: `${DIR}/NS_BP_Styles_Zap`, emitterName: 'ZapTrail', emitterProperties: { enabled: false } }, expected: 'success' },
  { scenario: 'AUDIT: sparks with no trails fail the look rule', dependsOn: 'Setup: the trails switched off in the Zap burst', toolName: 'manage_effect', arguments: { action: 'audit_juice', blueprintPath: STYLES }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.look.failed', gte: 1, label: 'on the look' },
    { path: 'structuredContent.result.rules.flight.failed', equals: 0, label: 'the sparks still fly their look' },
  ] },
  { scenario: 'ERROR: a style there is none of', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: BARE, events: [{ name: 'Hit', look: { style: 'smoke' } }] }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'ERROR: a look on a system given', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: BARE, events: [{ name: 'Hit', burst: '/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion', look: { speed: 100 } }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'COMPILE: a 400 ms pause fails the tuning rule', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: FX, events: [{ name: 'Hit', hitstop: 400 }] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.proof.rules.tuning.failed', equals: 1, label: 'the tuning rule' },
    { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint still agrees with its model' },
  ] },
  { scenario: 'COMPILE: the default bundle back on', dependsOn: 'COMPILE: the default Hit bundle, proved', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: FX, shakeClass: `${DIR}/CS_BP_Feedback_Juice` }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.madeShake', equals: false, label: 'the given shake played' },
  ] },
  { scenario: 'AUDIT: the feedback actor as it stands passes', dependsOn: 'COMPILE: the default bundle back on', toolName: 'manage_effect', arguments: { action: 'audit_juice', blueprintPath: FX }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.rules.wiring.failed', equals: 0, label: 'wired' },
    { path: 'structuredContent.result.calls', gte: 30, label: 'every magnitude, the stacking hits and the variety plays' },
  ] },
  { scenario: 'Setup: an actor to measure in Play', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: LIVE, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'COMPILE: a hit with a 1 kHz ping, to be measured', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: LIVE, events: [{ name: 'Hit', burst: 'none', sound: TONE, pitchDrop: 2, pitchJitter: 1, hitstop: 120 }] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'ERROR: measuring with no game running', toolName: 'manage_effect', arguments: { action: 'measure_juice', blueprintPath: LIVE }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'MEASURE: the shake on the player camera, the pause on a fixed 30 fps clock, the ping through the mixer', toolName: 'manage_effect', arguments: { action: 'measure_juice', blueprintPath: LIVE, magnitudes: [0.25, 0.5, 1], fps: 30 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'what the player sees and hears follows the model' },
    { path: 'structuredContent.result.listening', equals: true, label: 'the main submix tapped' },
    { path: 'structuredContent.result.rules.shake.checked', gte: 5, label: 'the shake measured on every call and scaled' },
    { path: 'structuredContent.result.rules.pause.checked', equals: 3, label: 'every pause timed' },
    { path: 'structuredContent.result.rules.loudness.checked', equals: 2, label: 'levels compared' },
    { path: 'structuredContent.result.rules.pitch.checked', gte: 4, label: 'pitch heard' },
    { path: 'structuredContent.result.calls.2.heard', equals: true, label: 'the ping heard' },
    { path: 'structuredContent.result.calls.2.pitchHz', gte: 700, label: 'near 1 kHz, a little lower for weight' },
  ] },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop_pie' }, expected: 'success' },
  { scenario: 'ERROR: a Blueprint that is no actor', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: CHAR }, expected: 'error|NOT_AN_ACTOR_BLUEPRINT' },
  { scenario: 'ERROR: an event name with a space', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: BARE, events: [{ name: 'big hit' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a burst that is no Niagara system', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: BARE, events: [{ name: 'Hit', burst: SOUND }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a shake class that is no shake', toolName: 'manage_effect', arguments: { action: 'compile_juice', blueprintPath: BARE, shakeClass: '/Script/Engine.Actor' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: an actor with no juice', toolName: 'manage_effect', arguments: { action: 'audit_juice', blueprintPath: BARE }, expected: 'error|NOT_A_JUICE_BUNDLE' },
  { scenario: 'Cleanup: the Blueprints and the shakes', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

// Niagara runs no system in an editor that does not render: a bundle with a burst is refused NO_RENDERER there, counted skipped.
runToolTests('compile-juice', testCases, { absentOn: ['NO_RENDERER'] });
