/**
 * Look records: capture_look keeps how a view renders, diff_look compares it now with FLIP, compare_images compares two
 * image files the same way, delete_look removes a kept look (plugin Domains/Inspect/Look, Foundation/Image/McpFlip).
 * find_flicker draws one moment again and again and says what does not stand still (plugin Domains/Inspect/Flicker).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const D = 'inspect';
const F = 'look';

const VIEWING = {
  ppd: { type: 'number', minimum: 0.1, maximum: 1000, description: 'Pixels per degree of visual angle the frame is judged at. Default: the frame filling the width of the reference display (0.7 m from a 0.7 m wide, 3840 pixel screen, 67 pixels per degree), so a 960 pixel frame is judged at 16.8. Not with viewing or ppdFrom (INVALID_ARGUMENT).' },
  viewing: {
    type: 'object', additionalProperties: false,
    properties: { distanceM: { type: 'number' }, displayWidthPx: { type: 'number' }, displayWidthM: { type: 'number' } },
    description: 'The display the frame is seen on, filling its width: distance from it and its width in pixels and metres (defaults 0.7, 3840, 0.7). Not with ppd or ppdFrom fov (INVALID_ARGUMENT).',
  },
  ppdFrom: { type: 'string', enum: ['display', 'fov'], description: 'fov: the frame seen at the field of view it was rendered with (pixels per degree at its centre) instead of on the display. Not with ppd, and fov not with viewing.' },
  regionThreshold: { type: 'number', minimum: 0.01, maximum: 1, description: 'Error above which pixels form the regions listed (default 0.5).' },
} as const;

const FLIP_OUTPUT = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'The FLIP comparison: metric (LDR-FLIP or HDR-FLIP), mean, weightedMedian, weightedFirstQuartile, weightedThirdQuartile (each pixel weighted by its own error), p95, p99, min, max, shareAbove {0.1, 0.25, 0.5} (fraction of pixels), pixelsPerDegree, for HDR toneMapper, startExposure, stopExposure and exposures, regions (areas above regionThreshold, largest error first: box {x, y, width, height}, pixels, share, meanError, maxError, actors drawn there; at most 8, with regionCount and regionsTruncated when more were found) and files {errorMap (the magma error map PNG), test (the frame compared)}.',
} as const;

export const LOOK_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'inspect', action: 'capture_look', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'Keep how a view of the level renders as a named look, to compare later with diff_look or a looksLike assertion. The view is a camera actor as it is now (its place, turn, field of view and post-process settings; "player" is the running game\'s camera), or location, rotation and fov, else the level viewport\'s camera. source ldr keeps what the player sees (the final colour after tone mapping and post, compared with LDR-FLIP), hdr the scene\'s light before the tone mapper (linear scene colour, compared with HDR-FLIP over the exposures the frame spans). The frame is a scene capture of width pixels at the camera\'s aspect ratio (else the viewport\'s), both sides rounded to whole multiples of 8, that keeps its view state and is drawn warmupFrames times before the one kept, so anti-aliasing, eye adaptation and volumetric fog have settled. Kept in the project as Tests/EngineWire/Looks/<name>.exr (32-bit float) and <name>.json (the view, the level, the engine). The world\'s clock is held at one instant while the view is drawn, so moving clouds and animated materials stand still, the scene textures are sized to the frame alone, the real-time sky light is captured whole at that instant in the engine frame the look is drawn in, once the worlds have ticked (the call waits for that frame, as do scripts, play tests, playtest legs and explore judging a looksLike as they run; a viewport captures it only a few faces a frame at the editor\'s running clock), materials the world uses are compiled first, and the view is captured again until two captures agree (at most 4): noiseFloor is how much the last two differ, the floor a later diff is read against. Refused: NAME_TAKEN (send replace true), ACTOR_NOT_FOUND, RENDERING_UNAVAILABLE (an editor started with -nullrhi draws nothing), CAPTURE_FAILED.',
    topics: ['golden image', 'reference render', 'baseline screenshot', 'keep the look', 'visual regression baseline', 'look of the level'],
    whenToUse: ['Before a change that should not alter how a view looks (an optimisation, a refactor, a material rewrite), or to hold a lighting mood or art direction to a reference.'],
    whenNotToUse: ['A picture to look at once (use control_editor screenshot).', 'Machine-readable id, depth or normal passes (use capture_passes).'],
    inputProps: {
      name: { type: 'string', maxLength: 64, description: 'The look\'s name: letters, digits, _ and -.' },
      camera: { type: 'string', description: 'A camera actor (label or name) to look through, or "player" while Play runs. Not with location, rotation or fov.' },
      location: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false, description: 'Camera location {x, y, z} in cm (default the level viewport\'s).' },
      rotation: { type: 'object', properties: { pitch: { type: 'number' }, yaw: { type: 'number' }, roll: { type: 'number' } }, additionalProperties: false, description: 'Camera rotation in degrees (default the level viewport\'s).' },
      fov: { type: 'number', minimum: 5, maximum: 170, description: 'Horizontal field of view in degrees (default the level viewport\'s).' },
      width: { type: 'number', minimum: 64, maximum: 2048, description: 'Frame width in pixels (default 512).' },
      source: { type: 'string', enum: ['ldr', 'hdr'], description: 'ldr (default): what the player sees; hdr: the scene\'s light before tone mapping.' },
      warmupFrames: { type: 'number', minimum: 0, maximum: 64, description: 'Frames drawn before the one kept (default 8).' },
      replace: { type: 'boolean', description: 'Capture a look that is already kept again (default false: NAME_TAKEN).' },
      ...VIEWING,
    },
    required: ['name'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'capture_look', name: 'Lobby_Day', camera: 'LobbyCam' },
    exampleOutput: { success: true, message: 'Kept look \'Lobby_Day\' (512x288, ldr).', name: 'Lobby_Day', path: 'C:/Projects/MyGame/Tests/EngineWire/Looks/Lobby_Day.exr', source: 'ldr', width: 512, height: 288, camera: 'LobbyCam', fov: 90, noiseFloor: 0.0012 },
    outputProps: {
      name: { type: 'string', description: 'The look kept.' },
      path: { type: 'string', description: 'Its EXR file (beside it, <name>.json).' },
      source: { type: 'string', description: 'ldr or hdr.' },
      width: { type: 'number', description: 'Frame width in pixels.' },
      height: { type: 'number', description: 'Frame height in pixels.' },
      location: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Where the camera stood.' },
      rotation: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Where it looked.' },
      fov: { type: 'number', description: 'Horizontal field of view in degrees.' },
      camera: { type: 'string', description: 'The camera actor it was taken from, when one was named.' },
      noiseFloor: { type: 'number', description: 'Mean FLIP between two captures of the unchanged view: what a diff of nothing reads.' },
    },
    outputRequired: ['name', 'path'],
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'diff_look', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'Compare how a kept look renders now with how it was kept, with FLIP, the perceptual image difference of Andersson et al. (2020): per pixel, what a viewer would see differ between the two frames, in 0 (none) to 1, from colour differences seen through the eye\'s contrast sensitivity and from edges and points that appeared, moved or vanished. An ldr look is judged with LDR-FLIP, an hdr look with HDR-FLIP (the largest LDR-FLIP over the exposures from the one that maps the brightest pixel to near white to the one that does the median, through toneMapper). The view: camera as it stands now when named, else the look\'s own camera when it still exists (its post-process settings now included), else the pose the look was kept at (useKeptPose true always takes that pose). verdict changed when the mean is above threshold (default 0.05) or one connected area of perceptible difference (error above 0.5) covers at least regionShare of the frame (default 0.005, so a small object that enters the view is a change though the mean stays low), else same. The reply: flip (mean, weighted median and quartiles, p95, p99, max, the share of pixels above 0.1, 0.25 and 0.5, the regions where the error is with the actors drawn there, the error map and the frame written under Saved/EngineWire/LookDiffs). settle says how many captures the frame took to settle, and why it did not when the wait for pipelines to precache ran out. Refused: LOOK_NOT_FOUND, LOOK_CORRUPT, ACTOR_NOT_FOUND, RENDERING_UNAVAILABLE, INVALID_ARGUMENT.',
    topics: ['visual regression', 'did the look change', 'image diff', 'compare with the reference render', 'flip error', 'perceptual difference'],
    whenToUse: ['After a change, to prove a view still looks as it did (or to see where and how much it changed).'],
    whenNotToUse: ['Two image files on disk (use compare_images).'],
    inputProps: {
      name: { type: 'string', maxLength: 64, description: 'The kept look.' },
      camera: { type: 'string', description: 'Look through this camera actor (or "player") now instead of the look\'s own view.' },
      useKeptPose: { type: 'boolean', description: 'Always draw from the pose the look was kept at, even when its camera still exists (default false).' },
      threshold: { type: 'number', minimum: 0, maximum: 1, description: 'Mean FLIP error at or below which the look is the same (default 0.05).' },
      regionShare: { type: 'number', minimum: 0.0001, maximum: 1, description: 'The share of the frame one area of perceptible difference (error above 0.5) may cover before the look is changed, whatever the mean (default 0.005).' },
      toneMapper: { type: 'string', enum: ['aces', 'hable', 'reinhard'], description: 'hdr looks: the tone curve HDR-FLIP sees the frames through (default aces).' },
      warmupFrames: { type: 'number', minimum: 0, maximum: 64, description: 'Frames drawn before the one compared (default the look\'s own).' },
      ...VIEWING,
    },
    required: ['name'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'diff_look', name: 'Lobby_Day' },
    exampleOutput: { success: true, message: 'The look changed: mean LDR-FLIP 0.0812 against \'Lobby_Day\' (threshold 0.0500).', verdict: 'changed', threshold: 0.05, name: 'Lobby_Day', view: 'camera \'LobbyCam\' as it stands now', flip: { metric: 'LDR-FLIP', mean: 0.0812, weightedMedian: 0.41, p95: 0.38, max: 0.93, regions: [{ box: { x: 212, y: 90, width: 64, height: 120 }, pixels: 5120, meanError: 0.62, maxError: 0.93, actors: ['Lamp_2'] }], files: { errorMap: 'C:/Projects/MyGame/Saved/EngineWire/LookDiffs/Lobby_Day_20261124_101500_flip.png' } } },
    outputProps: {
      verdict: { type: 'string', enum: ['same', 'changed'], description: 'changed when the mean FLIP error is above threshold or the widest area of perceptible difference covers at least regionShare of the frame; else same.' },
      threshold: { type: 'number', description: 'The threshold judged against.' },
      regionShare: { type: 'number', description: 'The share of the frame one area of perceptible difference was allowed to cover.' },
      widestArea: { type: 'string', description: 'The widest area of perceptible difference: its share of the frame and box (empty when none).' },
      settle: { type: 'object', additionalProperties: false, properties: { captures: { type: 'number' }, settled: { type: 'boolean' }, residual: { type: 'number', description: 'Mean FLIP between the last two captures.' }, reason: { type: 'string', description: 'Why it did not settle: the wait for pipelines to precache ran out, so the frame may miss what they draw.' } }, required: ['captures', 'settled'], description: 'How the frame compared settled: captures taken until two in a row agreed (at most 4), whether they did, and by how much the last two differed.' },
      name: { type: 'string', description: 'The look compared.' },
      view: { type: 'string', description: 'Which view was drawn: the named camera, the look\'s camera, or its kept pose.' },
      flip: FLIP_OUTPUT,
    },
    outputRequired: ['verdict', 'flip'],
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'compare_images', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'Compare two image files inside the project with FLIP (Andersson et al. 2020), pixel for pixel: PNG, JPEG, BMP and TGA are display-encoded (LDR-FLIP), EXR scene light (HDR-FLIP over the exposures the reference spans, through toneMapper) unless dynamicRange says otherwise. Both must be one size (SIZE_MISMATCH), of at most 4096 x 4096 pixels (IMAGE_TOO_LARGE, refused from the file\'s header before its pixels are read). verdict changed when the mean is above threshold (default 0.05) or one connected area of perceptible difference (error above 0.5) covers at least regionShare of the frame (default 0.005), else same. The reply: flip (mean, weighted median and quartiles, p95, p99, max, the share above 0.1, 0.25 and 0.5, the regions where the error is, the error map under Saved/EngineWire/LookDiffs). Refused: SECURITY_VIOLATION (a path outside the project), SOURCE_NOT_FOUND, SIZE_MISMATCH, IMAGE_TOO_LARGE, INVALID_ARGUMENT.',
    topics: ['compare two images', 'image difference', 'flip metric', 'screenshot diff', 'perceptual image comparison'],
    whenToUse: ['Two renders or screenshots already on disk must be compared (a sequence\'s frames, a build\'s screenshots against references).'],
    whenNotToUse: ['A view of the level against a kept look (use diff_look, which also names the actors where it differs).'],
    inputProps: {
      reference: { type: 'string', description: 'The reference image, project-relative or absolute inside the project.' },
      test: { type: 'string', description: 'The image judged against it.' },
      dynamicRange: { type: 'string', enum: ['ldr', 'hdr'], description: 'ldr: display-encoded values in 0..1; hdr: scene light. Default ldr, hdr when both are EXR.' },
      toneMapper: { type: 'string', enum: ['aces', 'hable', 'reinhard'], description: 'HDR: the tone curve (default aces).' },
      fov: { type: 'number', minimum: 5, maximum: 170, description: 'With ppdFrom fov: the field of view the images were rendered with (default 90).' },
      threshold: { type: 'number', minimum: 0, maximum: 1, description: 'Mean FLIP error at or below which the images are the same (default 0.05).' },
      regionShare: { type: 'number', minimum: 0.0001, maximum: 1, description: 'The share of the frame one area of perceptible difference (error above 0.5) may cover before the look is changed, whatever the mean (default 0.005).' },
      ...VIEWING,
    },
    required: ['reference', 'test'],
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'compare_images', reference: 'Saved/Screenshots/ref.png', test: 'Saved/Screenshots/new.png' },
    exampleOutput: { success: true, message: 'Mean LDR-FLIP 0.0123 (threshold 0.0500).', verdict: 'same', threshold: 0.05, width: 1280, height: 720, flip: { metric: 'LDR-FLIP', mean: 0.0123, max: 0.31, regions: [] } },
    outputProps: {
      verdict: { type: 'string', enum: ['same', 'changed'], description: 'changed when the mean FLIP error is above threshold or the widest area of perceptible difference covers at least regionShare of the frame; else same.' },
      threshold: { type: 'number', description: 'The threshold judged against.' },
      widestArea: { type: 'string', description: 'The widest area of perceptible difference: its share of the frame and box (empty when none).' },
      width: { type: 'number', description: 'Image width.' },
      height: { type: 'number', description: 'Image height.' },
      flip: FLIP_OUTPUT,
    },
    outputRequired: ['verdict', 'flip'],
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'delete_look', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'Delete a kept look by name: its Tests/EngineWire/Looks/<name>.exr and <name>.json, whichever are there. A look stays in its level\'s visual regression suite (audit_rendering and audit_materials checks looks, the lighting audits) until it is deleted, so one whose view is meant to change, or that a test kept, is removed here. Refused: LOOK_NOT_FOUND, INVALID_ARGUMENT (not a look name), DELETE_FAILED.',
    topics: ['delete look', 'remove baseline', 'remove golden image', 'forget a kept look'],
    whenToUse: ['A kept look shows a view that is meant to change, or was kept only for a check that is over.'],
    whenNotToUse: ['To keep the look again from the view as it is now (use capture_look with replace true).'],
    inputProps: {
      name: { type: 'string', maxLength: 64, description: 'The kept look.' },
    },
    required: ['name'],
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'delete_look', name: 'Lobby_Day' },
    exampleOutput: { success: true, message: 'Deleted look \'Lobby_Day\'.', name: 'Lobby_Day', removed: ['C:/Projects/MyGame/Tests/EngineWire/Looks/Lobby_Day.exr', 'C:/Projects/MyGame/Tests/EngineWire/Looks/Lobby_Day.json'] },
    outputProps: {
      name: { type: 'string', description: 'The look deleted.' },
      removed: { type: 'array', items: { type: 'string' }, description: 'The files removed.' },
    },
    outputRequired: ['name', 'removed'],
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'find_flicker', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'Find what flickers in the picture, which no single screenshot shows. This moment of the running game as the player sees it, or of the level viewport when no game runs, is drawn up to 40 times while nothing moves: what still changes from one drawing to the next is flicker, and what moves or blinks on purpose does not count. Answers how much of the picture flickers, up to 8 places, boxed and numbered in the image it returns, with the actors, components and materials that stand there, and the reasons found, each with what helps: surfaces in one plane, post process materials that run after the smoothing, a smoothing (TSR, TAA, FXAA) without flicker protection. A paused game can be looked at too. Refused: VIEWPORT_NOT_READY, NO_RENDERER, INVALID_ARGUMENT (a camera while the game runs).',
    topics: ['find flicker', 'what flickers in the game', 'level flickers', 'picture flickers or shimmers', 'shimmering edges', 'lines shake', 'temporal aliasing', 'unstable image'],
    whenToUse: [
      'The game or a view of the level flickers, shimmers or crawls, or should be checked for it: look at each stop along the level.',
      'A post process effect, flush surfaces, or thin or finely patterned geometry was added.',
    ],
    whenNotToUse: [
      'Every pair of surfaces in one plane in the whole level is wanted, in view or not (use control_actor audit_placement with kinds coplanar).',
      'A light is meant to flicker (use control_actor set_light_flicker).',
    ],
    inputProps: {
      camera: { type: 'string', description: 'With no game running: look through this camera actor (label or name). Not with location, rotation or fov.' },
      location: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false, description: 'With no game running: where the level viewport\'s camera goes first, {x, y, z} in cm (default where it is). It stays there.' },
      rotation: { type: 'object', properties: { pitch: { type: 'number' }, yaw: { type: 'number' }, roll: { type: 'number' } }, additionalProperties: false, description: 'With no game running: how it is turned, in degrees (default as it is).' },
      fov: { type: 'number', minimum: 5, maximum: 170, description: 'With no game running: its horizontal field of view in degrees (default as it is).' },
    },
    effect: 'read',
    costLatency: 'interactive',
    costResources: 'medium',
    exampleInput: { action: 'find_flicker', location: { x: 0, y: -600, z: 200 }, rotation: { pitch: -5, yaw: 90, roll: 0 } },
    exampleOutput: {
      success: true, message: '0.41 % of the picture flickers, in 1 place(s), numbered in the image.', percent: 0.412, drawings: 40, smoothing: 'TSR',
      spots: [{ number: 1, box: [40.6, 52.2, 47.5, 58.9], percent: 0.4, standing: [{ actorName: 'Sign', componentName: 'StaticMeshComponent0', material: '/Game/Props/M_Sign.M_Sign', distance: 612 }] }],
      reasons: ['StaticMeshComponent0 of Sign and StaticMeshComponent0 of Wall lie in one plane, so either is in front by turns: control_actor fix_coplanar with nameFilter "Sign" parts them, with no game running.'],
    },
    outputProps: {
      percent: { type: 'number', description: 'How much of the picture flickers.' },
      drawings: { type: 'number', description: 'How often the moment was drawn, the camera a hundredth of a centimetre aside each time: 40, fewer (24 at least) where one drawing takes long.' },
      smoothing: { type: 'string', description: 'What smooths the edges of this picture: TSR, TSR without its flicker protection, TAA, FXAA, MSAA or SMAA, none.' },
      spots: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'The places that flicker, largest first (up to 8): number (as in the image), box [left, top, right, bottom] in percent of the picture, percent (its flickering pixels, of the picture) and standing: what is drawn there, nearest first ({actorName, componentName, material, distance in cm}; empty for sky or an effect of the screen).' },
      reasons: { type: 'array', items: { type: 'string' }, description: 'What makes it flicker, as far as it was found, each with what helps. Two faces in one plane, of different materials, are told wherever the picture shows them, also when none of the drawings caught a change: they change places as the camera moves. An effect that snaps its pattern to steps from the camera\'s place is not told: it jumps for a player who moves, not for one who stands still.' },
    },
    outputRequired: ['percent', 'spots'],
  }),
];
