/**
 * Chaos simulation cache records (3 actions), answered by the EngineWirePhysics domain pack
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/SimCache/): verify_sim_cache, record_sim_cache,
 * compare_sim_cache. One cache format serves every Chaos simulation the engine can record (geometry collections,
 * simulating meshes, cloth, flesh), so the same checks and the same regression compare cover them all.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'sim_cache';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const MAX_SPEED = { type: 'number', minimum: 1, description: 'A particle faster than this between two frames is an explosion (cm/s, default 10000).' };
const TOLERANCE = { type: 'number', minimum: 0, description: 'Two recordings match while every particle stays within this distance of its baseline (cm, default 1).' };

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems', 'differs'], description: 'ok: no problem found (notes may remain); differs (record_sim_cache with a baseline): sound, but not the baseline\'s motion.' },
  problems: ROWS('Each problem: check (empty, non_finite, dropped_frames, explosion, incompatible), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: nothing_moved, short; check, count, text, at.'),
  collection: STR('The cache collection read.'),
  caches: NUM('Caches read.'),
  rows: ROWS('One per cache: cache, component (the recorded class), durationSeconds, frames, particles, transformTracks, channelParticles (cloth and flesh vertices), channels, keys, frameStepSeconds, topSpeedCmS, stillParticles.'),
};
const COMPARISON: Record<string, JsonObject> = {
  toleranceCm: NUM('The tolerance used.'),
  maxErrorCm: NUM('The largest distance between a particle and its baseline, over every cache.'),
  comparison: ROWS('One per cache in both: cache, verdict, particles, maxErrorCm, rmsErrorCm, worstParticle, worstAtSeconds, divergedAtSeconds (first time any particle left the tolerance; -1 never), particlesOverTolerance, missingParticles, extraParticles, durationDeltaSeconds, durationGap (the two end more than one frame step apart, so the stretch only one recorded is unmatched).'),
  onlyInBaseline: { type: 'array', items: { type: 'string' }, description: 'Caches the candidate lacks.' },
  onlyInCandidate: { type: 'array', items: { type: 'string' }, description: 'Caches the baseline lacks.' },
};

export const SIM_CACHE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_sim_cache`, action: 'verify_sim_cache', family: F,
    topics: ['check chaos cache', 'simulation cache check', 'verify physics recording', 'cache collection problems', 'cloth cache', 'flesh cache'],
    summary: 'Check a Chaos cache collection, changing nothing: each cache (one per recorded component, whatever Chaos simulated it: geometry collection, simulating mesh, cloth, flesh) is read as one position series per particle. Problems: empty (nothing recorded), non_finite (the solver blew up), dropped_frames (gaps far longer than the frame step), explosion (a particle faster than maxSpeedCmS), and with actorName incompatible (the engine would not play that cache back on the actor\'s component). Notes: nothing_moved, short. Refused with ASSET_NOT_FOUND, NOT_FOUND, CHAOSCACHE_NOT_BUILT (the EngineWireChaosCache bridge plugin is off: enable_plugin ChaosCaching turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s ChaosCaching lacks the API the bridge is written against).',
    whenToUse: ['A recorded simulation (destruction, cloth, flesh) must be checked before it ships or is played back.'],
    whenNotToUse: ['Two recordings should be compared (compare_sim_cache).', 'Nothing is recorded yet (record_sim_cache).'],
    inputProps: {
      collectionPath: STR('The Chaos cache collection asset.'),
      cacheName: STR('Only this cache of the collection (default all).'),
      actorName: STR('Also check that each cache plays back on this actor\'s cacheable component.'),
      maxSpeedCmS: MAX_SPEED,
    },
    required: ['collectionPath'],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'], plugins: ['ChaosCaching'],
    exampleInput: { action: 'verify_sim_cache', collectionPath: '/Game/SimCaches/SC_Tower' },
    exampleOutput: { success: true, message: '/Game/SimCaches/SC_Tower.SC_Tower: 1 caches; ok.', verdict: 'ok', caches: 1, rows: [{ cache: 'GC_Tower', component: 'GeometryCollectionComponent', frames: 180, particles: 24 }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.record_sim_cache`, action: 'record_sim_cache', family: F,
    topics: ['record chaos cache', 'record simulation', 'physics regression test', 'simulation determinism', 'farm regression', 'bake destruction'],
    summary: 'Record the actors\' Chaos simulation into a cache collection, from the first frame of a Play this action starts itself on a fixed engine step (fps), so every run steps the solver through the same frames: a Chaos cache manager observes each actor\'s cacheable component (geometry collection, simulating mesh, cloth or flesh) for seconds of game time, Play ends, the collection is saved, and verify_sim_cache\'s checks answer. With baselinePath every cache is also compared with the baseline\'s cache of the same name, the regression gate a build farm runs: regression holds compare_sim_cache\'s rows, and the verdict is differs when the motion left the tolerance. The same scene on the same build matches its own earlier recording. Refused with PIE_ACTIVE, INVALID_ARGUMENT, NOT_FOUND, NOT_CACHEABLE, ASSET_NOT_FOUND, PLAY_TIMEOUT, PLAY_STOPPED, CANCELLED, CHAOSCACHE_NOT_BUILT (the EngineWireChaosCache bridge plugin is off: enable_plugin ChaosCaching turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s ChaosCaching lacks the API the bridge is written against).',
    whenToUse: ['A simulation should be baked to a cache, or checked against a known-good recording after a change (a regression run).'],
    whenNotToUse: ['Two caches exist already (compare_sim_cache).'],
    inputProps: {
      actorNames: { type: 'array', items: { type: 'string' }, description: 'The simulating actors to record; each cache is named after its actor.' },
      collectionPath: STR('The collection to record into (default /Game/SimCaches/SC_<first actor>); made when missing, its caches of the same names replaced.'),
      seconds: { type: 'number', minimum: 0.1, maximum: 60, description: 'Game seconds to record (default 3).' },
      fps: { type: 'number', minimum: 10, maximum: 240, description: 'The fixed engine step while recording, frames a second (default 60).' },
      baselinePath: STR('A collection recorded earlier to compare with (another path than collectionPath).'),
      toleranceCm: TOLERANCE,
      maxSpeedCmS: MAX_SPEED,
      save: { type: 'boolean', description: 'Save the collection (default true).' },
    },
    required: ['actorNames'],
    outputProps: {
      ...CHECKS,
      collectionPath: STR('The collection recorded into.'), recordedSeconds: NUM('Game seconds recorded.'),
      saved: { type: 'boolean', description: 'The collection was saved.' },
      regression: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With baselinePath: baseline, verdict (matches | differs), toleranceCm, maxErrorCm, comparison, onlyInBaseline, onlyInCandidate.' },
    },
    outputRequired: ['verdict', 'collectionPath'],
    effect: 'write', latency: 'long-running', resources: 'high', editorStates: ['edit'], plugins: ['ChaosCaching'], behavior: { idempotency: 'non-idempotent', longRunning: true },
    exampleInput: { action: 'record_sim_cache', actorNames: ['GC_Tower'], collectionPath: '/Game/SimCaches/SC_Tower_Run', baselinePath: '/Game/SimCaches/SC_Tower' },
    exampleOutput: { success: true, message: 'Recorded 1 caches over 3.0 s into /Game/SimCaches/SC_Tower_Run.SC_Tower_Run; ok (against the baseline, largest gap 0.000 cm: matches).', verdict: 'ok', collectionPath: '/Game/SimCaches/SC_Tower_Run.SC_Tower_Run', saved: true, regression: { verdict: 'matches', maxErrorCm: 0 } },
  }),
  buildRecord({
    parentTool: T, id: `${T}.compare_sim_cache`, action: 'compare_sim_cache', family: F,
    topics: ['compare chaos caches', 'simulation regression', 'compare physics recordings', 'simulation diff', 'determinism check'],
    summary: 'Compare two Chaos cache collections cache by cache (caches of the same name), changing nothing: each baseline key is set against the candidate at the same time, particle by particle, for the largest and RMS distance, when the first particle left toleranceCm, and which particle strays most; particles or caches in only one are listed. verdict matches when every particle of every cache stays within the tolerance and each pair of caches ends within one frame step of the other. Refused with ASSET_NOT_FOUND, CHAOSCACHE_NOT_BUILT (the EngineWireChaosCache bridge plugin is off: enable_plugin ChaosCaching turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s ChaosCaching lacks the API the bridge is written against).',
    whenToUse: ['Two recordings of a simulation (before and after a change, or two machines) should be checked for the same motion.'],
    whenNotToUse: ['A new recording is wanted as well (record_sim_cache with baselinePath).'],
    inputProps: {
      baselinePath: STR('The known-good collection.'),
      candidatePath: STR('The collection to check against it.'),
      cacheName: STR('Only this cache (default every cache).'),
      toleranceCm: TOLERANCE,
    },
    required: ['baselinePath', 'candidatePath'],
    outputProps: {
      verdict: { type: 'string', enum: ['matches', 'differs'], description: 'matches: every particle stayed within the tolerance.' },
      baseline: STR('The baseline collection.'), candidate: STR('The candidate collection.'),
      ...COMPARISON,
    },
    outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'], plugins: ['ChaosCaching'],
    exampleInput: { action: 'compare_sim_cache', baselinePath: '/Game/SimCaches/SC_Tower', candidatePath: '/Game/SimCaches/SC_Tower_Run', toleranceCm: 0.5 },
    exampleOutput: { success: true, message: 'SC_Tower_Run against SC_Tower: largest gap 12.400 cm (tolerance 0.500 cm); differs.', verdict: 'differs', maxErrorCm: 12.4, comparison: [{ cache: 'GC_Tower', verdict: 'differs', divergedAtSeconds: 0.85, worstParticle: 7 }] },
  }),
];
