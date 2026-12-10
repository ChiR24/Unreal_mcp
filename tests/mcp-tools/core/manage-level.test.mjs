#!/usr/bin/env node
/**
 * manage_level Tool Integration Tests
 * Covers all manage_level actions with real level package paths and deterministic cleanup.
 */

import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/WorldAssets';
const ts = Date.now();
const MAIN_LEVEL = `${TEST_FOLDER}/LevelMain_${ts}`;
const SUB_LEVEL = `${TEST_FOLDER}/LevelSub_${ts}`;
const SAVE_AS_LEVEL = `${TEST_FOLDER}/LevelSaveAs_${ts}`;
const SAVE_LEVEL_AS = `${TEST_FOLDER}/LevelSaveLevelAs_${ts}`;
const EXPORTED_LEVEL = `${TEST_FOLDER}/LevelExported_${ts}`;
const IMPORTED_LEVEL = `${TEST_FOLDER}/LevelImported_${ts}`;
const DUPLICATED_LEVEL = `${TEST_FOLDER}/LevelDuplicated_${ts}`;
const RENAMED_LEVEL_NAME = `LevelRenamed_${ts}`;
const RENAMED_LEVEL = `${TEST_FOLDER}/${RENAMED_LEVEL_NAME}`;
const MOVED_LEVEL = `${TEST_FOLDER}/LevelMoved_${ts}`;
const SAVE_VIA_SAVE_LEVEL = `${TEST_FOLDER}/LevelSaveViaSave_${ts}`;
const TEST_ACTOR = `LevelActor_${ts}`;
const MOVE_ACTOR = `LevelMoveCube_${ts}`;
const MOVE_SIGN = `LevelMoveSign_${ts}`;
const HANG_SYSTEM_NAME = `NS_LevelHang_${ts}`;
const HANG_SYSTEM = `${TEST_FOLDER}/${HANG_SYSTEM_NAME}.${HANG_SYSTEM_NAME}`;
// A second level named as the sublevel, in another folder: the bare name then names two sublevels.
const TWIN_LEVEL = `${TEST_FOLDER}/Twin_${ts}/LevelSub_${ts}`;
const CURRENT_ACTOR = `LevelCurrentCube_${ts}`;
const LEVEL_INSTANCE = `LevelInstance_${ts}`;
const TEMPLATE_MAP = '/Engine/Maps/Templates/Template_Default';
// The open level's own ULevel: with no streaming entry of its own, its bLocked is the lock the Levels panel sets.
const MAIN_PERSISTENT_LEVEL = `${MAIN_LEVEL}.LevelMain_${ts}:PersistentLevel`;

const testCases = [
  // === CREATE / SAVE / LOAD ===
  { scenario: 'CREATE: create_level', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `LevelMain_${ts}`, levelPath: TEST_FOLDER, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success|already exists' },
  { scenario: 'ACTION: save', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'ACTION: save_level alias (levelPath pins the open level)', toolName: 'manage_level', arguments: { action: 'save_level', levelPath: MAIN_LEVEL }, expected: 'success' },
  { scenario: 'ERROR: save refuses a levelPath that is not open', toolName: 'manage_level', arguments: { action: 'save', levelPath: SUB_LEVEL }, expected: 'error|LEVEL_NOT_LOADED' },
  { scenario: 'ACTION: save_as', toolName: 'manage_level', arguments: { action: 'save_as', savePath: SAVE_AS_LEVEL }, expected: 'success' },
  { scenario: 'ACTION: save_level_as', toolName: 'manage_level', arguments: { action: 'save_level_as', savePath: SAVE_LEVEL_AS }, expected: 'success' },
  { scenario: 'ACTION: save with savePath saves as', toolName: 'manage_level', arguments: { action: 'save', savePath: SAVE_VIA_SAVE_LEVEL }, expected: 'success' },
  { scenario: 'Setup: a level named as the sublevel, in another folder', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `LevelSub_${ts}`, levelPath: `${TEST_FOLDER}/Twin_${ts}`, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success|already exists' },
  { scenario: 'Setup: create sublevel', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `LevelSub_${ts}`, levelPath: TEST_FOLDER, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success|already exists' },
  // The sub-level create_level just made is the open one, so this is a real load.
  { scenario: 'ACTION: load', toolName: 'manage_level', arguments: { action: 'load', levelPath: MAIN_LEVEL, streaming: false, saveDirtyPackages: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.reloaded', equals: true, label: 'the level was loaded from disk' }, { path: 'structuredContent.result.alreadyLoaded', equals: false, label: 'it was not the open one' }] },
  { scenario: 'ACTION: load_level alias of the open level reloads nothing and says so', toolName: 'manage_level', arguments: { action: 'load_level', levelPath: MAIN_LEVEL, streaming: false, saveDirtyPackages: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.alreadyLoaded', equals: true, label: 'the level was already open' }, { path: 'structuredContent.result.reloaded', equals: false, label: 'so nothing was loaded' }, { path: 'structuredContent.result.unsaved', equals: false, label: 'and saveDirtyPackages left nothing unsaved' }] },
  { scenario: 'Setup: spawn actor in level', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: TEST_ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'ACTION: load of the open level keeps its unsaved changes and reports them', toolName: 'manage_level', arguments: { action: 'load', levelPath: MAIN_LEVEL, streaming: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.alreadyLoaded', equals: true, label: 'the open level is not loaded again' }, { path: 'structuredContent.result.unsaved', equals: true, label: 'the spawn above left it unsaved, and the reply says so' }, { path: 'structuredContent.result.dirtyWorldPackagesBeforeLoad', gte: 1, label: 'the count agrees (it read 0)' }, { path: 'structuredContent.result.unsavedBy.0.inOpenLevel', equals: true, label: 'the unsaved level is the open one' }, { path: 'structuredContent.result.unsavedBy.0.byYou', equals: true, label: 'and its change is this client\'s' }, { path: 'structuredContent.result.unsavedBy.0.lastAction', includes: 'spawn', label: 'made by the spawn' }] },
  { scenario: 'INFO: the unsaved spawn survived the load', toolName: 'control_actor', arguments: { action: 'find_by_name', name: TEST_ACTOR }, expected: 'success', assertions: [{ path: 'structuredContent.result.count', gte: 1, label: 'nothing was reloaded' }] },
  // A load over unsaved level changes dropped them without a word; it is refused until the caller says save or discard.
  { scenario: 'ERROR: load of another level over unsaved changes is refused and lists them', toolName: 'manage_level', arguments: { action: 'load', levelPath: SAVE_AS_LEVEL, streaming: false }, expected: 'error|DIRTY_PACKAGES', assertions: [{ path: 'structuredContent.typedError.unrealDetail.unsavedBy.0.byYou', equals: true, label: 'with whose change each one holds' }] },
  { scenario: 'ACTION: load with discardUnsaved drops the unsaved changes', toolName: 'manage_level', arguments: { action: 'load', levelPath: SAVE_AS_LEVEL, streaming: false, discardUnsaved: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.reloaded', equals: true, label: 'the other level was loaded' }] },
  { scenario: 'Setup: back to the main level', toolName: 'manage_level', arguments: { action: 'load', levelPath: MAIN_LEVEL, streaming: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'INFO: the dropped spawn is gone', toolName: 'control_actor', arguments: { action: 'find_by_name', name: TEST_ACTOR }, expected: 'success', assertions: [{ path: 'structuredContent.result.count', equals: 0, label: 'discardUnsaved dropped it' }] },

  // The editor's own Add makes the sublevel current, and spawns meant for the open level landed in it: add keeps the level that was current.
  { scenario: 'ADD: add_sublevel', toolName: 'manage_level', arguments: { action: 'add_sublevel', subLevelPath: SUB_LEVEL, parentLevel: MAIN_LEVEL, streamingMethod: 'AlwaysLoaded' }, expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.currentLevel', equals: MAIN_LEVEL, label: 'the open level is still current' }] },
  { scenario: 'ERROR: add_sublevel refuses a parentLevel that is not open', toolName: 'manage_level', arguments: { action: 'add_sublevel', subLevelPath: SUB_LEVEL, parentLevel: SAVE_AS_LEVEL }, expected: 'error|PARENT_LEVEL_NOT_LOADED' },
  { scenario: 'ADD: add_sublevel via levelPath alias', toolName: 'manage_level', arguments: { action: 'add_sublevel', levelPath: SUB_LEVEL, streamingMethod: 'AlwaysLoaded' }, expected: 'success|already exists' },
  { scenario: 'ACTION: load with streaming adds a sub-level', toolName: 'manage_level', arguments: { action: 'load', levelPath: SUB_LEVEL, streaming: true }, expected: 'success|already exists' },
  // Any other method used to become Blueprint while the reply echoed the one asked for.
  { scenario: 'ERROR: add_sublevel refuses a streamingMethod it does not have', toolName: 'manage_level', arguments: { action: 'add_sublevel', subLevelPath: SUB_LEVEL, streamingMethod: 'Kismet' }, expected: 'error|INVALID_PARAMETER_VALUE' },

  // === STREAMING ===
  // The editor world ignores streaming state: stream and unload show and hide the sublevel there (they replied
  // "updated" and changed nothing), and unload says it kept the level loaded.
  { scenario: 'ACTION: stream', toolName: 'manage_level', arguments: { action: 'stream', levelPath: SUB_LEVEL, shouldBeLoaded: true, shouldBeVisible: true }, expected: 'success|already loaded', assertions: [{ path: 'structuredContent.result.world', equals: 'editor', label: 'no Play session, so the editor world' }, { path: 'structuredContent.result.visible', equals: true, label: 'the sublevel is drawn' }] },
  { scenario: 'ACTION: unload', toolName: 'manage_level', arguments: { action: 'unload', levelPath: SUB_LEVEL }, expected: 'success|not loaded', assertions: [{ path: 'structuredContent.result.visible', equals: false, label: 'it is hidden' }, { path: 'structuredContent.result.loaded', equals: true, label: 'the editor keeps it loaded, and the reply warns' }] },
  { scenario: 'ACTION: unload_level alias', toolName: 'manage_level', arguments: { action: 'unload_level', levelName: `LevelSub_${ts}` }, expected: 'success|not loaded', assertions: [{ path: 'structuredContent.result.levelPath', equals: SUB_LEVEL, label: 'the name after the last slash finds it' }] },
  { scenario: 'ERROR: stream refuses a level that is not a sublevel', toolName: 'manage_level', arguments: { action: 'stream', levelPath: `${TEST_FOLDER}/NoSuchSub_${ts}` }, expected: 'error|STREAMING_LEVEL_NOT_FOUND' },

  // === MOVE ACTORS between the open level and its sublevel ===
  { scenario: 'Setup: a cube in the open level', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: MOVE_ACTOR, location: { x: 0, y: 900, z: 50 } }, expected: 'success' },
  { scenario: 'ACTION: move_actors_to_level puts the cube in the sublevel', toolName: 'manage_level', arguments: { action: 'move_actors_to_level', actorNames: [MOVE_ACTOR], levelPath: SUB_LEVEL }, expected: 'success', assertions: [
    { path: 'structuredContent.result.levelPath', equals: SUB_LEVEL, label: 'the sublevel' },
    { path: 'structuredContent.result.moved', includes: MOVE_ACTOR, label: 'the cube moved, its label kept' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
  ] },
  { scenario: 'INFO: moving it there again moves nothing', toolName: 'manage_level', arguments: { action: 'move_actors_to_level', actorNames: [MOVE_ACTOR], levelPath: SUB_LEVEL }, expected: 'success', assertions: [
    { path: 'structuredContent.result.alreadyThere', includes: MOVE_ACTOR, label: 'already there' },
    { path: 'structuredContent.result.moved', length: 0, label: 'nothing moved' },
  ] },
  // An actor hangs only on one in its own level: across levels each level holds a private reference into the other,
  // and neither saves again. The open level is current, so whatever a call places goes there.
  { scenario: 'Setup: a sign in the open level', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: MOVE_SIGN, location: { x: 0, y: 1100, z: 50 } }, expected: 'success' },
  { scenario: 'ERROR: attach refuses a parent in another level', toolName: 'control_actor', arguments: { action: 'attach', childActor: MOVE_SIGN, parentActor: MOVE_ACTOR }, expected: 'error|DIFFERENT_LEVELS' },
  { scenario: 'ERROR: add_trigger_volume refuses a target outside the current level', toolName: 'manage_level_structure', arguments: { action: 'add_trigger_volume', actorPath: MOVE_ACTOR, volumeName: `LevelHangTrigger_${ts}` }, expected: 'error|DIFFERENT_LEVELS' },
  { scenario: 'Setup: a Niagara system to place', toolName: 'manage_effect', arguments: { action: 'create_niagara_system', name: HANG_SYSTEM_NAME, path: TEST_FOLDER, save: false }, expected: 'success' },
  { scenario: 'ERROR: spawn_niagara refuses a parent outside the current level', toolName: 'manage_effect', arguments: { action: 'spawn_niagara', systemPath: HANG_SYSTEM, actorName: `LevelHangEffect_${ts}`, attachToActor: MOVE_ACTOR, location: { x: 0, y: 900, z: 150 } }, expected: 'error|DIFFERENT_LEVELS' },
  { scenario: 'INFO: the refused effect placed nothing', toolName: 'control_actor', arguments: { action: 'find_by_name', name: `LevelHangEffect_${ts}` }, expected: 'success', assertions: [{ path: 'structuredContent.result.count', equals: 0, label: 'refused before the spawn' }] },
  { scenario: 'ACTION: move_actors_to_level persistent brings it back', toolName: 'manage_level', arguments: { action: 'move_actors_to_level', actorNames: [MOVE_ACTOR], levelPath: 'persistent' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.levelPath', equals: MAIN_LEVEL, label: 'the open level' },
  ] },
  { scenario: 'ACTION: attach in one level hangs the sign on the cube', toolName: 'control_actor', arguments: { action: 'attach', childActor: MOVE_SIGN, parentActor: MOVE_ACTOR }, expected: 'success' },
  { scenario: 'ACTION: spawn_niagara on the cube in the current level', toolName: 'manage_effect', arguments: { action: 'spawn_niagara', systemPath: HANG_SYSTEM, actorName: `LevelHangEffect_${ts}`, attachToActor: MOVE_ACTOR, location: { x: 0, y: 900, z: 150 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.attachedTo', equals: MOVE_ACTOR, label: 'the effect hangs on the cube' }] },
  { scenario: 'ACTION: save holds the sign and the effect on the cube', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'Cleanup: delete the effect', toolName: 'control_actor', arguments: { action: 'delete', actorName: `LevelHangEffect_${ts}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete the sign', toolName: 'control_actor', arguments: { action: 'delete', actorName: MOVE_SIGN }, expected: 'success|not found' },
  { scenario: 'ERROR: move_actors_to_level into a level that is not a sublevel', toolName: 'manage_level', arguments: { action: 'move_actors_to_level', actorNames: [MOVE_ACTOR], levelPath: `${TEST_FOLDER}/NoSuchSub_${ts}` }, expected: 'error|SUBLEVEL_NOT_FOUND' },
  { scenario: 'ERROR: move_actors_to_level names an actor that is not there', toolName: 'manage_level', arguments: { action: 'move_actors_to_level', actorNames: [`NoSuchActor_${ts}`], levelPath: SUB_LEVEL }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: delete the moved cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: MOVE_ACTOR }, expected: 'success|not found' },

  // === CURRENT LEVEL: the level new actors are spawned into ===
  // The sublevel is still hidden by unload above, and the editor draws the level it makes current.
  { scenario: 'ACTION: set_current_level makes the sublevel current and shows it', toolName: 'manage_level', arguments: { action: 'set_current_level', levelPath: SUB_LEVEL }, expected: 'success', assertions: [
    { path: 'structuredContent.result.previousLevel', equals: MAIN_LEVEL, label: 'the open level was current' },
    { path: 'structuredContent.result.currentLevel', equals: SUB_LEVEL, label: 'the sublevel is current now' },
    { path: 'structuredContent.result.shown', equals: true, label: 'it was hidden and is shown' },
  ] },
  { scenario: 'INFO: get_current_level reads the sublevel', toolName: 'manage_level', arguments: { action: 'get_current_level' }, expected: 'success', assertions: [{ path: 'structuredContent.result.levelPath', equals: SUB_LEVEL, label: 'the editor\'s current level' }] },
  { scenario: 'ACTION: set_current_level of the current level changes nothing', toolName: 'manage_level', arguments: { action: 'set_current_level', levelPath: `LevelSub_${ts}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.previousLevel', equals: SUB_LEVEL, label: 'the name after the last slash finds it, current already' },
    { path: 'structuredContent.result.shown', equals: false, label: 'visible already' },
  ] },
  { scenario: 'Setup: a cube spawned now', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: CURRENT_ACTOR, location: { x: 0, y: -900, z: 50 } }, expected: 'success' },
  { scenario: 'INFO: the cube went into the current level', toolName: 'manage_level', arguments: { action: 'move_actors_to_level', actorNames: [CURRENT_ACTOR], levelPath: SUB_LEVEL }, expected: 'success', assertions: [
    { path: 'structuredContent.result.alreadyThere', includes: CURRENT_ACTOR, label: 'spawned into the sublevel' },
    { path: 'structuredContent.result.moved', length: 0, label: 'nothing moved' },
  ] },
  { scenario: 'Cleanup: delete the cube spawned into the sublevel', toolName: 'control_actor', arguments: { action: 'delete', actorName: CURRENT_ACTOR }, expected: 'success|not found' },
  { scenario: 'Setup: add the level that shares the sublevel\'s name', toolName: 'manage_level', arguments: { action: 'add_sublevel', subLevelPath: TWIN_LEVEL }, expected: 'success', assertions: [{ path: 'structuredContent.result.currentLevel', equals: SUB_LEVEL, label: 'adding a sublevel keeps the current level' }] },
  { scenario: 'ERROR: set_current_level by a name two sublevels share', toolName: 'manage_level', arguments: { action: 'set_current_level', levelPath: `LevelSub_${ts}` }, expected: 'error|AMBIGUOUS_LEVEL' },
  { scenario: 'Cleanup: take the second sublevel out', toolName: 'manage_level', arguments: { action: 'remove_sublevel', subLevelPath: TWIN_LEVEL, discardUnsaved: true }, expected: 'success' },
  { scenario: 'Setup: lock the open level', toolName: 'inspect', arguments: { action: 'set_property', objectPath: MAIN_PERSISTENT_LEVEL, propertyName: 'bLocked', value: true }, expected: 'success' },
  { scenario: 'ERROR: set_current_level refuses a locked level', toolName: 'manage_level', arguments: { action: 'set_current_level', levelPath: 'persistent' }, expected: 'error|LEVEL_LOCKED' },
  { scenario: 'Cleanup: unlock the open level', toolName: 'inspect', arguments: { action: 'set_property', objectPath: MAIN_PERSISTENT_LEVEL, propertyName: 'bLocked', value: false }, expected: 'success' },
  { scenario: 'ACTION: set_current_level persistent makes the open level current again', toolName: 'manage_level', arguments: { action: 'set_current_level', levelPath: 'persistent' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.previousLevel', equals: SUB_LEVEL, label: 'the sublevel was current' },
    { path: 'structuredContent.result.currentLevel', equals: MAIN_LEVEL, label: 'the open level is current' },
  ] },
  // A Level Instance's level streams through an entry of its own, which is no sublevel.
  { scenario: 'Setup: a Level Instance in the open level', toolName: 'manage_level_structure', arguments: { action: 'create_level_instance', levelAssetPath: TEMPLATE_MAP, label: LEVEL_INSTANCE, location: { x: 0, y: -5000, z: 0 }, save: false }, expected: 'success' },
  { scenario: 'INFO: the Level Instance\'s level in the streaming list', toolName: 'manage_level', arguments: { action: 'list_levels' }, expected: 'success', captureResult: { key: 'instanceLevel', fromField: 'result.currentWorldLevels', where: { path: 'path', includes: '_LevelInstance_' }, selectField: 'path' } },
  { scenario: 'ERROR: set_current_level refuses a Level Instance\'s level', toolName: 'manage_level', arguments: { action: 'set_current_level', levelPath: '${captured:instanceLevel}' }, expected: 'error|NOT_A_SUBLEVEL' },
  // create_level_instance's fold twin placed a second one under the same label.
  { scenario: 'Cleanup: delete the Level Instance', toolName: 'control_actor', arguments: { action: 'delete', actorName: LEVEL_INSTANCE }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete the twin\'s Level Instance', toolName: 'control_actor', arguments: { action: 'delete', actorName: LEVEL_INSTANCE }, expected: 'success|not found' },
  { scenario: 'ERROR: set_current_level refuses a level that is not a sublevel', toolName: 'manage_level', arguments: { action: 'set_current_level', levelPath: `${TEST_FOLDER}/NoSuchSub_${ts}` }, expected: 'error|SUBLEVEL_NOT_FOUND' },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'ERROR: set_current_level refuses while Play runs', toolName: 'manage_level', arguments: { action: 'set_current_level', levelPath: SUB_LEVEL }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success', timeoutMs: 30000 },

  // === REMOVE ===
  { scenario: 'ERROR: remove_sublevel refuses a level that is not a sublevel of the open one', toolName: 'manage_level', arguments: { action: 'remove_sublevel', subLevelPath: `${TEST_FOLDER}/NoSuchSub_${ts}` }, expected: 'error|SUBLEVEL_NOT_FOUND' },
  { scenario: 'ERROR: remove_sublevel refuses the open level itself', toolName: 'manage_level', arguments: { action: 'remove_sublevel', subLevelPath: MAIN_LEVEL }, expected: 'error|INVALID_ARGUMENT' },
  // The cube spawned into the sublevel is unsaved: the removal would drop it, so it is refused, saying whose change it is.
  { scenario: 'ERROR: remove_sublevel refuses a sublevel with unsaved changes and says whose they are', toolName: 'manage_level', arguments: { action: 'remove_sublevel', subLevelPath: SUB_LEVEL }, expected: 'error|DIRTY_PACKAGES', assertions: [
    { path: 'structuredContent.typedError.unrealDetail.unsavedPackages', includes: SUB_LEVEL, label: 'the sublevel is listed' },
    { path: 'structuredContent.typedError.unrealDetail.unsavedBy.0.package', equals: SUB_LEVEL, label: 'its row names it' },
    { path: 'structuredContent.typedError.unrealDetail.unsavedBy.0.byYou', equals: true, label: 'the change is this client\'s' },
  ] },
  { scenario: 'ACTION: remove_sublevel takes the sublevel out of the open level', toolName: 'manage_level', arguments: { action: 'remove_sublevel', subLevelPath: SUB_LEVEL, discardUnsaved: true }, expected: 'success', assertions: [{ path: 'structuredContent.result.subLevelPath', equals: SUB_LEVEL, label: 'the sublevel removed' }, { path: 'structuredContent.result.wasLoaded', equals: true, label: 'it was loaded in the editor' }] },
  { scenario: 'INFO: the removed sublevel no longer streams', toolName: 'manage_level', arguments: { action: 'stream', levelPath: SUB_LEVEL }, expected: 'error|STREAMING_LEVEL_NOT_FOUND' },
  { scenario: 'Setup: add the sublevel back', toolName: 'manage_level', arguments: { action: 'add_sublevel', subLevelPath: SUB_LEVEL }, expected: 'success' },
  { scenario: 'ACTION: remove_sublevel via levelPath alias', toolName: 'manage_level', arguments: { action: 'remove_sublevel', levelPath: SUB_LEVEL }, expected: 'success' },
  // The removal changes the open level; saved, it lasts through a reload.
  { scenario: 'ACTION: save keeps the removal', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'Setup: open another level', toolName: 'manage_level', arguments: { action: 'load', levelPath: SAVE_AS_LEVEL, streaming: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: open the main level again', toolName: 'manage_level', arguments: { action: 'load', levelPath: MAIN_LEVEL, streaming: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'INFO: the saved removal lasted', toolName: 'manage_level', arguments: { action: 'stream', levelPath: SUB_LEVEL }, expected: 'error|STREAMING_LEVEL_NOT_FOUND' },

  // === LIGHTING ===
  { scenario: 'CREATE: create_light', toolName: 'manage_level', arguments: { action: 'create_light', lightType: 'Point', name: `LevelLight_${ts}`, location: { x: 150, y: 0, z: 250 }, rotation: { pitch: -20, yaw: 0, roll: 0 }, intensity: 1500, color: [1, 0.85, 0.6, 1] }, expected: 'success|already exists' },
  { scenario: 'CREATE: create_light by class with properties', toolName: 'manage_level', arguments: { action: 'create_light', lightClass: 'SpotLight', name: `LevelSpot_${ts}`, location: { x: -150, y: 0, z: 250 }, properties: { castShadows: false, attenuationRadius: 800, outerConeAngle: 30 } }, expected: 'success|already exists' },
  { scenario: 'CREATE: build_lighting through the manage_level alias of build_environment build_lighting', toolName: 'manage_level', arguments: { action: 'build_lighting', quality: 'Preview' }, expected: 'success|already exists|NO_RENDERER' },

  // === METADATA ===
  { scenario: 'CONFIG: set_metadata', toolName: 'manage_level', arguments: { action: 'set_metadata', levelPath: MAIN_LEVEL, metadata: { suite: 'manage_level', timestamp: ts } }, expected: 'success' },
  { scenario: 'Setup: a game mode for the world settings', toolName: 'manage_networking', arguments: { action: 'create_game_mode', name: `GM_World_${ts}`, path: TEST_FOLDER, parentClass: '/Script/Engine.GameModeBase', save: true }, expected: 'success' },
  { scenario: 'CONFIG: set_world_settings', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: `${TEST_FOLDER}/GM_World_${ts}`, killZ: -100000, gravityZ: -980, timeDilation: 1, enableWorldBoundsChecks: true }, expected: 'success' },

  // === IMPORT / EXPORT / INFO ===
  { scenario: 'ACTION: export_level', toolName: 'manage_level', arguments: { action: 'export_level', levelPath: MAIN_LEVEL, exportPath: EXPORTED_LEVEL }, expected: 'success', timeoutMs: 45000 },
  { scenario: 'ACTION: import_level', toolName: 'manage_level', arguments: { action: 'import_level', packagePath: MAIN_LEVEL, destinationPath: IMPORTED_LEVEL }, expected: 'success|already exists', timeoutMs: 45000 },
  { scenario: 'ACTION: import_level targetPath alias', toolName: 'manage_level', arguments: { action: 'import_level', packagePath: MAIN_LEVEL, targetPath: `${TEST_FOLDER}/LevelImportedAlias_${ts}` }, expected: 'success|already exists', timeoutMs: 45000 },
  { scenario: 'INFO: list_levels', toolName: 'manage_level', arguments: { action: 'list_levels' }, expected: 'success' },
  { scenario: 'INFO: get_summary', toolName: 'manage_level', arguments: { action: 'get_summary', levelPath: MAIN_LEVEL }, expected: 'success' },
  { scenario: 'ACTION: validate_level', toolName: 'manage_level', arguments: { action: 'validate_level', levelPath: MAIN_LEVEL }, expected: 'success' },
  { scenario: 'INFO: run_map_check answers the engine\'s Map Check as rows', toolName: 'manage_level', arguments: { action: 'run_map_check' }, expected: 'success', assertions: [{ path: 'structuredContent.result.messages', exists: true, label: 'one row per Map Check message' }, { path: 'structuredContent.result.total', gte: 0, label: 'every message counted' }] },
  { scenario: 'INFO: get_current_level', toolName: 'manage_level', arguments: { action: 'get_current_level' }, expected: 'success' },

  // === ASSET OPERATIONS ===
  { scenario: 'ACTION: duplicate_level', toolName: 'manage_level', arguments: { action: 'duplicate_level', sourcePath: MAIN_LEVEL, destinationPath: DUPLICATED_LEVEL, overwrite: false }, expected: 'success|already exists' },
  { scenario: 'ACTION: rename_level', toolName: 'manage_level', arguments: { action: 'rename_level', levelPath: DUPLICATED_LEVEL, newName: RENAMED_LEVEL_NAME, overwrite: false }, expected: 'success|already exists' },
  { scenario: 'ACTION: rename_level to a destinationPath', toolName: 'manage_level', arguments: { action: 'rename_level', levelPath: RENAMED_LEVEL, destinationPath: MOVED_LEVEL }, expected: 'success|already exists' },
  { scenario: 'DELETE: delete SAVE_AS_LEVEL', toolName: 'manage_level', arguments: { action: 'delete', levelPath: SAVE_AS_LEVEL }, expected: 'success|not found' },
  { scenario: 'DELETE: delete SAVE_LEVEL_AS', toolName: 'manage_level', arguments: { action: 'delete', levelPath: SAVE_LEVEL_AS }, expected: 'success|not found' },
  { scenario: 'DELETE: delete EXPORTED_LEVEL', toolName: 'manage_level', arguments: { action: 'delete', levelPath: EXPORTED_LEVEL }, expected: 'success|not found' },
  { scenario: 'DELETE: delete SAVE_VIA_SAVE_LEVEL', toolName: 'manage_level', arguments: { action: 'delete', levelPath: SAVE_VIA_SAVE_LEVEL }, expected: 'success|not found' },
  { scenario: 'DELETE: delete', toolName: 'manage_level', arguments: { action: 'delete', levelPath: MOVED_LEVEL }, expected: 'success|not found' },
  { scenario: 'DELETE: delete_level', toolName: 'manage_level', arguments: { action: 'delete_level', levelPath: IMPORTED_LEVEL }, expected: 'success|not found' },

  // === CLEANUP ===
  { scenario: 'Cleanup: delete test actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: TEST_ACTOR }, expected: 'success|not found' },
];

// A lighting build needs the renderer: an editor started with -nullrhi refuses it NO_RENDERER, counted skipped.
runToolTests('manage-level', testCases, { folder: TEST_FOLDER, absentOn: ['NO_RENDERER'] });
