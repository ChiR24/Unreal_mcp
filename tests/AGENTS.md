# TEST KNOWLEDGE BASE

Test infrastructure for the capability records, the stdio proxy and the plugin's source contracts. Vitest tests run without Unreal; MCP integration suites need a built server plus an editor serving `/mcp`. No mocks or fakes: there is no mock connection, fake upstream or in-memory server.

## STRUCTURE
```text
tests/
|-- test-runner.mjs                 # stdio client of dist/cli.js (the proxy), setup/cleanup, expectations, JSON reports
|-- test-runner-response-utils.mjs  # response-path assertions and filtered capture selection
|-- integration.mjs                 # compact representative parent-tool integration suite
|-- expectation-utils.mjs           # shared expectation parsing
|-- mcp-tools/
|   |-- core/                       # actor, editor, assets, blueprints, levels, inspect, tools
|   |-- gameplay/                   # animation, AI, character, combat, effects, GAS, inventory
|   |-- utility/                    # audio, behavior trees, networking, sequences
|   `-- world/                      # environment, geometry, level structure, PCG
|-- parameter-combination-audit.mjs # audit CLI entrypoint
|-- parameter-audit-*.mjs           # CLI, schema extraction, suite capture, coverage, context
|-- fold-twins.mjs                  # one twin case per folded family, applied by the runner and the audit capture
|-- ordering.mjs                    # byte-order comparison for the audits plain `node` runs (twin of src/utils/serialization/ordering.ts)
|-- eval/                           # search retrieval gates over TypeScript copies of the native ranker (`npm run eval:check`, own vitest config)
|-- fixtures/                       # source copies of data files (onnx/NN_Tiny.onnx for manage-ai's verify_nne_model, which imports SourceData/onnx/NN_Tiny.onnx from the project: nothing copies it there)
|-- unit/                           # Vitest behavior, security, routing, and source contracts
`-- reports/                        # generated JSON only; never add AGENTS or hand-authored files
```

Record tests look records up through `unit/support/capability-index.ts` (which also fails on an alias or tool+action pair two records claim) and check examples and schemas with `unit/support/schema-validate.ts`.

## TIMEOUT LADDER
| Scope | Default | Override |
|-------|---------|----------|
| Vitest unit | 120s | `vitest.config.ts` `testTimeout` |
| Integration per-case | **5s** | `UNREAL_MCP_TEST_CASE_TIMEOUT_MS`, or per-case `timeoutMs` (a few cleanup cases raise it to 30 s or 60 s) |
| Per-call server | the case's timeout | the runner passes one with every call; `UNREAL_MCP_TEST_CALL_TIMEOUT_MS` (60s) applies only to a call made without one |
| Client / progress | 300s | `UNREAL_MCP_TEST_CLIENT_TIMEOUT_MS` |
| `/mcp` port wait | 10s | none; `createConnectedClient` is passed 10000 |
| Inter-case throttle | 100ms | `UNREAL_MCP_TEST_THROTTLE_MS` |

Other runner env: `UNREAL_MCP_URL` (http://127.0.0.1:3000/mcp, also read by the proxy), `UNREAL_MCP_SERVER_CMD/ARGS/CWD`, `UNREAL_MCP_FORCE_DIST`, `UNREAL_MCP_AUTO_BUILD` / `UNREAL_MCP_NO_AUTO_BUILD`, `UNREAL_MCP_ALLOW_TS_FALLBACK`, `UNREAL_MCP_TEST_LOG_RESPONSES`.

The runner AUTO-BUILDS: if `dist/cli.js` is missing it runs `npm run build`, and if source is newer than dist it rebuilds unless `UNREAL_MCP_NO_AUTO_BUILD=1`. It still needs a live editor.

A build that is attempted and FAILS now aborts the run. It used to fall through to `ts-node-esm src/cli.ts`, so a full green could be reported while `dist/` — the artifact the package ships — was broken. Set `UNREAL_MCP_ALLOW_TS_FALLBACK=1` to run source anyway and accept that `dist/` is unverified. Choosing source deliberately (stale dist with `UNREAL_MCP_NO_AUTO_BUILD=1`) is unchanged.

## PACING AND ORDER (one editor, several files)
- The editor refuses a client past 120 tool calls a minute (`MaxClientToolCallsPerMinute`; never raise it for a test run). A case costs about two calls and a file's setup a burst of about 35, so at the default 100ms throttle a whole file voids itself with rate-limit refusals. Run with `UNREAL_MCP_TEST_THROTTLE_MS=2500` and leave 65s between files that share an editor.
- A file that makes or loads a level (`create_level`, `load`, `saveDirtyPackages`) runs before the Niagara effect file in the same editor: the effect file leaves `/Engine/BasicShapes/BasicShapeMaterial` dirty. Engine content is never saved, and a dirty engine asset no longer blocks `saveDirtyPackages` (`McpBlockingDirtyPackages` leaves engine content out), so the order is a habit rather than a need.
- A level Blueprint already holds Event BeginPlay at (0,0) and Event Tick at (0,208). A node placed over another is moved right to free space and the reply says where it went (`NODE_OVERLAP` only when no free slot is found), so a case that asserts a node's position places it clear of that corner.

## WHERE TO LOOK
| Task | Location | Notes |
|------|----------|-------|
| Change live test execution | `test-runner.mjs`, `test-runner-response-utils.mjs` | Owns server spawn, response normalization, retries, assertions, captures, cleanup, reports |
| Add broad integration coverage | `integration.mjs` | Canonical quick suite across parent tools |
| Add tool/action coverage | `mcp-tools/<category>/*.test.mjs` | Import `runToolTests` directly and keep setup before dependent cases |
| Change expectation parsing | `expectation-utils.mjs`, `unit/test_runner.test.ts` | Lock evaluator changes with focused unit cases |
| Change parameter audit | `parameter-audit-*.mjs` | Schema AST, suite capture, live/static evidence, reporting |
| Change architectural contracts | `unit/plugin/`, `unit/source_structure.test.ts` | These inspect source text and layout; they do not compile Unreal |

## COMMANDS
```bash
npm run test:unit          # Vitest: src/**/*.test.ts and tests/unit/**/*.test.ts
npm test                   # tests/integration.mjs; Unreal-dependent
npm run test:params        # static + strict + optional-strict parameter audit
```

## INTEGRATION CASES
- Use `{ scenario, toolName, arguments, expected }`; optional fields include `assertions`, `captureResult`, and `timeoutMs`.
- Export no custom harness: end each suite with `runToolTests('<suite-name>', cases)`.
- Keep the standard relative `runToolTests` import shape; the static audit sets `globalThis.__capturedToolSuites` before it imports each suite, so `runToolTests` records the cases instead of running them.
- Cases keep naming the pre-fold actions. At run time `runToolTests` derives one twin per folded family (`fold-twins.mjs`): the first case naming a folded member is re-run as the family's primary plus its selector value, right after its source case. The audit captures the same twins, so every advertised primary and selector is covered without hand-written duplicates.
- Use unique actor/asset names, usually timestamped, and add explicit cleanup for created state.
- Captures use `{ key, fromField }`; array captures may add `where: { path, equals|includes }` and `selectField`. Later arguments reference `${captured:key}`.
- Assertions address response paths such as `structuredContent.result.assetPath`; a success reply carries only `data`, so `resolveResponsePath` reads a `result.*` path from `data`, then `data.details`, then the reply itself. The operators `evaluateAssertions` implements are exactly: `equals`, `approximately` (with a nonnegative `tolerance`), `includes`, `notIncludes`, `length`, `minLength`, `includesObject`, `notIncludesObject` (no array item matches the subset), `gte` (numeric, the counterpart of `minLength`), `lte` and `exists`.
- An assertion naming no recognised operator is REFUSED rather than passed. It used to fall through every check and report success, which is how two `gte` assertions sat here asserting nothing; `ASSERTION_OPERATORS` in `test-runner-response-utils.mjs` is the list, and adding an operator means adding it there.

## EXPECTATION GRAMMAR
- Strings split on literal ` or ` or `|`; the first token is the primary intent.
- Put `success`, `error`, or `timeout` first according to what the case is proving.
- Success-primary cases may name narrow state alternatives such as `already exists`, `not found`, `not loaded`, or `NOT_PARTITIONED`.
- Those alternatives are a fixed list (`explicitFailureAlternatives` in `test-runner.mjs`); any other code on a success-primary string, such as `OUT_OF_RANGE`, is ignored. Use an object expectation, `{ condition: 'success', errorPattern: 'OUT_OF_RANGE' }`: the pattern is matched against the whole reply, and a fold twin keeps an object as it is.
- Do not use broad masks such as `success|error` or place `timeout` after `error`; crashes, bridge loss, and non-primary timeouts are infrastructure failures.
- Object expectations support `condition`, `successPattern`, and `errorPattern`; prefer patterns for exact controlled fallback codes.
- `structuredContent.success: false`, nested failures, or `isError: true` must not pass a success-primary case unless an explicit allowed alternative matches.

## AUDIT CONTRACTS
- Parameter schemas come from the generated parent definitions (the surface the server exposes); suite coverage is captured from `mcp-tools/` plus `integration.mjs`.
- Missing or extra actions always fail the parameter audit. `--strict` also fails undeclared test parameters, so a case for a removed action or param must go with it: one the parent does not declare, and one a success case sends that its own action's record does not.
- `--optional-strict` fails optional schema parameters absent from static coverage; `npm run test:params` enables all strict static gates.
- A folded family's former names count as declared actions (`readFoldedActionsByTool`), never as extra actions.
- Live audit mode consumes the latest `<suite>-test-results-*.json`; only successful live responses prove optional-parameter coverage.
- Treat `reports/` as disposable evidence. Diagnose failures from the newest JSON, but never edit reports to satisfy a gate.

## SOURCE-CONTRACT TESTS
- Many `unit/plugin/*contracts.test.ts` cases read C++/C# files and assert required or forbidden source patterns.
- Structure tests enforce responsibility boundaries, resolvable local includes, naming rules, and the 250 pure-line ceiling.
- When moving or renaming implementation files, update contract paths and assertions only when the intended invariant changed.
