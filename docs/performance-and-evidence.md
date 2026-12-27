<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/evidence-dark.avif">
    <img src="../Public/docs/evidence.webp" alt="Three lines of type. HELD stands as solid buildings, with a steel ruler beside it marked: on every CI run. MEASURED ONCE is only printed on the ground, and has faded. NOT MEASURED is a dashed outline." width="100%">
  </picture>
</p>

# Performance and evidence

What is gated today, what was measured once, and what is not measured. Where no evidence exists, the gap is named rather than filled.

| | What a figure under it means | On this page |
| --- | --- | --- |
| **HELD** | A test in this repository asserts it on every CI run | [Search ranking](#search-ranking-gated-in-ci), [catalog determinism](#catalog-determinism) |
| **MEASURED ONCE** | It was measured, and describes the code as it was then. The historical figures were copied from evidence files under `.omo/evidence/`, which are not part of this repository; the engine matrix gives the date, method and limits of that run | [Retrieval budgets](#retrieval-latency-memory-and-payload-budgets-historical), [load and soak](#load-soak-and-residue-historical-the-typescript-server), [the engine matrix](#engine-support-and-certification) |
| **NOT MEASURED** | A row marked **BLOCKED** was *not* measured. It is not a pending optimization, an estimate, or a near-miss. Do not quote it as a result | [Model accuracy](#model-arm-accuracy-blocked), [the editor's memory](#blocked--not-measured), [what the matrix leaves out](#what-these-runs-do-not-cover) |

## Search ranking: gated in CI

**Held.** `npm run eval:check` runs in CI and holds the gateway's search to these floors, each asserted by a test under `tests/eval/`:

| Gate | Floor | Test |
| --- | --- | --- |
| Top-1 accuracy on the retrieval corpus | 90% | `native-gate.test.ts` |
| Top-K recall on the retrieval corpus | 98% | `native-gate.test.ts` |
| Plain-language requests that rank an accepted capability first | 1,180 | `plain-probe.test.ts` |
| Plain-language requests with an answer on the first page | 1,205 | `wording-probe.test.ts` |
| Requests in a user's own words: an accepted capability first / on the first page | 227 / 274 | `wording-probe.test.ts` |
| Precision of a first row that carries `signature` and `executeCall` | 95%, on the corpus and on the plain probe (over at least 60 and 519 such rows) | `confident-hit.test.ts` |
| Multi-property writes found as one call: first / on the first page | 6 / 10 | `multi-write-probe.test.ts` |
| Short requests with no matching capability flagged as unclear by the word rules | 63 | `unclear.test.ts` |

The floors that are counts are measured values: a change that gains cases raises them, and none is lowered to make a change pass.

**Limits that travel with those numbers:**

- **They rank with a copy.** The tests use TypeScript copies of the plugin's match rules and lexical reranking (`tests/eval/native-ranker.ts`, `native-rerank.ts`), whose constants `native-gate.test.ts` holds to the C++. No test in hosted CI runs the compiled ranker (the plugin's own automation tests do, in an editor: the rerank tests and the held-out floors).
- **They rank by words alone.** The dense encoder and the cross-encoder, which join the ranking once they have loaded in the editor (`ranking: "hybrid"`), are not mirrored: the floors measure the lexical ranking a search gets before then.
- **No model is involved.** The gates say that the right capability ranks first for a request, not that a given model picks it.

## Retrieval, latency, memory and payload budgets (historical)

**Measured once.** Source: `.omo/evidence/task-48-pure-unreal-mcp-implementation.json` (status `PASS`, 13 declared budgets, 13 passed, 0 failed).

Measured in-process against the working tree of the time on Node 22.22.2 / linux-x64, when the catalog held 1,335 authored records and before the TypeScript gateway was removed. The plugin now runs search against the [current catalog](action-reference.generated.md). The [roadmap](Roadmap.md#how-much-there-is-today) distinguishes records from callable `{tool, action}` pairs. Read the table as the recorded Task-48 result, not as a measurement of the current tree; the gate that holds search today is the one above.

| Budget | Observed | Threshold | Direction |
| --- | --- | --- | --- |
| `retrieval.top1Accuracy` | 0.9107 (51/56) | 0.90 | at least |
| `retrieval.topKRecall` | 1.0 | 0.98 | at least |
| `retrieval.guidedRecoveryRate` | 1.0 | 0.97 | at least |
| `retrieval.unavailableFilterRate` | 1.0 | 1 | exactly |
| `retrieval.destructiveFalseAutoSelections` | 0 | 0 | exactly |
| `retrieval.corpusScorerTop1NotBelowBaseline` | 1 | 1 | at least |
| `latency.warmSearchP95Ms` | 17.01 ms | 50 ms | at most |
| `latency.describeP95Ms` | 0.0103 ms | 25 ms | at most |
| `latency.validationP95Ms` | 0.0183 ms | 10 ms | at most |
| `memory.indexBytes` | 2,005,288 B (≈2.005 MB) | 26,214,400 B | at most |
| `payload.searchBytes` | 13,957 B | 32,768 B | at most |
| `payload.describeBytes` | 6,749 B | 65,536 B | at most |
| `payload.medianDescribeUnionRatio` | 0.1338 | 0.5 | at most |

The last row is the concrete payoff of progressive discovery: a median `describe` response is **13.4% of the union-schema baseline**.

### Limits that travel with those numbers

Stated in the same evidence file's `honestLimitations`, not softened here:

- **Top-1 cleared the gate by one case at the time.** 51/56 = 0.9107 against a 0.90 threshold; 50/56 = 0.8929 would fail. That was not a comfortable pass, and a single catalog change could cross back under.
- **Five residual top-1 misses remained at the time.** Two (`c.C22`, `c.C40`) were declared **permanent honest misses**, not deferred work: neither is fixable by the ranker without encoding the expected answer.
- **No live Unreal Editor was involved.** All figures are in-process.
- **Latency and memory are machine-dependent** and are excluded from the deterministic hash. Treat them as indicative of this host, not as a cross-machine guarantee.
- **`registry:check` is in CI** (`.github/workflows/ci.yml`), so generated-artifact drift fails the build. Run it locally too after touching records.

### Model-arm accuracy: BLOCKED

**Not measured.** `modelArm.status` is `BLOCKED_EXTERNAL` / `NOT_ENABLED`. The optional external model arm is opt-in and was not enabled: **no model was contacted and no model accuracy is claimed.** Any statement about model-selection accuracy for this build would be unbacked.

## Load, soak and residue (historical, the TypeScript server)

**Measured once.** Source: `.omo/evidence/task-51-pure-unreal-mcp-implementation.json`.

These figures measured the Node.js server that 0.6.0 replaced with a stdio proxy in front of the plugin's native `/mcp`. No load, soak, memory or residue figures are recorded for the native `/mcp` or for the proxy.

### Closed and measured

| Gate | Result |
| --- | --- |
| Node retained RSS, 32 sessions | worst **+9.24 MiB** against a 32 MiB budget |
| Node second-half growth, 32 sessions | worst **+5.66 MiB**, 32 of 32 sessions |
| Sessions started | 32 of 32, zero start failures |
| Requests answered | **1,000 attempted, 1,000 answered**, 1,000 returned the verdict their kind demands |
| Soak | **500 of 500** cycles opened and completed, 0 open-state leaks |
| Soak retained RSS | 3.23 MiB against 32 MiB |
| Process residue | 12 of 12 rounds completed, 0 residue |
| Cleanup receipts | 32 of 32 released, 0 leaked, 0 present after teardown |
| Execute without a bridge | fails closed: 178 `FAILED_CLOSED`, 94 `REFUSED`, 0 `UNEXPECTED` |

The memory gate is falsifiable by construction: a run whose baseline is itself a peak is scored `INVALID_VACUOUS_BASELINE`, not `PASS`, and a positive control proves the sampler detects a deliberate 64 MB leak while an idle child stays flat.

### BLOCKED — not measured

| Claim | Why |
| --- | --- |
| Editor retained RSS ≤ 64 MiB after warm-up | `EDITOR_OWNED_BY_ANOTHER_LANE`: this lane launched no editor, so it measured none. No editor figure is inferred from the Node figure; they measure different processes |
| Zero residual UObjects and delegates | Observable only from inside a running editor |
| Native `/mcp` session load and live native accept/reject parity | The native transport is served by the plugin inside an editor; this lane may not start or bind it |

### Explicitly not proven

- **Native accept/reject parity** is decided against a **mirror** of the plugin gate (its generated header, parsed at run time, plus a source contract on `IsBlockedCommand`), not against the compiled binary.
- **Non-ASCII console commands.** 954 of 4,000 differential rows are non-ASCII and were left **undecidable** rather than adjudicated. **Parity for them is not claimed.**
- **The auth/session and execute-envelope corpora** were generated and their distributions recorded, but they are executed only by the native driver against a live editor, which is blocked. Their counts are evidence of corpus construction, not of server behavior.
- **Consent, scope and revision refusals** were exercised as corpus shapes and through the TypeScript envelope, **not end-to-end through the plugin's authorization stack.** In-editor automation tests have driven that stack since (`EngineWire.Core.Security.*`, `EngineWire.PathGate.*`; see [`security-and-receipts.md`](security-and-receipts.md)); they test behaviour, not load.
- **Execute paths** were exercised only in their fail-closed form. No editor mutation was performed or attempted.

## Engine support and certification

**Measured once.** This matrix was measured on 2026-11-22 and describes the plugin as it was then. The commit it was recorded against (`d4c6e0453`) is not in this repository's history, and no evidence file was kept for it.

> [!WARNING]
> It has not been re-run since. The plugin source has changed a great deal after that day, so the table does not show that the current tree builds or passes its automation tests on any engine. Run it again on the current tree before relying on it.

| Engine | Plugin build | Build time (4 cores) | EngineWire automation tests | Roles checked |
| --- | --- | --- | --- | --- |
| 5.8.3 | succeeded | 408 s | 179 of 179 pass | 43 |
| 5.7.4 | succeeded | 450 s | 179 of 179 pass | 43 |
| 5.6.1 | succeeded | 432 s | 179 of 179 pass | 43 |
| 5.5.4 | succeeded | 418 s | 179 of 179 pass | 43 |
| 5.4.4 | succeeded | 413 s | 179 of 179 pass | 43 |
| 5.3.2 | succeeded | 417 s | 179 of 179 pass | 43 |
| 5.2.1 | succeeded | 361 s | 179 of 179 pass | 43 |
| 5.1.1 | succeeded | 406 s | 179 of 179 pass | 43 |
| 5.0.3 | succeeded | 444 s | 176 of 176 pass | 4 |

**How it was run.** On Linux, one engine at a time, from Epic's `ghcr.io/epicgames/unreal-engine:dev-slim-<version>` images. Each run built a host project's `HostProjectEditor` target with EngineWire (`Build.sh HostProjectEditor Linux Development`), then ran `Automation RunTests EngineWire` in a headless editor (`UnrealEditor-Cmd -nullrhi -unattended`). The host project also enables ModelViewViewModel, Chooser and PoseSearch as optional plugins, so `EngineWire.Foundation.EngineRoles` checks their roles on every engine that ships them. Engine identity is read from `Engine/Build/Build.version`.

**What "pass" includes.** Tests that passed with warnings. Those warnings are the refusals the tests drive on purpose (a full request queue, a cancel of an unknown request), the 5.8 editor's start-up SDL line, and on 5.2 the engine's `DoesPackageExist` notice for a path that can never exist. 5.0 registers fewer tests than later engines because some are compiled only where their engine feature exists.

**What was asked of a running editor.** On 5.8.3 it also answered `/mcp` calls: an `inspect.set_property` of an unregistered gameplay tag on a Gameplay Ability's `ActivationOwnedTags` was refused naming the tag, with nothing set and no engine error logged. On 5.2.1, `inspect.describe_engine_roles` resolved `FieldNotify.Interface` to `/Script/UMG.NotifyFieldValueChanged` (stage `moved`).

### Windows, 2026-12-27

Commit `4c337c7cf`, built with MSVC 14.50 on Windows 11 and run in a headless editor (`-nullrhi -unattended`), each engine in a project of its own.

| Engine | Plugin build, all 15 add-on plugins with it | EngineWire automation tests | The add-ons' own tests |
| --- | --- | --- | --- |
| 5.9.0 | succeeded, 373 steps in 15 minutes on 8 jobs | 1,005 of 1,006 pass | 26 of 26 pass |
| 5.8.3 | succeeded | 1,006 of 1,006 pass | 26 of 26 pass |

The one that failed on 5.9 expected the undo history to keep a step on a widget of the running game until Play ends. UE 5.9 drops such a step itself, and the test allows for both since. The 66 tests that look at pictures or materials ran on 5.9 a second time with drawing (Direct3D 12 on the processor, `-warp`): 64 pass. The toon look's shader was refused by UE 5.9, and a texture edited twice in a row logged an engine error; both are mended and pass in the run below. Every engine property, function, class and console variable the plugin looks up by name, and finds in the 5.8 source, still stands in that of 5.9. That is a check of the names, not of what they do.

The changes after it were built for 5.9.0 the same way (375 steps in 14 minutes) and ran there alone, not on 5.8. On `c5a0e3188`, 1,029 of 1,033 tests passed, the add-ons' 26 of 26, and with drawing 66 of 67. The four others were tests that ran for the first time: three were wrong themselves, and one showed that a text destroyed in a level was never told as gone. With that and the later changes in, the whole suite ran once more, now in a project with the renderer settings UE 5.9 gives a new one (Substrate, Shader Model 6, ray tracing): 1,034 tests, and 27 with the add-ons on, all pass. With drawing 69 ran, by the software renderer without the wave and 16-bit shaders of Temporal Super Resolution, which it cannot build. Two of them expected a picture that such a project, or a frame a second, does not give; they pass since they were changed. The changes after that whole run, up to `291c53c93`, ran with the 143 tests around them. The search check of the suite takes six minutes and ran once on these texts, before it.

### What these runs do not cover

- The plugin after 2026-11-22 on Linux, and after 2026-12-27 on Windows. On UE 5.8 that ends with `4c337c7cf`.
- macOS builds, and packaged (cooked) games. Every run above is an editor build.
- An end-to-end MCP client test on every engine. Only the two spot checks above were recorded alongside the automation runs.
- UE 5.9 on Linux.
- One run per engine. A test that fails intermittently would need more runs to show.

## Catalog determinism

**Held.** The capability records generate every published contract artifact:

| Artifact | In git | What CI does |
| --- | --- | --- |
| the native registry and shards, [`action-reference.generated.md`](action-reference.generated.md) and `extension-records.schema.generated.json` | committed | `npm run registry:check` compares the working files with a fresh build. CI also checks Git status because `npm ci` can already have regenerated stale or missing files |
| the TypeScript registry and its JSON data | generated locally, not tracked | both `generate` and `registry:check` refresh these files |

The generator is byte-deterministic (byte-order sorting, no locale).

## Gates that are NOT in CI

What is in it first. CI runs on pushes and pull requests to `main` and `dev`:

| Job | Runs |
| --- | --- |
| `lint`, in this order | `eslint --max-warnings=0`, `type-check`, `test:unit`, `registry:check`, `headers:check`, the OR-Tools pins for every platform, `tiers:check`, `caps:check`, `names:check`, `eval:check` |
| `dependency-audit` | `npm audit --omit=dev --audit-level=moderate` (blocking) and `npm audit --audit-level=moderate` (`continue-on-error`, informational) |
| `test-matrix` (Node 20.19.x and 26.x) | lint, type-check, unit tests and `build` on each version |

The matrix is a list of configured jobs, not proof of upstream support. The packaged proxy targets Node 20.19+, but the locked Vitest 5 release does not list Node 20 as a supported runtime. See [development prerequisites](../CONTRIBUTING.md#prerequisites).

The blocking audit is runtime-only, so a green run proves the production dependency tree is advisory-free at moderate and above, not the whole tree. Dev-tree advisories are reported by the second audit without gating. Both run in their own `dependency-audit` job, so an advisory published upstream fails on its own rather than taking the deterministic gates with it. See [`security-and-receipts.md`](security-and-receipts.md#dependency-advisory-posture).

**Not in hosted CI, and therefore not proven by a green run:**

| Gate | Why, and how to run it |
| --- | --- |
| the plugin's own automation tests | need an engine: `npm run native:check -- -EngineRoots <root>[,<root>]`, on Windows, builds the plugin against each engine root and runs them headless. A root that holds no engine is skipped, so read its output for `SKIP`; a run that skipped every root fails |
| `lint:cpp` | run it locally |
| plugin packaging | needs an engine: its opt-in job runs only when `UNREAL_ENGINE_ROOT` is set |
