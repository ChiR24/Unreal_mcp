/**
 * Inputs and outputs a compiler takes to keep its own Play test (McpPlayTests::KeepCompiled): what its model says
 * must hold in the running game, judged by control_editor run_play_tests and as Automation test EngineWire.Generated.<id>.
 */
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;

export const PLAY_TEST_IN = {
  keepPlayTest: { type: 'boolean', description: 'Also keep what the compiled output must show in the running game as a Play test of the open level: control_editor run_play_tests runs it, and it is Automation test EngineWire.Generated.<id> (default false).' },
  playTestHoldSeconds: { type: 'number', minimum: 0.5, maximum: 60, description: 'Game seconds the kept test\'s assertions must keep holding in Play (default the compiler\'s).' },
} as const;

export const PLAY_TEST_OUT = {
  playTest: { ...BOUNDARY, description: 'With keepPlayTest: {kept, id, path, automationTest, holdSeconds, expect (the assertions, inPlay for what only the running game shows; at, during and eventually for what the model says at a time), spawn, input (what the test presses as the player)}, or {kept false, why}.' },
  playTestError: { type: 'string', description: 'Why the Play test could not be kept.' },
} as const;
