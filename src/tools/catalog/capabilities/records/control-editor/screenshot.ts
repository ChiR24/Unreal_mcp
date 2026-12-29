/**
 * Screenshot records: screenshot, take_screenshot.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { P } from './properties.js';

const F = 'screenshot';
const D = 'editor';

const SCREENSHOT_PROPS = {
  filename: P.filename,
  path: { type: 'string', description: 'Directory to save the PNG in, inside the project (relative to it, or absolute under it); naming one needs the write scope, since a file already there is replaced. Default Saved/Screenshots (game_viewport: Saved/Screenshots/WindowsEditor). A path outside the project is refused.' },
  // Not P.resolution: this is a resample of one already-rendered frame, not a
  // re-render, so WxH is a bounding box rather than an exact output size --
  // aspect ratio is preserved and a box larger than the frame changes nothing.
  // It is also the documented way out of IMAGE_TOO_LARGE.
  resolution: {
    type: 'string',
    description: 'Maximum WxH for the returned PNG (e.g. "1280x720"). The capture is downscaled to fit inside this box with its aspect ratio preserved; a box at least as large as the viewport leaves the image untouched. Without it an image returned inline fits 1600x900, and a file-only capture (returnBase64 false) keeps the viewport size.'
  },
  // The level viewport is as wide as the editor's layout makes it, so a picture from the game's camera showed another
  // slice of the scene than a 16:9 game window does.
  renderSize: {
    type: 'string',
    description: 'editor_viewport (and game_viewport while the player is ejected): draw the level viewport\'s view off-screen at this WxH, 64 to 3840 a side, instead of reading the viewport as it is on screen: "1920x1080" is what a 16:9 game window shows. The horizontal field of view is kept, so a 16:9 frame from a viewport wider than that shows more above and below. Drawn through the engine\'s high resolution screenshot (16 frames first, so lighting and anti-aliasing settle; selection and gizmos left out), which takes a moment longer. resolution still bounds the image returned. Refused for full_editor_window (INVALID_ARGUMENT) and while the player plays (PIE_VIEW_NOT_EJECTED).'
  },
  // P.mode is shared with set_editor_mode and named no screenshot source, so
  // the one choice that decides whether UMG shows up was undiscoverable.
  mode: {
    type: 'string',
    enum: ['editor_viewport', 'game_viewport', 'full_editor_window'],
    description: 'Screenshot source: editor_viewport (default, the level viewport), game_viewport (the running game frame; its UMG widgets only with includeUI) or full_editor_window (the editor window as displayed, editor panels included: the mode for asset editors). While Play In Editor runs with the player ejected (control_editor play control=eject), the game is drawn by the editor viewport, so editor_viewport and game_viewport are then the same picture: the ejected view.'
  },
  // The player's picture with its HUD had no capture: game_viewport dropped every UMG widget and full_editor_window
  // framed it in editor panels.
  includeUI: {
    type: 'boolean',
    description: 'game_viewport while the player plays: the play viewport as the player sees it, the UMG widgets added to the viewport (HUD, menus) composited over the scene, and nothing of the editor around it; read from the window the play viewport is drawn in, at that viewport\'s size (resolution scales it). A minimized window is put back for the picture without taking focus and minimized again after it; CAPTURE_FAILED when the play viewport is behind another tab. Not read while the player is ejected (the picture is then the free camera\'s). Default false: the scene render target alone.'
  },
  // An asset editor (Widget Blueprint designer, material graph) is its own
  // window, so full_editor_window on the main frame alone could never show it.
  window: {
    type: ['integer', 'string'],
    description: 'With mode full_editor_window, which window to capture: a list index (2, or "2") or a case-insensitive substring of its title ("WBP_HubUI"). Omit for the main editor frame, which is then always what is captured: a minimized main frame is restored without taking focus, and when that is not possible the call fails with EDITOR_WINDOW_MINIMIZED instead of capturing another window. A window restored for the capture is minimized again right after it. Every response lists the open windows under windows[], so read that to pick one.'
  },
  // Camera and capture in one call: set_camera followed by a screenshot could return a frame drawn before the move.
  location: { ...P.location, description: 'editor_viewport (and game_viewport while the player is ejected): put the camera here first, in the same call ({x, y, z}); it stays there, or goes back with restoreView. Water and streamed texture detail follow the view over the next frames, which this call does not wait for: after a jump far from the last view (or right after a level opens) the picture can show black water or soft textures, so capture again from the same spot, or move with set_camera first. That is the level viewport camera, or, while Play In Editor runs with the player ejected, the ejected view. While Play In Editor runs and the player is not ejected there is no free camera to move and the call is refused with PIE_VIEW_NOT_EJECTED (eject first, or point the game camera with set_camera cameraOp=view_target), exactly as set_camera is.' },
  rotation: { ...P.rotation, description: 'editor_viewport (and game_viewport while the player is ejected): turn that camera to this first ({pitch, yaw, roll}), in the same call. Refused like location while Play In Editor runs and the player is not ejected.' },
  fov: { type: 'number', minimum: 5, maximum: 170, description: 'editor_viewport (and game_viewport while the player is ejected): that camera\'s horizontal field of view in degrees (5-170), set first in the same call; it stays, or goes back with restoreView. The editor resets it to 90 when it restarts, so a picture framed like a game camera names it. Refused like location while Play In Editor runs and the player is not ejected.' },
  // A cutscene shot could only be seen in Play: the level viewport does not follow a paused sequence's camera cut.
  camera: { type: 'string', description: 'editor_viewport: look through this camera actor (label or name: a CineCameraActor, a CameraActor or any actor with a camera component) as it is now, so the picture is that camera\'s shot. A sequence held with manage_sequence pause startTime counts: its pause reply names the camera its camera cut shows then (cameraCut), and that camera\'s keyed place, turn and lens at that moment are what is seen. The viewport takes the camera\'s place, turn and field of view (a cine camera\'s from its focal length and filmback) and stays there, or goes back, as with location; a camera that keeps its own frame shape (a cine camera\'s filmback) is drawn at that shape, 1920 wide, unless renderSize is given, and the shot is drawn in game view (no editor icons, camera meshes or selection; the viewport\'s own setting comes back after). The camera\'s own post-process (depth of field, exposure) is not applied. Not with location, rotation or fov, nor another mode (INVALID_ARGUMENT); ACTOR_NOT_FOUND when no actor in the level has that name; INVALID_ARGUMENT when it has no perspective camera.' },
  // Somebody may be looking around in the editor: sessions put the view back by hand after each picture, or drew through a
  // capture camera of their own.
  restoreView: { type: 'boolean', description: 'true: the viewport\'s camera goes back to where it was (place, turn and field of view) once the picture is taken, whatever location, rotation, fov or camera asked for, so nobody who looks around in the editor is moved. Default false: it stays, and a call that reads the view next (describe_view) reads the one pictured.' },
  returnBase64: P.returnBase64,
  keepFile: {
    type: 'boolean',
    description: 'false: hand the image back without leaving a file in Saved/Screenshots (refused with returnBase64 false, which would leave no output at all). Default true. Files already written to an output folder (Saved/Screenshots, the default, is one; a folder named with path outside those is not) are listed by system_control list_output_files, shown again by read_output_file and removed by delete_output_file.'
  },
  // Shaders recompile after a scalability or material change; until they finish the picture shows the engine's default
  // material (black foliage, grey ground) and nothing in it says so.
  waitForShaders: {
    type: 'boolean',
    description: 'true: when shaders are still compiling (after a scalability or material change) or textures and meshes are still building (a level just loaded, an asset just changed), wait for both to finish before capturing, polling without blocking the game thread, for at most 25 seconds; shaderWait in the reply says how long it waited and how many jobs were left. Default false: capture now and report shadersCompiling.'
  },
  quality: { type: 'integer', minimum: 0, maximum: 4, description: 'Draw this one picture at a scalability level of its own, 0 low, 1 medium, 2 high, 3 epic, 4 cinematic; the editor\'s is put back after it. Left out: as the editor is set. A level not used before compiles shaders: pass waitForShaders with it.' },
  includeMetadata: P.includeMetadata,
  metadata: P.metadata,
  // A review image from the path tracer needed a view mode switch, two console variables and a guess at when the
  // accumulation was done.
  pathTraced: {
    type: 'boolean',
    description: 'editor_viewport: draw the level viewport with the path tracer, in game view (no editor icons, grid or gizmos), until it has samples per pixel, denoise it, capture it, and put the view mode, game view and path tracing settings back: a review image without switching anything by hand. The path tracer draws the scene\'s ray tracing geometry, which can differ from what the viewport draws (anything with Visible in Ray Tracing off is left out; Nanite meshes are traced through their fallback meshes): when something seems missing, compare with a plain screenshot. The call answers once the samples are in, at most 22 seconds later; a shot cut short says so in warnings and is not denoised (the denoiser runs on the last sample). location, rotation and fov place the view first; not with camera, renderSize or another mode (INVALID_ARGUMENT), nor during Play (PIE_ACTIVE). Needs ray tracing: DirectX 12 and the project settings Support Hardware Ray Tracing and Support Path Tracing, else PATH_TRACING_UNAVAILABLE. The first shot after an editor start compiles the path tracer\'s shaders: SHADERS_COMPILING when no sample was drawn by the deadline, so call again. Default false.'
  },
  samples: { type: 'integer', minimum: 1, maximum: 4096, description: 'With pathTraced: samples per pixel to accumulate before the capture, 1-4096 (default 64). More is cleaner and slower; the viewport is drawn at its full size whatever resolution returns.' },
  denoise: { type: 'boolean', description: 'With pathTraced: denoise the image on its last sample (default true); false keeps the raw accumulation.' },
};

const SCREENSHOT_OUTPUT = {
  shadersCompiling: { type: 'number', description: 'Shader compile jobs still outstanding when the picture was taken. Above 0, the surfaces they cover are drawn with the engine default material (black foliage, grey ground) and a warning says so; pass waitForShaders to capture after they finish.' },
  assetsBuilding: { type: 'number', description: 'Meshes and textures still building when the picture was taken (a level just loaded, an asset just changed); absent at 0. A mesh still building draws missing or coarse and a texture as a stand-in, and a warning says so; waitForShaders waits for these too.' },
  shaderWait: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With waitForShaders while shaders compiled or textures and meshes built: waitedSeconds, jobsLeft (shader jobs still outstanding when the wait ended), assetsLeft (asset builds still running) and timedOut (true when either was left after the 25 second cap).' },
  imageBase64: { type: 'string', description: 'Base64-encoded PNG image data.' },
  mimeType: { type: 'string', description: 'Image MIME type.' },
  width: { type: 'number', description: 'Width in pixels of the PNG actually returned.' },
  height: { type: 'number', description: 'Height in pixels of the PNG actually returned.' },
  viewportWidth: { type: 'number', description: 'Width in pixels of the viewport (for full_editor_window the window, with renderSize the size drawn) the picture was taken at. Present only when the image was downscaled (a resolution, or the 1600x900 inline default), so width/height differ from it.' },
  viewportHeight: { type: 'number', description: 'Height in pixels of the viewport or window the picture was taken at. Present only when the image was downscaled.' },
  sizeBytes: { type: 'integer', description: 'Image size in bytes.' },
  screenshotPath: { type: 'string', description: 'Saved screenshot file path.' },
  mode: { type: 'string', description: 'Screenshot source that was captured; absent when view is the same word.' },
  window: { type: 'string', description: 'Title of the editor window that was actually captured.' },
  mainWindow: { type: 'boolean', description: 'full_editor_window: true when the captured window is the main editor frame.' },
  windowRestored: { type: 'boolean', description: 'full_editor_window, and game_viewport with includeUI: true when the window was minimized and was put back on screen, without taking focus, for the capture. It is minimized again right after the capture, so windows[] shows it minimized.' },
  windows: {
    type: 'array',
    items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
    description: 'Every visible editor window: index, title, x, y, width, height, isActive, isMinimized, isModal. Pass an index or a title substring back as the window parameter to capture a different one; x/y are screen coordinates for simulate_input.'
  },
  windowCount: { type: 'number', description: 'Number of visible editor windows.' },
  cameraLocation: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'editor_viewport and an ejected game view: where the camera was for this picture.' },
  cameraRotation: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'editor_viewport and an ejected game view: how the camera was turned for this picture.' },
  view: { type: 'string', description: 'Which view the picture is of: editor_viewport (the level viewport), pie_game (the running game as its possessed pawn sees it) or pie_ejected (the free camera of an ejected player). Absent for full_editor_window and for the game_viewport capture of a possessed game.' },
  pathTraced: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With pathTraced: samples (drawn), samplesAsked, denoised (true only when every sample asked was drawn with denoise on) and seconds the accumulation took.' },
};

export const SCREENSHOT_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'screenshot', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    summary: 'Capture a screenshot from the editor viewport, game viewport, or full editor window; pathTraced renders the level viewport with the path tracer, denoised, as a review image.',
    whenToUse: ['A visual snapshot of the editor or game viewport is needed.'],
    whenNotToUse: ['A real-time capture stream is needed.', 'One asset is to be seen, not the level: asset.process_asset process=thumbnail draws it, at any size; asset.thumbnail_sheet with assetPaths shows several.'],
    inputProps: SCREENSHOT_PROPS,
    outputProps: SCREENSHOT_OUTPUT,
    effect: 'read',
    // A folder of the caller's choosing reaches any PNG in the project; the default folder holds only captures.
    policyOverride: { raisedBy: { path: 'write' } },
    costLatency: 'interactive',
    exampleInput: { action: 'screenshot', mode: 'editor_viewport', filename: 'viewport' },
    exampleOutput: { success: true, screenshotPath: '/Game/Screenshots/viewport.png', mode: 'editor_viewport' },
  }),
];
