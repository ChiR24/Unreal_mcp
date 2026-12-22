<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/testing-dark.avif">
    <img src="../Public/docs/testing.webp" alt="Thousands of people seen from above. Their black umbrellas spell ALL BUT ONE. Far to the side, alone in the crowd, one person holds a red one." width="100%">
  </picture>
</p>

# Testing Guide

Which suite finds what, how to run it, and how to read the one that turns red.

## Overview

| Suite | What it covers | Needs Unreal? |
|-------|----------------|---------------|
| [**Unit**](#unit-tests) (Vitest) | `src/**/*.test.ts` and `tests/unit/**/*.test.ts`: the capability records, and source contracts that read the plugin's C++ without compiling it. No mocks or fakes | No |
| **Parameter audit** | Every action and parameter in the generated schemas against the integration cases | No |
| **Search eval** | The search-ranking corpus and probes, over TypeScript copies of the native ranker (`tests/eval/`). Its floors: [Performance and evidence](performance-and-evidence.md#search-ranking-gated-in-ci) | No |
| [**Integration**](#integration-tests) | `tests/integration.mjs` (cross-tool workflows) and `tests/mcp-tools/**/*.test.mjs` (one suite per area), against a live editor | Yes |
| **Native automation** | The plugin's own C++ tests (`EngineWire.*` in the Session Frontend), and the play tests a call kept with `options.expect` (`EngineWire.Generated.<id>`) | Yes |

The public surface is the single `unreal` gateway tool. Integration cases still name the 23 internal parent tools and their actions; the runner sends each case through `unreal` as an `execute` call.

## Commands

**Tests:**

| Command | Runs | Needs Unreal? |
|---------|------|---------------|
| `npm run test:unit` | Vitest unit tests | No |
| `npm run test:params` | Static, strict parameter audit | No |
| `npm run eval:check` | Search-ranking corpus | No |
| `npm test` or `npm run test:all` | `tests/integration.mjs` | Yes |
| `node tests/mcp-tools/<category>/<suite>.test.mjs` | One integration suite | Yes |
| `npm run native:check -- -EngineRoots <root>[,<root>]` | Builds the plugin against each engine root and runs its own tests headless, on Windows | Yes |

**Checks**, none of which needs Unreal:

| Command | Fails when |
|---------|------------|
| `npx eslint . --max-warnings=0` | the linter has so much as a warning |
| `npm run type-check` | the sources or the tests do not type-check |
| `npm run registry:check` | a generated contract file differs from what the records make |
| `npm run manifest:check` | the gateway manifest cannot be built |
| `npm run headers:check` | the generated C++ headers (console policy, telemetry) differ from their source |
| `npm run tiers:check` | a module of the plugin depends on one it may not |
| `npm run caps:check` | a reply that caps a list does not say how many entries it left out |
| `npm run names:check` | a value has two names in two replies |
| `npm run version:check` | the version files disagree |

## Integration tests

### Prerequisites

1. **An Unreal Editor** (5.0 to 5.9) running with the EngineWire plugin loaded and **Enable Native MCP Server** on (the default). The runner waits for `/mcp` at `UNREAL_MCP_URL` (default `http://127.0.0.1:3000/mcp`).
2. **`UE_PROJECT_PATH`** set to that project's folder or `.uproject`. The runner launches the stdio proxy with its own environment, and the proxy needs the path to read the capability token (on by default). Alternatively, set `MCP_AUTOMATION_CAPABILITY_TOKEN`.
3. **A built server.** The runner runs `npm run build` itself when `dist/cli.js` is missing, and when it is older than the source; `UNREAL_MCP_NO_AUTO_BUILD=1` turns off only the rebuild of an older `dist/`.

A plugin used from a clone needs the OR-Tools CP-SAT libraries fetched once (`npm run ortools:fetch`), or calls that use the layout engine's solver answer that OR-Tools is not installed.

### Running

```bash
export UE_PROJECT_PATH="/path/to/MyGame"
npm test
node tests/mcp-tools/core/manage-asset.test.mjs
for f in tests/mcp-tools/{core,gameplay,utility,world}/*.test.mjs; do node "$f"; done
```

> [!IMPORTANT]
> **Slow down for a whole suite.** The editor allows a client 120 tool calls a minute (**Max Client Tool Calls Per Minute**), and a whole suite at the default pause runs past it. Run suites with `UNREAL_MCP_TEST_THROTTLE_MS=2500` and about a minute between files that share an editor, rather than raising the limit (`tests/AGENTS.md`).

### Suites

`tests/integration.mjs` is a compact cross-tool workflow suite: assets and content packs (Fab, Megascans), actors, Blueprints and structs, editor toolsets and plugins, volumes, splines and navigation, AI, PCG and networking. It calls 17 of the 23 parent tools; the suites under `tests/mcp-tools/` cover the rest:

| Folder | Its suites cover |
| --- | --- |
| `core/` | actors, editor, assets, Blueprints, levels, `inspect`, `manage_tools`, `system_control`, DataTables, enums and structs |
| `gameplay/` | animation and physics, AI, characters, combat, effects, GAS, interaction, inventory |
| `utility/` | audio, Behavior Trees, networking, sequences, media, Movie Render Queue |
| `world/` | environment, geometry, level structure, PCG, rendering |

Cases name the pre-fold actions. For each folded family, the runner re-runs the first case that names a member as the family's advertised primary plus its selector value (`tests/fold-twins.mjs`), so every primary and selector is covered without duplicate cases. The parameter audit captures the same twins.

### Writing a case

Add an object to the suite's case array:

```javascript
{
  scenario: 'Blueprint: create Actor blueprint',
  toolName: 'manage_blueprint',
  arguments: { action: 'create', name: 'BP_IntegrationTest', savePath: TEST_FOLDER, parentClass: 'Actor' },
  expected: 'success|already exists'
}
```

These may stand beside them:

| Optional field | What it does |
| --- | --- |
| `assertions` | Checks on response paths such as `structuredContent.result.assetPath`, with the operators `equals`, `approximately`, `includes`, `notIncludes`, `length`, `minLength`, `includesObject`, `notIncludesObject`, `gte`, `lte` and `exists` |
| `captureResult` | Saves a value for later cases as `${captured:key}`. With `optional: true` a field the reply lacks leaves out any argument that is just that placeholder |
| `consent` | Only for a case that tests a refusal: see below |
| `timeoutMs` | This case's own time limit |

Use unique names and clean up what a suite creates. Suites end with `runToolTests('<suite-name>', cases)`.

**Consent.** A case needs none of its own: the runner sends the grant the capability's record demands, with a nonce it mints through `describe` (`tests/test-runner.mjs`). A case that tests a refusal sets its own `consent` on the case, not in `arguments` (its capability and acknowledgement are sent as written, with a fresh nonce), or `consent: null` to send none:

```javascript
{
  scenario: 'Cleanup: delete test actor',
  toolName: 'control_actor',
  arguments: { action: 'delete', actorName: 'IT_Cube' },
  expected: 'success|not found',
  consent: { capability: 'control_actor.delete', acknowledge: 'explicit' }
}
```

### Expectations

`expected` splits on `|` (or ` or `). The **first** token is what the case proves: put `success`, `error` or `timeout` first.

| | Write | Not |
| --- | --- | --- |
| A state it may meet | `success\|already exists`, `success\|not found` | `success\|error`: it passes whatever happens |
| A refusal | `error`, or an object with the exact code | `error\|timeout`: a slow editor would pass as a refusal |

- Crashes, a lost bridge and unexpected timeouts count as infrastructure failures.
- A response with `success: false`, a nested failure or `isError: true` never passes a success-first case unless an allowed alternative matches.
- Object expectations support `condition`, `successPattern` and `errorPattern`, for exact error codes.

### Output

```text
[PASSED] Asset: create test folder (234.5 ms)
[PASSED] Actor: spawn StaticMeshActor (456.7 ms)
[FAILED] Level: get summary (123.4 ms) => {"success":false,"error":"..."}
```

Each suite writes `tests/reports/<suite>-test-results-<timestamp>.json` (gitignored). The process exits with `0` when every case passed and `1` otherwise.

### Timeouts and runner settings

| Scope | Default | Override |
|-------|---------|----------|
| Integration case | 5 s | Per-case `timeoutMs`, or `UNREAL_MCP_TEST_CASE_TIMEOUT_MS` |
| Server call | the case's timeout (5 s; the runner's setup calls 5 to 30 s) | per case `timeoutMs`; `UNREAL_MCP_TEST_CALL_TIMEOUT_MS` (60 s) applies only to a call made without one |
| Client, with progress | 300 s | `UNREAL_MCP_TEST_CLIENT_TIMEOUT_MS` |
| Wait for `/mcp` | 10 s | Fixed |
| Pause between cases | 100 ms | `UNREAL_MCP_TEST_THROTTLE_MS` |

| Other variables | What they set |
| --- | --- |
| `UNREAL_MCP_URL` | where to wait for the editor, also read by the proxy |
| `UNREAL_MCP_SERVER_CMD` / `_ARGS` / `_CWD` | how to launch the server |
| `UNREAL_MCP_FORCE_DIST`, `UNREAL_MCP_AUTO_BUILD` / `UNREAL_MCP_NO_AUTO_BUILD` | whether the runner uses and rebuilds `dist/` |
| `UNREAL_MCP_ALLOW_TS_FALLBACK` | runs the source when a build fails, instead of stopping |
| `UNREAL_MCP_TEST_LOG_RESPONSES`, `UNREAL_MCP_TEST_RESPONSE_MAX_CHARS` | how much of each response is printed |

## Unit tests

```bash
npm run test:unit            # run once
npm run test:unit:watch      # watch mode
npm run test:unit:coverage   # with coverage
npx vitest run tests/unit/<file>.test.ts   # one file
```

The tests under `tests/unit/plugin/` read the plugin's C++ source and assert required or forbidden patterns; they don't compile Unreal. Structure tests enforce file boundaries, resolvable includes and the 250-line ceiling.

## Troubleshooting

| Symptom | Cause |
|---------|-------|
| *Native /mcp did not become available before tests started* | The editor isn't running, the plugin isn't loaded, **Enable Native MCP Server** is off, or **Native MCP Port** changed: point `UNREAL_MCP_URL` at the new port |
| Every case fails with *Invalid capability token* | The proxy can't find the capability token: set `UE_PROJECT_PATH` |
| Many cases fail with `RATE_LIMITED` | The suite ran past 120 calls a minute: set `UNREAL_MCP_TEST_THROTTLE_MS=2500` |
| One case fails | Check the editor's Output Log and the newest JSON in `tests/reports/`. `tests/integration.mjs` creates assets under `/Game/IntegrationTest` and `/Game/AdvancedIntegrationTest` and actors named `IT_*`; the `tests/mcp-tools/` suites create theirs mostly under `/Game/MCPTest/...`. Each deletes them in its cleanup cases |
| A slow case times out | Give it a `timeoutMs`, or raise `UNREAL_MCP_TEST_CASE_TIMEOUT_MS` |
