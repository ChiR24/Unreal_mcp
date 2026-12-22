#!/usr/bin/env node
// manage_combat compile_combat_feel and audit_combat_feel: a Character with a camera gets the default four-move string
// (Jab, Cross, Hook on light, Heavy on heavy) and the proof holds the compiled CombatStep to its model frame by frame,
// with every move landing and the camera found for the shake. A custom two-move set (a slash that chains into a spin)
// on one key passes too; a buffer past twelve frames fails the buffer rule while the Blueprint still matches its model.
// Sides: a brawler with a Team variable compiled with teamVariable Team strikes rivals only; the audit's team rule puts an
// ally on the rival's spot and the swing passes it by; aimed at every Pawn, team-less targets are rivals too, and aimed
// at a child class of the brawler, the ally is one of that class; aimed at a class of no side of its own, the team rule
// is not checked and says why; compiled to strike everyone and then given Team as its team in its defaults, its swing
// strikes the ally and the team rule fails. With the team variable on an abstract base, a fighter of it gets its allies (and, aimed at
// the base, its targets) from its own class; aimed at an abstract line with nothing under it, reach and team are not
// checked, the verdict is inconclusive and the proof says why. A team variable the Blueprint lacks, or of a type no team
// can be, is refused. Bad requests are refused.
// (tests/mcp-tools/gameplay/compile-combat-feel.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Feel_${ts}`;
const HERO = `${DIR}/BP_Hero`;
const CUSTOM = `${DIR}/BP_Blade`;
const PLAIN = `${DIR}/BP_Plain`;
const BARE = `${DIR}/BP_Bare`;
const BRAWLER = `${DIR}/BP_Brawler`;
const KID = `${DIR}/BP_BrawlerKid`;
const BASE = `${DIR}/BP_FighterBase`;
const FIGHTER = `${DIR}/BP_Fighter`;
const FOE = `${DIR}/BP_FoeLine`;
const MOVES = [
  { name: 'Slash', startup: 6, active: 4, recovery: 14, damage: 20, range: 200, arc: 120, height: 150, knockback: 400, lift: 100, shake: 0.3, chain: [{ input: 0, to: 'Spin' }] },
  { name: 'Spin', startup: 10, active: 6, recovery: 20, cancelFrom: 18, cancelTo: 30, damage: 35, range: 220, arc: 360, height: 150, knockback: 900, lift: 300, hitstop: 12, shake: 0.5 },
];
const PROVED = (moves) => [
  { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  { path: 'structuredContent.result.compiled', equals: true, label: 'compiled' },
  { path: 'structuredContent.result.proof.moves', equals: moves, label: 'every move' },
  { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'every move lands' },
  { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint agrees with its model' },
  { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'the level put back' },
  { path: 'structuredContent.result.proof.runs', gte: 40, label: 'combos, every press timing, mashing and random play' },
];

const testCases = [
  // A level of its own, saved and without World Partition: a kept Play test opens it again, and all of it is in play.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Feel_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: the hero', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: HERO, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: its camera boom', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: HERO, componentClass: 'SpringArmComponent', componentName: 'CameraBoom' }, expected: 'success' },
  { scenario: 'Setup: its camera', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: HERO, componentClass: 'CameraComponent', componentName: 'FollowCamera', attachTo: 'CameraBoom' }, expected: 'success' },
  { scenario: 'Setup: a blade fighter', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: CUSTOM, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: an actor that is no character', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a character with no combat feel', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BARE, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'COMPILE: the default string on the hero, proved', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: HERO }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(4),
    { path: 'structuredContent.result.camera', equals: 'FollowCamera', label: 'the camera found for the shake' },
    { path: 'structuredContent.result.proof.inputs', equals: 2, label: 'light and heavy' },
  ] },
  { scenario: 'COMPILE: a slash that chains into a spin, on one key', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: CUSTOM, moves: MOVES, inputs: [{ key: 'F', starts: 'Slash' }], buffer: 6, shakeAngle: 3, shakeDecay: 2, freezeDilation: 0.1, targetClass: '/Script/Engine.Character' }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(2),
    { path: 'structuredContent.result.camera', equals: '', label: 'no camera, no shake' },
  ] },
  { scenario: 'INFO: the strike launches a heavier target less, by its mass over the pawn\'s', toolName: 'manage_blueprint', arguments: { action: 'read_graph_as_code', blueprintPath: CUSTOM, graphName: 'FeelStrike' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.code', includes: '(Math|Float|Min(Float) (/ (Class|CharacterMovementComponent|GetMass (Variables|Character|GetCharacterMovement))', label: 'the launch is scaled by the pawn\'s mass over the target\'s, at most 1' },
    { path: 'structuredContent.result.code', includes: '1e-8', label: 'the target\'s mass is only kept off zero, not floored at 1: two Characters lighter than 1 launch in full' },
  ] },
  { scenario: 'COMPILE: a buffer past twelve frames fails the buffer rule', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: CUSTOM, moves: MOVES, inputs: [{ key: 'F', starts: 'Slash' }], buffer: 20 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.proof.rules.buffer.failed', equals: 1, label: 'the buffer rule' },
    { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint still agrees with its model' },
  ] },
  { scenario: 'Setup: a brawler', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BRAWLER, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: its team', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: BRAWLER, variableName: 'Team', variableType: 'Integer', isPublic: true }, expected: 'success' },
  { scenario: 'Setup: a variable no team can be', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: BRAWLER, variableName: 'Aim', variableType: 'Vector' }, expected: 'success' },
  { scenario: 'COMPILE: the brawler strikes rivals only, by its Team', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BRAWLER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], targetClass: `${BRAWLER}.BP_Brawler_C`, teamVariable: 'Team' }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(2),
    { path: 'structuredContent.result.proof.teamVariable', equals: 'Team', label: 'by Team' },
    { path: 'structuredContent.result.proof.rules.team.checked', equals: 2, label: 'an ally on each move\'s rival spot' },
    { path: 'structuredContent.result.proof.rules.team.failed', equals: 0, label: 'every swing passes the ally by' },
  ] },
  { scenario: 'COMPILE: the brawler at every Pawn by its Team: team-less targets are rivals, its side is spared', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BRAWLER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], teamVariable: 'Team' }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(2),
    { path: 'structuredContent.result.proof.rules.team.checked', equals: 2, label: 'an ally of its side on each move\'s rival spot' },
    { path: 'structuredContent.result.proof.rules.team.failed', equals: 0, label: 'every swing passes the ally by' },
  ] },
  { scenario: 'Setup: a brawler of a younger line, of the same side', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: KID, parentClass: `${BRAWLER}.BP_Brawler_C` }, expected: 'success' },
  { scenario: 'COMPILE: the brawler at the younger line only: its ally is one of them, and spared', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BRAWLER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], targetClass: `${KID}.BP_BrawlerKid_C`, teamVariable: 'Team' }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(2),
    { path: 'structuredContent.result.proof.rules.team.checked', equals: 2, label: 'an ally of the target class on each move\'s rival spot' },
    { path: 'structuredContent.result.proof.rules.team.failed', equals: 0, label: 'every swing passes the ally by' },
  ] },
  { scenario: 'COMPILE: the brawler at a class of no side of its own: no target can be an ally, and the proof says so', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BRAWLER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], targetClass: `${BARE}.BP_Bare_C`, teamVariable: 'Team' }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(2),
    { path: 'structuredContent.result.proof.rules.team.checked', equals: 0, label: 'no ally stood' },
    { path: 'structuredContent.result.proof.rules.team.why', includes: 'not checked', label: 'and the proof says why' },
  ] },
  // Compiled again with no team, the brawler drops the Team its earlier compile recorded. Then its defaults name Team
  // again: the audit judges the class as it stands, so its swing strikes the ally on the rival's spot and the team rule
  // (not only conformance) fails.
  { scenario: 'COMPILE: the brawler at its own class with no team: it strikes every brawler', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BRAWLER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], targetClass: `${BRAWLER}.BP_Brawler_C` }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(2),
    { path: 'structuredContent.result.proof.teamVariable', exists: false, label: 'no team recorded: the earlier compile\'s Team is dropped' },
  ] },
  { scenario: 'Setup: its defaults now name Team as its team variable', toolName: 'manage_blueprint', arguments: { action: 'set_default', blueprintPath: BRAWLER, propertyName: 'FeelTeamVariable', propertyValue: 'Team' }, expected: 'success' },
  { scenario: 'AUDIT: its swing strikes the ally on the rival\'s spot, and the team rule says so', toolName: 'manage_combat', arguments: { action: 'audit_combat_feel', blueprintPath: BRAWLER }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.teamVariable', equals: 'Team', label: 'judged by Team' },
    { path: 'structuredContent.result.rules.team.failed', gte: 1, label: 'the team rule fails on the ally struck' },
  ] },
  // The team variable on an abstract base (Class Settings' Generate Abstract Class), as a game's fighter base often is.
  { scenario: 'Setup: an abstract fighter base', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BASE, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: the base\'s team', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: BASE, variableName: 'Team', variableType: 'Integer', isPublic: true }, expected: 'success' },
  { scenario: 'Setup: the base is abstract', toolName: 'inspect', arguments: { action: 'set_property', objectPath: `${BASE}.BP_FighterBase`, propertyName: 'bGenerateAbstractClass', value: true }, expected: 'success' },
  { scenario: 'Setup: the base compiled abstract', toolName: 'manage_blueprint', arguments: { action: 'compile', blueprintPath: BASE, saveAfterCompile: true }, expected: 'success' },
  { scenario: 'Setup: the base class reads abstract', toolName: 'inspect', arguments: { action: 'inspect_class', classPath: `${BASE}.BP_FighterBase_C` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.flags.abstract', equals: true, label: 'abstract' },
  ] },
  { scenario: 'Setup: a fighter of the base', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: FIGHTER, parentClass: `${BASE}.BP_FighterBase_C` }, expected: 'success' },
  { scenario: 'COMPILE: the fighter at every Pawn by the base\'s Team: an ally of its own class stands, and is spared', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: FIGHTER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], teamVariable: 'Team' }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(2),
    { path: 'structuredContent.result.proof.rules.team.checked', equals: 2, label: 'an ally on each move\'s rival spot, though the team class is abstract' },
    { path: 'structuredContent.result.proof.rules.team.failed', equals: 0, label: 'every swing passes the ally by' },
  ] },
  { scenario: 'COMPILE: the fighter at the abstract base: its targets and allies are fighters', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: FIGHTER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], targetClass: `${BASE}.BP_FighterBase_C`, teamVariable: 'Team' }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED(2),
    { path: 'structuredContent.result.proof.rules.reach.checked', equals: 2, label: 'a target in front of each move' },
    { path: 'structuredContent.result.proof.rules.team.checked', equals: 2, label: 'an ally on each move\'s rival spot' },
    { path: 'structuredContent.result.proof.rules.team.failed', equals: 0, label: 'every swing passes the ally by' },
  ] },
  { scenario: 'Setup: an abstract line of foes under the base, with no class under it', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: FOE, parentClass: `${BASE}.BP_FighterBase_C` }, expected: 'success' },
  { scenario: 'Setup: the foe line is abstract', toolName: 'inspect', arguments: { action: 'set_property', objectPath: `${FOE}.BP_FoeLine`, propertyName: 'bGenerateAbstractClass', value: true }, expected: 'success' },
  { scenario: 'Setup: the foe line compiled abstract', toolName: 'manage_blueprint', arguments: { action: 'compile', blueprintPath: FOE, saveAfterCompile: true }, expected: 'success' },
  { scenario: 'COMPILE: the fighter at the foe line: nothing can stand, so the proof is inconclusive and says why', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: FIGHTER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], targetClass: `${FOE}.BP_FoeLine_C`, teamVariable: 'Team' }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'inconclusive', label: 'not a pass' },
    { path: 'structuredContent.result.proof.rules.reach.checked', equals: 0, label: 'no target stood' },
    { path: 'structuredContent.result.proof.rules.reach.why', includes: 'BP_FoeLine_C is abstract', label: 'the proof says why reach was not checked' },
    { path: 'structuredContent.result.proof.rules.team.checked', equals: 0, label: 'no ally stood' },
    { path: 'structuredContent.result.proof.rules.team.why', includes: 'BP_FoeLine_C is abstract', label: 'the proof says why team was not checked' },
    { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint still agrees with its model' },
  ] },
  { scenario: 'ERROR: a team variable the Blueprint lacks', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BRAWLER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], teamVariable: 'Side' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a team variable no team can be', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BRAWLER, moves: MOVES, inputs: [{ key: 'G', starts: 'Slash' }], targetClass: `${BRAWLER}.BP_Brawler_C`, teamVariable: 'Aim' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'AUDIT: the hero as it stands passes', toolName: 'manage_combat', arguments: { action: 'audit_combat_feel', blueprintPath: HERO }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.rules.wiring.failed', equals: 0, label: 'wired' },
  ] },
  // Kept as a Play test: the placed hero in the running game, whatever is pressed, as its model allows.
  { scenario: 'Setup: place the hero', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: HERO }, actors: [{ actorName: `MCP_Hero_${ts}`, location: { x: 0, y: 0, z: 200 } }] }, expected: 'success' },
  // The player plays the placed hero, and any default pawn begins far out of its reach.
  { scenario: 'Setup: player 0 possesses the hero', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_Hero_${ts}`, propertyName: 'AutoPossessPlayer', value: 'Player0' }, expected: 'success' },
  { scenario: 'Setup: the Player Start far away', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: `MCP_FeelStart_${ts}`, location: { x: 6000, y: 0, z: 200 } }, expected: 'success' },
  { scenario: 'COMPILE: again, the placed hero kept as a Play test', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: HERO, keepPlayTest: true, playTestHoldSeconds: 4 }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'heroTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'kept' },
    { path: 'structuredContent.result.playTest.holdSeconds', equals: 4, label: 'held 4 s, as playTestHoldSeconds asks' },
    { path: 'structuredContent.result.playTest.expect.4', includes: 'FeelTrauma in 0..1', label: 'trauma within 0..1' },
    { path: 'structuredContent.result.playTest.input.0.at', equals: 1, label: 'the test presses the first input at 1 s' },
    { path: 'structuredContent.result.playTest.expect.5', includes: 'FeelMove == -1', label: 'idle before the press' },
    { path: 'structuredContent.result.playTest.expect.6', includes: 'FeelMove == 0', label: 'then the jab' },
    { path: 'structuredContent.result.playTest.expect.7', includes: 'FeelFrame in floor((t - 1) * 60)', label: 'its frame against the clock' },
    { path: 'structuredContent.result.playTest.expect.8', includes: 'FeelMove == -1', label: 'idle once it ends' },
  ] },
  { scenario: 'RUN: the hero plays its model frame by frame in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:heroTest}'] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.results.0.assertions.6.samples', gte: 3, label: 'the jab judged at several frames' },
  ] },
  // The jab made four times as long: the press still starts it, but it is still swinging when the kept model says idle.
  // Without the press (the test idle) nothing could tell the two movesets apart.
  { scenario: 'BREAK: the jab retimed', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: HERO, moves: [{ name: 'Jab', startup: 16, active: 12, recovery: 48 }], inputs: [{ key: 'LeftMouseButton', starts: 'Jab' }] }, expected: 'success', timeoutMs: 240000 },
  { scenario: 'RUN: the retimed jab fails its kept trajectory', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:heroTest}'] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.results.0.message', includes: 'FeelMove', label: 'on the move it is in' },
    { path: 'structuredContent.result.results.0.assertions.8.verdict', equals: 'failed', label: 'the jab outlasts the trajectory the model stated' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:heroTest}' }, expected: 'success' },
  // A target in reach: the swing may land, and what follows a hit (the pause, the knockback) turns on where the target is
  // then, so the kept trajectory stops at the move's first striking frame, which no target changes.
  { scenario: 'Setup: a target in the hero\'s reach', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.DefaultPawn', actorName: `MCP_FeelTarget_${ts}`, location: { x: 100, y: 0, z: 200 } }, expected: 'success' },
  { scenario: 'COMPILE: kept with a target near, the trajectory up to the first strike', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: HERO, moves: [{ name: 'Jab', startup: 16, active: 12, recovery: 48 }], inputs: [{ key: 'LeftMouseButton', starts: 'Jab' }], keepPlayTest: true }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'nearTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.playTest.expect.5', includes: 'FeelMove == -1', label: 'idle before the press' },
    { path: 'structuredContent.result.playTest.expect.6', includes: 'FeelMove == 0', label: 'then the jab, up to its first striking frame' },
    { path: 'structuredContent.result.playTest.expect', length: 8, label: 'nothing stated past the strike' },
  ] },
  { scenario: 'RUN: the hero holds its model up to the strike', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:nearTest}'] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Cleanup: the target-near test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:nearTest}' }, expected: 'success' },
  { scenario: 'ERROR: an actor that is no character', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: PLAIN }, expected: 'error|NOT_A_CHARACTER_BLUEPRINT' },
  { scenario: 'ERROR: a chain to a move that does not exist', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BARE, moves: [{ name: 'Poke', chain: [{ input: 0, to: 'Nothing' }] }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: targets that are no pawns', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BARE, targetClass: '/Script/Engine.StaticMeshActor' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a camera that is not there', toolName: 'manage_combat', arguments: { action: 'compile_combat_feel', blueprintPath: BARE, camera: 'NoSuchCamera' }, expected: 'error|COMPONENT_NOT_FOUND' },
  { scenario: 'ERROR: a character with no combat feel', toolName: 'manage_combat', arguments: { action: 'audit_combat_feel', blueprintPath: BARE }, expected: 'error|NOT_A_COMBAT_FEEL' },
  { scenario: 'Cleanup: the Blueprints and their inputs', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-combat-feel', testCases);
