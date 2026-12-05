#!/usr/bin/env node
// inspect logpoints: a Blueprint node marked to record its pin values each time it runs in Play, without pausing it. A
// custom event leading to one Print String, placed once, called during Play so the mark fires a known number of times.
// (tests/mcp-tools/core/logpoints.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TEST_FOLDER = '/Game/_McpScratch/Logpoints';
const BP_NAME = `BP_McpLogpoint_${ts}`;
const BP_PATH = `${TEST_FOLDER}/${BP_NAME}`;
const ACTOR = `MCP_LogpointActor_${ts}`;

const testCases = [
  // A blank level of the suite's own, so nothing the editor had open (the Open World template's streamed landscape, World
  // Partition cells, or a level an earlier suite left open) stands in the scene or steers the game.
  { scenario: 'Setup: a blank level of its own', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `Logpoints_${ts}`, levelPath: '/Game/MCPTest/Levels', useWorldPartition: false, discardUnsaved: true }, expected: 'success' },
  { scenario: 'Setup: a Blueprint of its own', toolName: 'manage_blueprint', arguments: { action: 'create_blueprint', name: BP_NAME, savePath: TEST_FOLDER, parentClass: 'Actor' }, expected: 'success' },
  // A move with an output (ReturnValue) that runs on to the print: its outputs come from the wire trace after it. Between
  // them a Set writes false to a variable whose default is true: its value pin is mapped to the variable in the debug
  // data, so it must read as the literal written, not the variable's value before the set.
  // No fold twin: a second run of these operations adds a second move, Set and print and wires the event to them, so the
  // marks set below (on the first chain, by the ids captured here) would sit on nodes the event no longer reaches.
  { scenario: 'Setup: a custom event that moves the actor, sets a flag, then prints once', toolName: 'manage_blueprint', arguments: { action: 'build_graph', blueprintPath: BP_PATH, graphName: 'EventGraph', operations: [
    { edit: 'add_variable', variableName: 'bProbed', variableType: 'bool', defaultValue: 'true' },
    { edit: 'add_event', id: 'ev', customEventName: 'OnLogProbe' },
    { edit: 'create_node', id: 'move', nodeType: 'CallFunction', memberName: 'K2_SetActorLocation', pinDefaults: { NewLocation: '34000,34000,150' } },
    { edit: 'create_node', id: 'flag', nodeType: 'VariableSet', memberName: 'bProbed', pinDefaults: { bProbed: false } },
    { edit: 'create_node', id: 'print', nodeType: 'CallFunction', memberName: 'PrintString', pinDefaults: { InString: 'logpoint probe' } },
    { edit: 'connect_pins', from: '$ev.then', to: '$move.execute' },
    { edit: 'connect_pins', from: '$move.then', to: '$flag.execute' },
    { edit: 'connect_pins', from: '$flag.then', to: '$print.execute' },
  ] }, expected: 'success', foldTwin: false, captureResult: [
    { key: 'logMoveId', fromField: 'result.nodeIds.move' },
    { key: 'logFlagId', fromField: 'result.nodeIds.flag' },
  ] },
  { scenario: 'INFO: the print node id from the graph code', toolName: 'manage_blueprint', arguments: { action: 'read_graph_as_code', blueprintPath: BP_PATH, graphName: 'EventGraph' }, expected: 'success', captureResult: { key: 'logPrintId', fromField: 'result.nodes', where: { path: 'type', equals: 'Development|PrintString' }, selectField: 'id' } },
  { scenario: 'Setup: one placed copy', toolName: 'control_actor', arguments: { action: 'spawn_blueprint', blueprintPath: BP_PATH, actorName: ACTOR, location: { x: 34000, y: 34000, z: 100 } }, expected: 'success' },
  { scenario: 'ACTION: mark the print by its graph-code tag', toolName: 'inspect', arguments: { action: 'set_logpoints', blueprintPath: BP_PATH, nodeIds: ['${captured:logPrintId}'], maxHits: 50 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.logpoints.0.node', includes: 'Print', label: 'the print is marked (its list-view title: PrintString on 5.8, Print String on 5.4)' },
    { path: 'structuredContent.result.logpoints.0.runs', equals: 0, label: 'it has not run yet' },
  ] },
  { scenario: 'ACTION: mark the move and the Set by their GUIDs', toolName: 'inspect', arguments: { action: 'set_logpoints', blueprintPath: BP_PATH, nodeIds: ['${captured:logMoveId}', '${captured:logFlagId}'] }, expected: 'success' },
  { scenario: 'ERROR: an id no node has', toolName: 'inspect', arguments: { action: 'set_logpoints', blueprintPath: BP_PATH, nodeIds: ['nzzzzzz'] }, expected: 'error|NODE_NOT_FOUND' },
  // A plain game mode: a project's own (a title screen that pauses the game or reloads the level) never steers the run.
  { scenario: 'Setup: a plain game mode for the level', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: '/Script/Engine.GameModeBase' }, expected: 'success' },
  { scenario: 'PLAYBACK: play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'ACTION: the event runs once in the game', toolName: 'control_actor', arguments: { action: 'call_actor_function', actorName: ACTOR, functionName: 'OnLogProbe' }, expected: 'success' },
  { scenario: 'READ: the print mark recorded the run and its input', toolName: 'inspect', arguments: { action: 'read_logpoints', nodeIds: ['${captured:logPrintId}'], last: 5 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.logpoints.0.runs', equals: 1, label: 'one run' },
    { path: 'structuredContent.result.logpoints.0.timeline.0.in.InString', equals: 'logpoint probe', label: 'the text it was given' },
    { path: 'structuredContent.result.logpoints.0.timeline.0.object', includes: ACTOR, label: 'on the placed copy' },
  ] },
  { scenario: 'READ: the move mark recorded what it returned', toolName: 'inspect', arguments: { action: 'read_logpoints', nodeIds: ['${captured:logMoveId}'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.logpoints.0.timeline.0.out.ReturnValue', exists: true, label: 'its output, read after it ran' },
    { path: 'structuredContent.result.logpoints.0.timeline.0.in.NewLocation', includes: '34000', label: 'and the location it was given' },
  ] },
  { scenario: 'READ: the Set mark recorded the literal it wrote, not the variable before it', toolName: 'inspect', arguments: { action: 'read_logpoints', nodeIds: ['${captured:logFlagId}'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.logpoints.0.runs', equals: 1, label: 'one run' },
    { path: 'structuredContent.result.logpoints.0.timeline.0.in.bProbed', equals: 'false', label: 'false, as written (the variable held true before)' },
  ] },
  { scenario: 'PLAYBACK: stop', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'READ: the timeline stays readable after Play', toolName: 'inspect', arguments: { action: 'read_logpoints', nodeIds: ['${captured:logPrintId}'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.logpoints.0.runs', equals: 1, label: 'still one run' },
  ] },
  { scenario: 'ACTION: clear the Blueprint\'s marks', toolName: 'inspect', arguments: { action: 'clear_logpoints', blueprintPath: BP_PATH }, expected: 'success', assertions: [
    { path: 'structuredContent.result.cleared', equals: 3, label: 'all three marks removed' },
  ] },
  { scenario: 'READ: nothing is marked any more', toolName: 'inspect', arguments: { action: 'read_logpoints', blueprintPath: BP_PATH }, expected: 'success', assertions: [
    { path: 'structuredContent.result.logpoints', length: 0, label: 'no marks' },
  ] },
  { scenario: 'Cleanup: the placed copy', toolName: 'control_actor', arguments: { action: 'delete', actorName: ACTOR }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprint', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found', timeoutMs: 30000 },
];

runToolTests('logpoints', testCases, {});
