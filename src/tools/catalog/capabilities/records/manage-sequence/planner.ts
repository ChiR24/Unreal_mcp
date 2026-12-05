/**
 * Cinematic planner records: cameras placed from what the shot must show rather than from coordinates.
 * Native Domains/Sequence/Planner (McpFrameShot*), and Domains/Sequence/Audit for audit_sequence.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord, SEQ_PLUGINS } from './helpers.js';

const F = 'planner';
const D = 'cinematics';

const screenPoint = { type: 'array', items: { type: 'number' }, description: 'A screen point as [x, y]: x -1 (left edge) to 1 (right edge), y -1 (bottom) to 1 (top).' };

export const PLANNER_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'sequence.planner.frame_shot', action: 'frame_shot', family: F, domain: D,
    // "frame" and "shot" stay together in the topics: alone, "shot" is a sequence's shot track and "frame" a keyframe.
    topics: ['frame a shot', 'compose a shot', 'shot composition', 'rule of thirds', 'place the camera to show', 'camera framing',
      'two shot', 'aim a camera at two actors', 'camera that shows the character'],
    summary: 'Place a camera so one or two actors sit where they should on screen: by default one subject on the left third line, two on the left and right third lines (framing gives each its own screen point). It searches the places around the subjects for the best view: every subject clear of what stands between (each sight line to it traced), the camera out of walls and floors, seen a little from above, a lone subject three-quarter on from its front and turned into the frame; the camera never rolls. One subject is sized by shotSize (close: its box spans 90% of the frame; medium: 55%; wide: 25%); two are sized by how far apart their screen points are, and kept about as far from the camera as each other (a two-shot, not one subject looming over the other). Moves the camera actor named camera (default ShotCamera), or spawns a CineCameraActor under that label when no actor has it, and sets its focal length (focalLength; else 85, 50 or 24 mm by shot size, 35 mm for two subjects) and its manual focus on the first subject, all in one undo step. dryRun answers the same without moving or spawning anything. Each subject comes back with its target, where it landed (screen) and how hidden it is. Refused, changing nothing, with ACTOR_NOT_FOUND (a subject is not in the level; missing lists it), NO_CLEAR_SHOT (no place found sees every subject at least half clear with the camera out of solid geometry: the best one tried is in the details), INVALID_ARGUMENT (a subject that draws nothing, framing points that do not fit the subjects, focalLength on a plain camera, a camera actor with no camera component).',
    whenToUse: [
      'A camera must show one or two actors well composed (on the thirds, a two-shot of a conversation) without working out where it stands and where it points.',
      'Setting up the camera of a cinematic shot or a screenshot; a Level Sequence can then cut to it (add_camera_cut_track).',
      'Checking whether an actor can be seen clearly at all from around it: dryRun answers NO_CLEAR_SHOT when nothing can.',
    ],
    whenNotToUse: [
      'Moving the editor viewport rather than a camera actor: use control_editor set_camera or focus_actor.',
      'Animating a camera over time: key its transform in a Level Sequence (add_keyframe).',
      'Changing only a camera\'s lens, focus or filmback: use configure_cinematic setting=camera.',
    ],
    inputProps: {
      subjects: { type: 'array', minItems: 1, maxItems: 2, items: { type: 'string' }, description: 'The one or two actors to frame, by exact name. Each is framed by the box of what it draws: its centre goes to its framing point, and its size sets the distance.' },
      framing: {
        type: 'array', minItems: 1, maxItems: 2,
        items: { type: 'object', additionalProperties: false, required: ['x', 'y'], properties: {
          x: { type: 'number', minimum: -1, maximum: 1, description: 'Left edge -1, centre 0, right edge 1; the third lines are at -0.333 and 0.333.' },
          y: { type: 'number', minimum: -1, maximum: 1, description: 'Bottom -1, centre 0, top 1.' },
        } },
        description: 'Where each subject\'s centre should sit on screen, one {x, y} per subject in the order of subjects (default: one subject at {x: -0.333, y: 0}, two at {x: -0.333, y: 0} and {x: 0.333, y: 0}). Two subjects need points apart from each other.',
      },
      shotSize: { type: 'string', enum: ['close', 'medium', 'wide'], description: 'One subject: how much of the frame its box spans, the larger of its height share and its width share (close 90%, medium 55%, the default, wide 25%); it also picks the default focal length. Two subjects are sized by their framing points, so it only picks the lens.' },
      focalLength: { type: 'number', minimum: 4, maximum: 1000, description: 'Focal length in mm for a cine camera (default by shotSize: close 85, medium 50, wide 24; two subjects 35), kept within what its lens allows. A plain camera actor has no lens: its own field of view is used and focalLength is refused.' },
      camera: { type: 'string', description: 'The camera actor to move (a CineCameraActor or a CameraActor), by name; when no actor has this name a CineCameraActor is spawned with it as its label (default ShotCamera, so repeated calls move the same camera).' },
      dryRun: { type: 'boolean', description: 'Find the shot and answer without moving or spawning anything (default false).' },
    },
    required: ['subjects'],
    outputProps: {
      camera: { type: 'string', description: 'The camera\'s label.' },
      spawned: { type: 'boolean', description: 'The camera was spawned by this call (with dryRun: would be).' },
      location: { type: 'array', items: { type: 'number' }, description: 'Where the camera stands, as [x, y, z].' },
      rotation: { type: 'array', items: { type: 'number' }, description: 'Its rotation as [pitch, yaw, roll]; roll is always 0.' },
      fieldOfView: { type: 'number', description: 'Horizontal field of view in degrees.' },
      focalLength: { type: 'number', description: 'Cine camera: the focal length set, in mm.' },
      focusDistance: { type: 'number', description: 'Cine camera: the manual focus distance set, in cm (to the first subject\'s centre).' },
      subjects: { type: 'array', description: 'Each subject as framed.', items: { type: 'object', additionalProperties: false, properties: {
        actorName: { type: 'string' },
        target: screenPoint,
        screen: { ...screenPoint, description: 'Where its centre landed, as [x, y].' },
        error: { type: 'number', description: 'How far that is from its target, in the same units (0.02 is about 1% of the frame\'s width).' },
        hidden: { type: 'number', description: 'Share of the sight lines from the camera to it that something else blocks (0-1).' },
      } } },
      fill: { type: 'number', description: 'One subject: the share of the frame its box spans.' },
      dryRun: { type: 'boolean' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope, steps}; the move or spawn and the lens are one step. Absent under dryRun.' },
    },
    outputRequired: [],
    effect: 'write', latency: 'interactive', resources: 'medium', plugins: [],
    exampleInput: { action: 'frame_shot', subjects: ['Hero'], shotSize: 'medium' },
    exampleOutput: { success: true, message: 'Spawned ShotCamera to frame Hero on its mark from 520 cm with a 50 mm lens; nothing in the way.', camera: 'ShotCamera', spawned: true, location: [452.3, 261.1, 182.4], rotation: [-7.15, -150.0, 0], fieldOfView: 26.6, focalLength: 50, focusDistance: 524.8, subjects: [{ actorName: 'Hero', target: [-0.333, 0], screen: [-0.333, 0], error: 0, hidden: 0 }], fill: 0.55, dryRun: false },
  }),
  buildRecord({
    id: 'sequence.planner.fly_through', action: 'fly_through', family: F, domain: D,
    topics: ['fly through', 'camera fly through', 'flythrough', 'camera flight', 'fly the camera through the level',
      'drone shot', 'smooth camera path', 'camera move between points', 'camera path around the walls', 'move the camera along a path in a cutscene', 'add a camera that follows a path'],
    summary: 'Fly a camera through points of the level and key the flight into a Level Sequence, never nearer to geometry than a clearance: between two points the camera goes straight when nothing is in the way, else round or over what is (a search through free space, cut short wherever a straight line is clear), and the corners are smoothed into one minimum-snap curve (unbroken in speed, acceleration and jerk) at rest at both ends, timed by distance over seconds (default the path length at 3 m/s). It faces lookAt (an actor) the whole way, else the way ahead. Keys every tenth of a second go on a transform track of its own (an earlier one of that camera is replaced: replacedTrack says so), with a camera cut to it over the flight and the playback range grown to hold it, all in one undo step, from the sequence\'s playback start; the camera is the actor named camera (default FlyCamera), or a CineCameraActor spawned under that label. dryRun answers the corners and the length without writing. Refused, changing nothing, with POINT_IN_SOLID (a point nearer to geometry than clearanceCm; point gives its index), NO_PATH (no way through free space joins two points, or the smoothed curve cannot be kept clear), ACTOR_NOT_FOUND (lookAt), INVALID_SEQUENCE, INVALID_ARGUMENT.',
    whenToUse: [
      'A camera must move smoothly through a level (a fly-through, a drone shot, a reveal) without working out keys or clipping through walls.',
      'A cinematic needs a camera move between given places, looking at one actor all the way.',
    ],
    whenNotToUse: [
      'A still camera framing actors: use frame_shot.',
      'Keying one transform by hand: use add_keyframe.',
    ],
    inputProps: {
      sequencePath: { type: 'string', description: 'The Level Sequence to key the flight into (/Game/...); the keys start at its playback start.' },
      through: {
        type: 'array', minItems: 2, maxItems: 16,
        items: { type: 'object', additionalProperties: false, required: ['x', 'y', 'z'], properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } } },
        description: 'The points the camera passes, in order, in cm (2-16). Each must stand at least clearanceCm from geometry (a point beside a wall or near the floor is POINT_IN_SOLID).',
      },
      lookAt: { type: 'string', description: 'An actor the camera faces the whole way (the middle of what it draws); left out, the camera faces the way it is going.' },
      seconds: { type: 'number', minimum: 0.5, maximum: 600, description: 'How long the flight takes (0.5-600; default its length at 300 cm a second, at least 1).' },
      clearanceCm: { type: 'number', minimum: 10, maximum: 500, description: 'How far from geometry the camera stays, in cm (default 50): the straight lines between corners keep all of it, the smoothed curve at least 80% of it. A gap narrower than twice this cannot be flown through.' },
      camera: { type: 'string', description: 'The camera actor to fly, by name; when no actor has this name a CineCameraActor is spawned with it as its label (default FlyCamera).' },
      dryRun: { type: 'boolean', description: 'Plan the flight and answer without writing anything (default false).' },
    },
    required: ['sequencePath', 'through'],
    outputProps: {
      camera: { type: 'string', description: 'The camera\'s label.' },
      spawned: { type: 'boolean', description: 'The camera was spawned by this call (with dryRun: would be).' },
      sequencePath: { type: 'string' },
      seconds: { type: 'number', description: 'How long the flight takes.' },
      lengthCm: { type: 'number', description: 'How far the camera flies.' },
      keys: { type: 'number', description: 'Transform keys written (ten a second).' },
      corners: { type: 'array', items: { type: 'array', items: { type: 'number' } }, description: 'The corners the curve passes, as [x, y, z], the given points among them (64 at most).' },
      bindingGuid: { type: 'string', description: 'The camera\'s binding in the sequence.' },
      startFrame: { type: 'number', description: 'First frame of the flight, at the sequence\'s display rate.' },
      endFrame: { type: 'number', description: 'Its last frame.' },
      playbackGrown: { type: 'boolean', description: 'The playback range was lengthened to hold the flight.' },
      cameraCut: { type: 'boolean', description: 'A camera cut to the camera covers the flight.' },
      replacedTrack: { type: 'boolean', description: 'The camera already had a transform track in this sequence, and the flight replaced it (its keys are gone; undo brings them back).' },
      dryRun: { type: 'boolean' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope, steps}; the camera, its keys and the cut are one step. Absent under dryRun.' },
    },
    outputRequired: [],
    effect: 'write', latency: 'interactive', resources: 'medium', plugins: SEQ_PLUGINS,
    exampleInput: { action: 'fly_through', sequencePath: '/Game/Cinematics/SEQ_Tour', through: [{ x: 0, y: 0, z: 200 }, { x: 1500, y: 600, z: 300 }], lookAt: 'Statue' },
    exampleOutput: { success: true, message: 'Flew FlyCamera through 2 point(s) in 5.4 s along 1625 cm, 4 corner(s), never nearer to geometry than 40 cm; 55 key(s) in SEQ_Tour.', camera: 'FlyCamera', spawned: true, seconds: 5.42, lengthCm: 1625, keys: 55, startFrame: 0, endFrame: 130, playbackGrown: false, cameraCut: true, dryRun: false },
  }),
  buildRecord({
    id: 'sequence.planner.auto_edit', action: 'auto_edit', family: F, domain: D,
    topics: ['auto edit', 'edit the cameras', 'cut between cameras', 'camera cuts', 'edit a cinematic', 'choose camera angles',
      'shot editing', '180 degree rule', 'cut a scene', 'which camera when'],
    summary: 'Cut a Level Sequence between its cameras the way an editor would, as its camera cut track: the playback range is split into segments (segmentSeconds, default 0.5), and at each segment\'s middle every camera is scored by how it shows the subjects as the sequence plays them (each subject hidden behind something or out of frame, the first, the main one, counting double; the main one too small or too large), and every cut by its jump (two cameras within 30 degrees of each other round the main subject) and its crossing of the line between the first two subjects. The cheapest edit whose shots all last minShotSeconds to maxShotSeconds (default 1.5 to 8) is found by dynamic programming over segment, camera and time held, and replaces the camera cut track\'s sections, cameras bound to the sequence when they are not, in one undo step. dryRun answers the shots without writing. Refused, changing nothing, with NO_CUT (some moment no camera sees the main subject: unseenSeconds lists when), ACTOR_NOT_FOUND, INVALID_SEQUENCE, INVALID_ARGUMENT (fewer than 2 cameras, a range shorter than the shortest shot).',
    whenToUse: [
      'A scene has several cameras and needs cutting between them: which camera is on when, without cutting across the line or jumping between near-identical angles.',
      'Re-cutting after the action or the cameras changed: run it again, it replaces the cuts.',
    ],
    whenNotToUse: [
      'Placing one camera on a shot: use frame_shot.',
      'Moving a camera along a path: use fly_through.',
      'Adding one cut by hand: use add_cinematic_track kind=camera_cut.',
    ],
    inputProps: {
      sequencePath: { type: 'string', description: 'The Level Sequence to cut; its playback range is the range edited.' },
      cameras: { type: 'array', minItems: 2, maxItems: 12, items: { type: 'string' }, description: 'The camera actors to cut between (2-12), by name; where the sequence moves one, it is judged where the sequence has it.' },
      subjects: { type: 'array', minItems: 1, maxItems: 4, items: { type: 'string' }, description: 'The actors the cut serves (1-4), most important first: the first must be seen at every moment (NO_CUT otherwise), and the line between the first two is the one cuts should not cross.' },
      segmentSeconds: { type: 'number', minimum: 0.1, maximum: 5, description: 'How finely the range is judged, in seconds (default 0.5): cuts fall on these steps. At most 2400 steps are judged; past them the last shot runs on to the end, and a warning says how long that is.' },
      minShotSeconds: { type: 'number', minimum: 0.1, maximum: 120, description: 'Shortest shot, in seconds (default 1.5; at least segmentSeconds).' },
      maxShotSeconds: { type: 'number', minimum: 0.1, maximum: 600, description: 'Longest shot, in seconds (default 8; at least minShotSeconds).' },
      dryRun: { type: 'boolean', description: 'Find the edit and answer without writing it (default false).' },
    },
    required: ['sequencePath', 'cameras', 'subjects'],
    outputProps: {
      sequencePath: { type: 'string' },
      shots: { type: 'array', description: 'The edit, in order.', items: { type: 'object', additionalProperties: false, properties: {
        camera: { type: 'string' },
        startFrame: { type: 'number', description: 'At the sequence\'s display rate.' },
        endFrame: { type: 'number' },
      } } },
      camerasUsed: { type: 'array', items: { type: 'string' }, description: 'The cameras the edit cuts to, in order of first use.' },
      cuts: { type: 'number', description: 'Cuts between shots.' },
      crossings: { type: 'number', description: 'Cuts that cross the line between the first two subjects (0 unless no other edit fits).' },
      segments: { type: 'number', description: 'Segments judged.' },
      dryRun: { type: 'boolean' },
      undo: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'What editor undo takes back: {undoable, transactionScope, steps}; every cut is one step. Absent under dryRun.' },
    },
    outputRequired: [],
    effect: 'write', latency: 'interactive', resources: 'medium', plugins: SEQ_PLUGINS,
    exampleInput: { action: 'auto_edit', sequencePath: '/Game/Cinematics/SEQ_Talk', cameras: ['CamWide', 'CamOverA', 'CamOverB'], subjects: ['Hero', 'Rival'] },
    exampleOutput: { success: true, message: 'Cut 4 shot(s) from 3 of 3 camera(s) over 12.0 s (shots 1.5 to 8.0 s); no cut crosses the line.', shots: [{ camera: 'CamWide', startFrame: 0, endFrame: 72 }], cuts: 3, crossings: 0, segments: 24, dryRun: false },
  }),
  buildRecord({
    id: 'sequence.planner.audit_sequence', action: 'audit_sequence', family: F, domain: D,
    topics: ['audit sequence', 'broken bindings', 'unbound possessable', 'camera cut gaps', 'jump cut', '180 degree rule', 'crossing the line', 'screen direction', 'cinematic qa', 'sequencer errors'],
    summary: 'Check a Level Sequence for what plays wrong, as one list of findings each with its check, kind, subject, detail and whether it is a defect. bindings: a possessable bound to no actor in the open level (unbound_possessable), a spawnable with no template (spawnable_no_template), a binding or track with nothing in it (empty_binding, empty_track: notes), a section outside the playback range (section_outside_range: a note), a camera cut to no binding or to a binding that is no camera (camera_cut_missing_binding, camera_cut_not_camera), a stretch of the range no cut covers (camera_gap), and a sub-sequence that is missing or plays itself (sub_sequence_missing, sub_sequence_cycle). continuity: each cut between two cameras, both posed as the sequence plays them (the outgoing camera on the frame before the cut), judged with the subjects: a jump cut (under 30 degrees apart round the main subject with its size on screen within 1.25 times), crossing the line between the first two subjects, and the main subject\'s screen direction flipping while it moves. cuts lists every cut judged. Read only.',
    whenToUse: ['Before rendering or review: bindings that lost their actor, gaps in the camera cuts, or cuts that break continuity.', 'After auto_edit or a hand edit: check the cuts against the 180-degree rule and for jump cuts.'],
    whenNotToUse: ['Making the cuts: use auto_edit.', 'Listing the bindings: use get_bindings.'],
    inputProps: {
      sequencePath: { type: 'string', description: 'The Level Sequence to check.' },
      checks: { type: 'array', items: { type: 'string', enum: ['bindings', 'continuity'] }, description: 'Which checks (default both). Another name is INVALID_ARGUMENT.' },
      subjects: { type: 'array', maxItems: 4, items: { type: 'string' }, description: 'The actors continuity judges, most important first: the first is the main subject, the line runs between the first two. Without them, the first two non-camera actors the sequence binds are taken. A name not in the open level is ACTOR_NOT_FOUND.' },
    },
    required: ['sequencePath'],
    outputProps: {
      verdict: { type: 'string', description: 'issues when a finding is a defect, else clean.' },
      sequence: { type: 'string', description: 'The sequence checked.' },
      findings: { type: 'array', description: 'Findings: {check, kind, defect, subject, detail}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      defects: { type: 'number', description: 'Findings that are defects (the rest are notes).' },
      cuts: { type: 'array', description: 'Each cut continuity judged: {frame, from, to, angleDegrees, sizeRatio, findings}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      cutsNotJudged: { type: 'number', description: 'Cuts to or from a camera bound inside a nested sequence, which continuity does not judge.' },
      bindings: { type: 'number', description: 'Bindings in the sequence.' },
    },
    outputRequired: [],
    effect: 'read', latency: 'interactive', resources: 'medium', plugins: SEQ_PLUGINS,
    exampleInput: { action: 'audit_sequence', sequencePath: '/Game/Cinematics/SEQ_Talk', subjects: ['Hero', 'Rival'] },
    exampleOutput: { success: true, message: '1 defect(s) and 0 note(s) in SEQ_Talk, 3 cut(s) judged.', verdict: 'issues', defects: 1, findings: [{ check: 'continuity', kind: 'line_crossed', defect: true, subject: 'CamOverA -> CamOverB', detail: 'the cut crosses the line of action between Hero and Rival: they swap sides of the frame' }] },
  }),
];
