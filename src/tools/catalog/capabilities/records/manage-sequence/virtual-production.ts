/**
 * Virtual production records: DMX libraries (verify_dmx_library, patch_dmx_fixtures), nDisplay cluster
 * configurations (verify_ndisplay_config, make_ndisplay_config) and Live Link bindings (verify_live_link,
 * bind_live_link_subject), answered by the EngineWireCinematics domain pack
 * (plugins/EngineWire/Source/EngineWireCinematics/Private/Dmx/, NDisplay/ and LiveLink/). The replay fidelity and
 * killcam checks (verify_replay, fix_replay_coverage) live in replay-fidelity.ts. A fixture patch takes a run of channels
 * from its starting address in a universe of 512; the checks and the patcher share one solver. An nDisplay config is
 * checked the way the cluster starts it, and the wall generator's output passes those checks.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildRecord } from '../gameplay/helpers.js';

const T = 'manage_sequence';
const F = 'virtual_production';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });

const DMX_CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (no_fixture_type, bad_mode, overlap, past_end, unreachable), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: no_ports, unused_fixture_type, functions_past_span; check, count, text, at.'),
  library: STR('The DMX library read.'),
  fixtureTypes: NUM('Fixture types in the library.'),
  patches: NUM('Fixture patches in the library.'),
  universes: NUM('Universes the patches use.'),
  rows: ROWS('One per universe used: universe, patches, channelsUsed, largestGap (the longest run of free channels), inPorts (a port of the library sends it).'),
};

const NDISPLAY_CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (no_nodes, no_primary, port_clash, no_host, empty_window, window_overlap, empty_viewport, viewport_outside_window, viewport_overlap, no_projection, unknown_projection, missing_projection_target, missing_view_point, missing_calibration_file), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: single_node, idle_node, disabled_viewport, headless_node; check, count, text, at.'),
  config: STR('The config read: the asset path or the actor\'s label.'),
  primaryNode: STR('The primary node\'s id.'),
  nodes: NUM('Cluster nodes.'),
  viewports: NUM('Viewports on all nodes.'),
  rows: ROWS('One per node: node, host, window (WxH at X,Y), viewports, primary, headless.'),
};

const LIVE_LINK_CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (unknown_subject, role_unsupported, disabled_subject, dead_source, no_data, no_controller, no_target, double_driven, not_following, missing_preset_subject), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: no_subjects, unbound_subject, not_evaluating, editor_update_off; check, count, text, at.'),
  subjects: NUM('Subjects the Live Link client holds.'),
  bindings: NUM('Bindings read: one per controller of each Live Link controller component.'),
  subjectRows: ROWS('One per subject: name, role, source (its type, empty for a virtual subject), enabled, hasData.'),
  rows: ROWS('One per binding: actor, component, subject, role, controller, target, and errorCm / errorDeg from the latest frame where the follow check ran.'),
};

export const VIRTUAL_PRODUCTION_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_dmx_library`, action: 'verify_dmx_library', family: F,
    topics: ['check dmx library', 'dmx patch clash', 'dmx address overlap', 'lighting fixture patch', 'dmx universe', 'stage lighting check'],
    summary: 'Check a DMX library\'s fixture patch, changing nothing: each patch takes its mode\'s channels from its starting address in its universe. Problems: no_fixture_type, bad_mode (the active mode is missing or has no channels), overlap (two patches share channels, so one console value drives both), past_end (a patch runs past channel 512), unreachable (its universe is in none of the library\'s ports). Notes: no_ports (nothing is sent until ports are added), unused_fixture_type, functions_past_span. One row per universe: how full it is and its largest free run. Refused with ASSET_NOT_FOUND, DMX_NOT_BUILT (the EngineWireDMX bridge plugin is off: enable_plugin DMXEngine turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s DMXEngine lacks the API the bridge is written against).',
    whenToUse: ['A DMX rig should be checked before a show or a virtual production shoot: clashing addresses, patches past 512, universes not sent.'],
    whenNotToUse: ['Fixtures should be added or clashes fixed (patch_dmx_fixtures).'],
    inputProps: { libraryPath: STR('The DMX library.') },
    required: ['libraryPath'],
    outputProps: DMX_CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'instant', resources: 'low', editorStates: ['edit', 'pie'], plugins: ['DMXEngine'],
    exampleInput: { action: 'verify_dmx_library', libraryPath: '/Game/DMX/DL_Stage' },
    exampleOutput: { success: true, message: 'DL_Stage: 48 patches in 2 universes; problems.', verdict: 'problems', problems: [{ check: 'overlap', count: 1, text: 'Patches sharing channels in one universe: one console value drives both fixtures.', at: ['Wash 3 and Spot 1 (universe 1, channels 40-45)'] }], patches: 48, universes: 2 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.patch_dmx_fixtures`, action: 'patch_dmx_fixtures', family: F,
    topics: ['patch dmx fixtures', 'auto address dmx', 'add lighting fixtures', 'fix dmx clashes', 'make dmx library', 'repatch dmx'],
    summary: 'Add fixtures to a DMX library (made when missing) and give them addresses: in the order asked for, each takes the first run of free channels that holds it, around the patches already there, from firstUniverse on, never back to an earlier universe (so a rig stays in sequence on the console). A fixture is a type in the library (fixtureType, mode) or a generic one of channels 8-bit functions (made once and reused). With repatch, the patches that overlap another (the later of the two) or run past 512 are taken up and placed again the same way; sound patches never move. Everything is solved first, so a rig that does not fit changes nothing (NO_ROOM). The library is saved; then verify_dmx_library\'s checks answer. Refused with INVALID_ARGUMENT, NO_ROOM, DMX_NOT_BUILT (the EngineWireDMX bridge plugin is off: enable_plugin DMXEngine turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s DMXEngine lacks the API the bridge is written against).',
    whenToUse: ['Lighting fixtures should be added to a DMX rig with clean addresses.', 'A library\'s overlapping or past-512 patches should be fixed without moving the rest.'],
    whenNotToUse: ['The library should only be checked (verify_dmx_library).'],
    inputProps: {
      libraryPath: STR('The DMX library, made when missing (a content path like /Game/DMX/DL_Stage).'),
      fixtures: { type: 'array', items: { type: 'object', additionalProperties: false, properties: {
        fixtureType: STR('A fixture type in the library.'),
        mode: { type: 'number', minimum: 0, description: 'The fixture type\'s mode (default 0).' },
        channels: { type: 'number', minimum: 1, maximum: 512, description: 'Instead of fixtureType: a generic fixture of this many channels.' },
        count: { type: 'number', minimum: 1, maximum: 4096, description: 'How many (default 1); several are named "<name> 1", "<name> 2", ...' },
        name: STR('The patch name (default the type\'s).'),
      } }, description: 'The fixtures to add, in console order.' },
      repatch: { type: 'boolean', description: 'Also place again the patches that overlap or run past 512 (default false).' },
      firstUniverse: { type: 'number', minimum: 1, description: 'The first universe to patch into (default 1).' },
      maxUniverse: { type: 'number', minimum: 1, description: 'The last universe to use (default the highest the library\'s ports send, or firstUniverse + 63).' },
    },
    required: ['libraryPath'],
    outputProps: {
      ...DMX_CHECKS,
      libraryPath: STR('The library patched.'),
      created: { type: 'boolean', description: 'The library was made.' },
      placed: ROWS('The fixtures added: name, objectPath (the patch entity, for inspect set_property), universe, address, channels.'),
      moved: ROWS('The patches placed again: name, objectPath, universe, address, channels.'),
      saved: { type: 'boolean', description: 'The library was saved.' },
    },
    outputRequired: ['verdict', 'libraryPath'],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['edit'], plugins: ['DMXEngine'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'patch_dmx_fixtures', libraryPath: '/Game/DMX/DL_Stage', fixtures: [{ channels: 16, count: 24, name: 'Wash' }, { channels: 20, count: 8, name: 'Spot' }] },
    exampleOutput: { success: true, message: 'Patched 32 fixtures and moved 0 in DL_Stage; ok.', verdict: 'ok', libraryPath: '/Game/DMX/DL_Stage.DL_Stage', created: true, placed: [{ name: 'Wash 1', objectPath: '/Game/DMX/DL_Stage.DL_Stage:Wash 1_0', universe: 1, address: 1, channels: 16 }], saved: true },
  }),
  buildRecord({
    parentTool: T, id: `${T}.verify_ndisplay_config`, action: 'verify_ndisplay_config', family: F,
    topics: ['check ndisplay config', 'led wall config', 'display cluster check', 'ndisplay viewport overlap', 'ndisplay projection policy', 'icvfx wall check'],
    summary: 'Check an nDisplay config (an nDisplay config asset, or a root actor in the level) the way the cluster would start it, changing nothing. Problems: no_nodes, no_primary (the primary node is not a node), port_clash (sync and event ports zero or shared), no_host, empty_window, window_overlap (non-headless windows overlapping on one host), empty_viewport, viewport_outside_window, viewport_overlap (enabled viewports overlapping in one window), no_projection, unknown_projection (a policy this engine does not have), missing_projection_target (mesh_component not a mesh with a mesh set, camera_component not an nDisplay camera, a reference viewport not on the node), missing_view_point, missing_calibration_file (file, inifile or pfm not on disk). Notes: single_node, idle_node, disabled_viewport, headless_node. One row per node. Refused with ASSET_NOT_FOUND, NOT_FOUND, NDISPLAY_NOT_BUILT (the EngineWireNDisplay bridge plugin is off: enable_plugin nDisplay turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s nDisplay lacks the API the bridge is written against).',
    whenToUse: ['An nDisplay LED wall or projection config should be checked before a stage day: overlapping windows or viewports, projection meshes and cameras that are not there, missing calibration files, a bad primary node.'],
    whenNotToUse: ['A new wall config should be made (make_ndisplay_config).'],
    inputProps: { assetPath: STR('The nDisplay config asset.'), actorName: STR('Instead: an nDisplay root actor in the level (the Play level when playing).') },
    required: [],
    outputProps: NDISPLAY_CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'instant', resources: 'low', editorStates: ['edit', 'pie'], plugins: ['nDisplay'],
    exampleInput: { action: 'verify_ndisplay_config', assetPath: '/Game/nDisplay/NDC_Stage' },
    exampleOutput: { success: true, message: '/Game/nDisplay/NDC_Stage.NDC_Stage: 4 nodes, 4 viewports; problems.', verdict: 'problems', problems: [{ check: 'missing_projection_target', count: 1, text: 'Projection parameters naming a component that is not there or not of its kind (or a static mesh component with no mesh), or a viewport not on the node.', at: ['Node_2/VP_Panel_2_0 (Mesh: Panel_2_0)'] }], nodes: 4, viewports: 4 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_ndisplay_config`, action: 'make_ndisplay_config', family: F,
    topics: ['make ndisplay config', 'create led wall', 'ndisplay wall setup', 'new display cluster', 'icvfx wall', 'tiled display wall'],
    summary: 'Make an nDisplay config for a flat tiled wall: columns x rows panels of panelSizeCm, standing distanceCm in front of the view point with the bottom row on the floor, each panel a mesh in the root actor that one cluster node renders onto (a Mesh projection viewport filling that node\'s window of the given resolution). Nodes are spread round-robin over the hosts, windows side by side on each host; Node_0 is primary. The asset is saved and checked with verify_ndisplay_config\'s checks; with actorName a root actor is placed in the level, which needs an editor that renders (its preview starts at once). Refused with INVALID_ARGUMENT, NO_RENDERER (actorName in an editor run without a renderer; nothing is made), NDISPLAY_NOT_BUILT (the EngineWireNDisplay bridge plugin is off: enable_plugin nDisplay turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s nDisplay lacks the API the bridge is written against).',
    whenToUse: ['An LED wall or tiled display should be set up in nDisplay to start from: one node per panel, meshes, viewports and hosts in place.'],
    whenNotToUse: ['An existing config should only be checked (verify_ndisplay_config).'],
    inputProps: {
      columns: { type: 'number', minimum: 1, maximum: 16, description: 'Panels across (default 2).' },
      rows: { type: 'number', minimum: 1, maximum: 8, description: 'Panels up (default 1).' },
      panelSizeCm: { type: 'object', additionalProperties: false, properties: { x: NUM('Width, cm (default 500).'), y: NUM('Height, cm (default 300).') }, description: 'One panel\'s size.' },
      resolution: { type: 'object', additionalProperties: false, properties: { x: NUM('Pixels across (default 1920).'), y: NUM('Pixels up (default 1080).') }, description: 'One panel\'s pixels, its node\'s window size.' },
      hosts: { type: 'array', items: { type: 'string' }, description: 'The render machines\' addresses, used in turn (default 127.0.0.1).' },
      distanceCm: { type: 'number', minimum: 50, description: 'How far the wall stands in front of the view point (default 500).' },
      path: STR('The folder for the asset (default /Game/nDisplay).'),
      name: STR('The asset name (default NDC_Wall; made unique when taken).'),
      actorName: STR('Also place a root actor with this label in the level.'),
      location: { type: 'object', additionalProperties: false, properties: { x: NUM('X'), y: NUM('Y'), z: NUM('Z') }, description: 'Where the placed actor stands (default the origin).' },
    },
    required: [],
    outputProps: {
      ...NDISPLAY_CHECKS,
      assetPath: STR('The config made.'),
      panels: NUM('Panels (and nodes).'),
      wallWidthCm: NUM('The wall\'s width.'),
      wallHeightCm: NUM('The wall\'s height.'),
      saved: { type: 'boolean', description: 'The asset was saved.' },
      actorName: STR('The placed root actor\'s label (empty when none was placed).'),
    },
    outputRequired: ['verdict', 'assetPath'],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['edit'], plugins: ['nDisplay'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'make_ndisplay_config', columns: 4, rows: 2, panelSizeCm: { x: 250, y: 250 }, hosts: ['10.0.0.11', '10.0.0.12'], actorName: 'Wall' },
    exampleOutput: { success: true, message: 'Made NDC_Wall: a 4x2 wall on 8 nodes; ok.', verdict: 'ok', assetPath: '/Game/nDisplay/NDC_Wall.NDC_Wall', panels: 8, wallWidthCm: 1000, wallHeightCm: 500, saved: true, actorName: 'Wall' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.verify_live_link`, action: 'verify_live_link', family: F,
    topics: ['check live link', 'live link subjects', 'mocap binding check', 'camera tracking check', 'live link controller', 'tracker not moving'],
    summary: 'Check the Live Link client\'s subjects and every Live Link controller component in the level (the Play level when playing), changing nothing. Problems: unknown_subject, role_unsupported (the subject cannot be read in the binding\'s role), disabled_subject, dead_source (its source is no longer valid), no_data (no frame yet), no_controller, no_target (the driven component is missing or of the wrong kind), double_driven (one component driven by two Live Link components), not_following (a transform target is more than 1 cm or 0.5 degrees from where the subject\'s latest frame and the controller\'s offset put it; checked where the controller runs, in Play or in the editor when it updates there), missing_preset_subject (with presetPath). Notes: no_subjects, unbound_subject, not_evaluating, editor_update_off. Refused with ASSET_NOT_FOUND, LIVELINK_NOT_BUILT (the EngineWireLiveLink bridge plugin is off: enable_plugin LiveLink turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s LiveLink lacks the API the bridge is written against).',
    whenToUse: ['Live Link tracking should be checked before a shoot or a mocap session: subjects missing or silent, bindings to the wrong role, props or cameras not following their tracker.'],
    whenNotToUse: ['An actor should be bound to a subject (bind_live_link_subject).'],
    inputProps: { presetPath: STR('Also check a Live Link preset\'s subjects are all present.') },
    required: [],
    outputProps: { ...LIVE_LINK_CHECKS, playing: { type: 'boolean', description: 'The Play level was read.' } }, outputRequired: ['verdict'],
    effect: 'read', latency: 'instant', resources: 'low', editorStates: ['edit', 'pie'], plugins: ['LiveLink'],
    exampleInput: { action: 'verify_live_link' },
    exampleOutput: { success: true, message: 'Live Link: 3 subjects, 2 bindings; problems.', verdict: 'problems', problems: [{ check: 'no_data', count: 1, text: 'Bindings to a subject that has no frame yet: its source sends nothing.', at: ['CineCamera.LiveLinkController (CamTracker as Camera)'] }], subjects: 3, bindings: 2 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.bind_live_link_subject`, action: 'bind_live_link_subject', family: F,
    topics: ['bind live link subject', 'drive actor from live link', 'attach tracker to camera', 'live link controller setup', 'broadcast actor live link', 'mocap stand-in'],
    summary: 'Bind an actor to a Live Link subject: it gets a Live Link controller component (or the one already reading that subject) whose controller for the role (default the subject\'s own, else Transform) drives componentName (default the root, or the first component of the kind the controller drives). With broadcastFrom, the subject is another actor of the level broadcasting itself with the engine\'s Live Link Broadcast component, a stand-in for a tracker in rehearsal. The broadcast and the binding then run once, as an editor frame would, and verify_live_link\'s checks answer for the actor. Refused with INVALID_ARGUMENT, NOT_FOUND, NO_CONTROLLER, NO_TARGET (nothing is made), PIE_ACTIVE, LIVELINK_NOT_BUILT (the EngineWireLiveLink bridge plugin is off: enable_plugin LiveLink turns it on), ENGINE_VERSION_UNSUPPORTED, or BROADCAST_UNAVAILABLE (broadcastFrom on an engine without the Broadcast component).',
    whenToUse: ['A camera, prop or light should follow a tracker or another actor through Live Link.'],
    whenNotToUse: ['The level\'s Live Link setup should only be checked (verify_live_link).'],
    inputProps: {
      actorName: STR('The actor to drive.'),
      subject: STR('The Live Link subject.'),
      role: STR('The role to read the subject in: Transform, Camera, Light, Animation, Basic (default the subject\'s role, else Transform).'),
      componentName: STR('The component to drive (default the root, or the first of the kind the controller drives).'),
      worldTransform: { type: 'boolean', description: 'Apply the frame in world space rather than relative to the parent (default the controller\'s, relative).' },
      updateInEditor: { type: 'boolean', description: 'Also follow the subject in the editor, not only in Play (default true).' },
      broadcastFrom: STR('An actor of the level to broadcast as the subject (a Live Link Broadcast component, made when it has none).'),
    },
    required: ['actorName', 'subject'],
    outputProps: {
      ...LIVE_LINK_CHECKS,
      actorName: STR('The actor bound.'),
      component: STR('Its Live Link controller component.'),
      created: { type: 'boolean', description: 'The component was made.' },
      subject: STR('The subject.'),
      role: STR('The role it is read in.'),
      target: STR('The component driven.'),
      broadcast: STR('The broadcast component on broadcastFrom (empty without it).'),
    },
    outputRequired: ['verdict', 'actorName', 'target'],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['edit'], plugins: ['LiveLink'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'bind_live_link_subject', actorName: 'HeroProp', subject: 'PropTracker', broadcastFrom: 'StandIn' },
    exampleOutput: { success: true, message: 'Bound HeroProp.DefaultSceneRoot to PropTracker as Transform; ok.', verdict: 'ok', actorName: 'HeroProp', component: 'LiveLinkController', created: true, subject: 'PropTracker', role: 'Transform', target: 'DefaultSceneRoot', broadcast: 'LiveLinkBroadcast' },
  }),
];
