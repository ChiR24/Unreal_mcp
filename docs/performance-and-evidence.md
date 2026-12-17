# Performance and evidence

What is gated today, what was measured once, and what is not measured. The
search floors in the first section are asserted by tests in this repository on
every CI run. The historical figures after them were copied from evidence files
under `.omo/evidence/`, which are not part of this repository, and describe the
code as it was then; the engine matrix states how and at which commit it was
run. Where no evidence exists, the gap is named rather than filled.

**How to read this page.** A figure with an evidence path behind it was
measured. A row marked **BLOCKED** was *not* measured — it is not a pending
optimization, an estimate, or a near-miss. Do not quote a BLOCKED row as a
result.

## Search ranking: gated in CI

`npm run eval:check` runs in CI and holds the gateway's search to these floors,
each asserted by a test under `tests/eval/`:

| Gate | Floor | Test |
| --- | --- | --- |
| Top-1 accuracy on the retrieval corpus | 90% | `native-gate.test.ts` |
| Top-K recall on the retrieval corpus | 98% | `native-gate.test.ts` |
| Plain-language requests that rank an accepted capability first | 1,173 | `plain-probe.test.ts` |
| Requests in a user's own words: an accepted capability first / on the first page | 227 / 274 | `wording-probe.test.ts` |
| Plain-language requests with an answer on the first page | 1,197 | `wording-probe.test.ts` |
| Precision of a first row that carries `signature` and `executeCall` | 95%, on the corpus and on the plain probe (over at least 60 and 519 such rows) | `confident-hit.test.ts` |
| Multi-property writes found as one call: first / on the first page | 6 / 10 | `multi-write-probe.test.ts` |

The floors that are counts are measured values: a change that gains cases
raises them, and none is lowered to make a change pass.

Limits that travel with those numbers:

- The tests rank with TypeScript copies of the plugin's match rules and lexical
  reranking (`tests/eval/native-ranker.ts`, `native-rerank.ts`), whose constants
  `native-gate.test.ts` holds to the C++; no test in hosted CI runs the compiled ranker (the plugin's own automation
  tests do, in an editor: the rerank tests and the held-out floors).
- The dense encoder and the cross-encoder, which join the ranking once they have
  loaded in the editor (`ranking: "hybrid"`), are not mirrored: the floors
  measure the lexical ranking a search gets before then.
- No model is involved. The gates say that the right capability ranks first
  for a request, not that a given model picks it.

## Retrieval, latency, memory and payload budgets (historical)

Source: `.omo/evidence/task-48-pure-unreal-mcp-implementation.json`
(status `PASS`, 13 declared budgets, 13 passed, 0 failed).

Measured in-process against the working tree of the time on Node 22.22.2 /
linux-x64, when the catalog held 1,335 authored records and before the
TypeScript gateway was removed. The catalog now ships **783 folded records**
(`ALL_CAPABILITY_RECORD_COUNT`) built from 1,784 authored capability sources,
each still callable by its own `{tool, action}` name, and search runs in the
plugin. Read the table as the recorded Task-48 result, not as a measurement of
the current tree; the gate that holds search today is the one above.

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

The last row is the concrete payoff of progressive discovery: a median
`describe` response is **13.4% of the union-schema baseline**.

### Limits that travel with those numbers

Stated in the same evidence file's `honestLimitations`, not softened here:

- **Top-1 cleared the gate by one case at the time.** 51/56 = 0.9107 against a
  0.90 threshold; 50/56 = 0.8929 would fail. That was not a comfortable pass,
  and a single catalog change could cross back under.
- Five residual top-1 misses remained at the time. Two (`c.C22`, `c.C40`) were
  declared **permanent honest misses**, not deferred work — neither is fixable
  by the ranker without encoding the expected answer.
- **No live Unreal Editor was involved.** All figures are in-process.
- Latency and memory are machine-dependent and are excluded from the
  deterministic hash. Treat them as indicative of this host, not as a
  cross-machine guarantee.
- `registry:check` **is** in CI (`.github/workflows/ci.yml`), so
  generated-artifact drift fails the build. Run it locally too after touching
  records.

### Model-arm accuracy: BLOCKED

`modelArm.status` is `BLOCKED_EXTERNAL` / `NOT_ENABLED`. The optional external
model arm is opt-in and was not enabled: **no model was contacted and no
model accuracy is claimed.** Any statement about model-selection accuracy for
this build would be unbacked.

## Load, soak and residue (historical, the TypeScript server)

Source: `.omo/evidence/task-51-pure-unreal-mcp-implementation.json`.

These figures measured the Node.js server that 0.6.0 replaced with a stdio
proxy in front of the plugin's native `/mcp`. No load, soak, memory or residue
figures are recorded for the native `/mcp` or for the proxy.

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
| Execute without a bridge | fails closed — 178 `FAILED_CLOSED`, 94 `REFUSED`, 0 `UNEXPECTED` |

The memory gate is falsifiable by construction: a run whose baseline is itself a
peak is scored `INVALID_VACUOUS_BASELINE`, not `PASS`, and a positive control
proves the sampler detects a deliberate 64 MB leak while an idle child stays
flat.

### BLOCKED — not measured

| Claim | Why |
| --- | --- |
| Editor retained RSS ≤ 64 MiB after warm-up | `EDITOR_OWNED_BY_ANOTHER_LANE` — this lane launched no editor, so it measured none. No editor figure is inferred from the Node figure; they measure different processes. |
| Zero residual UObjects and delegates | Observable only from inside a running editor. |
| Native `/mcp` session load and live native accept/reject parity | The native transport is served by the plugin inside an editor; this lane may not start or bind it. |

### Explicitly not proven

- Native accept/reject parity is decided against a **mirror** of the plugin gate
  (its generated header, parsed at run time, plus a source contract on
  `IsBlockedCommand`) — not against the compiled binary.
- 954 of 4,000 differential rows are non-ASCII and were left **undecidable**
  rather than adjudicated. **Parity for non-ASCII console commands is not
  claimed.**
- The auth/session and execute-envelope corpora were generated and their
  distributions recorded, but they are executed only by the native driver
  against a live editor, which is blocked. Their counts are evidence of corpus
  construction, not of server behavior.
- Consent, scope and revision refusals were exercised as corpus shapes and
  through the TypeScript envelope, **not end-to-end through the plugin's
  authorization stack.** In-editor automation tests have driven that stack
  since (`EngineWire.Core.Security.*`, `EngineWire.PathGate.*`; see
  [`security-and-receipts.md`](security-and-receipts.md)); they test behaviour,
  not load.
- Execute paths were exercised only in their fail-closed form. No editor
  mutation was performed or attempted.

## Engine support and certification

This matrix was measured on 2026-11-22 and describes the plugin as it was then.
The commit it was recorded against (`d4c6e0453`) is not in this repository's
history, and no evidence file was kept for it. It has not been re-run since: the
plugin source has changed a great deal after that day, so the table does not show that the current tree builds or passes its
automation tests on any engine. Run it again on the current tree before relying
on it.

Measured on 2026-11-22 on Linux, one engine at a time, from Epic's
`ghcr.io/epicgames/unreal-engine:dev-slim-<version>` images. Each run built a
host project's `HostProjectEditor` target with EngineWire (`Build.sh
HostProjectEditor Linux Development`), then ran `Automation RunTests
EngineWire` in a headless editor (`UnrealEditor-Cmd -nullrhi -unattended`).
The host project also enables ModelViewViewModel, Chooser and PoseSearch as
optional plugins, so `EngineWire.Foundation.EngineRoles` checks their roles on
every engine that ships them. Engine identity is read from
`Engine/Build/Build.version`.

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

"Pass" includes tests that passed with warnings. Those warnings are the
refusals the tests drive on purpose (a full request queue, a cancel of an
unknown request), the 5.8 editor's start-up SDL line, and on 5.2 the engine's
`DoesPackageExist` notice for a path that can never exist. 5.0 registers fewer
tests than later engines because some are compiled only where their engine
feature exists.

On 5.8.3 the running editor also answered `/mcp` calls: an
`inspect.set_property` of an unregistered gameplay tag on a Gameplay Ability's
`ActivationOwnedTags` was refused naming the tag, with nothing set and no
engine error logged. On 5.2.1, `inspect.describe_engine_roles` resolved
`FieldNotify.Interface` to `/Script/UMG.NotifyFieldValueChanged` (stage
`moved`).

### What these runs do not cover

- The plugin after 2026-11-22.
- Windows and macOS builds, and packaged (cooked) games. Every run above is a
  Linux editor build.
- The integration suite (`npm test`), which needs a live editor and an MCP
  client. It was not run as part of this matrix.
- UE 5.9, which was not run.
- One run per engine. A test that fails intermittently would need more runs to
  show.

## Catalog determinism

The capability records generate every published contract artifact (the
TypeScript registry and gateway manifest, which `npm install` generates and git
does not track; the native registry and shards,
[`action-reference.generated.md`](action-reference.generated.md) and
`extension-records.schema.generated.json`, which are committed). The generator is
byte-deterministic (byte-order sorting, no locale), and `npm run registry:check`
fails CI when a committed artifact differs from a fresh build. The gateway
manifest has nothing committed to differ from: `npm run manifest:check` builds it
again and fails only if it cannot be built.

## Gates that are NOT in CI

CI runs on pushes and pull requests to `main` and `dev`, in order:
`eslint --max-warnings=0`, `type-check`, `test:unit`, `registry:check`,
`manifest:check`, `headers:check`, the OR-Tools pins for every platform,
`tiers:check`, `test:params`, `eval:check`. A separate `dependency-audit`
job runs `npm audit --omit=dev --audit-level=moderate` (blocking) and
`npm audit --audit-level=moderate` (`continue-on-error`, informational); a
second matrix job (Node 20.19 and 26) adds `build`.

The blocking audit is runtime-only, so a green run proves the production
dependency tree is advisory-free at moderate and above — not the whole tree.
Dev-tree advisories are reported by the second audit without gating. Both run
in their own `dependency-audit` job, so an advisory published upstream fails on
its own rather than taking the deterministic gates with it. See
[`security-and-receipts.md`](security-and-receipts.md#dependency-advisory-posture).

Not in hosted CI, and therefore not proven by a green run: `npm test`
(integration — needs a live editor), the plugin's own automation tests
(`npm run native:check -- -EngineRoots <root>[,<root>]`, on Windows: it builds the
plugin against each engine root and runs them headless; a root that holds no engine
is skipped, so read its output for `SKIP`, and a run that skipped every root
fails), and `lint:cpp`. Two opt-in jobs need an engine:
plugin packaging runs only when `UNREAL_ENGINE_ROOT` is set, and the live
integration suite only on a self-hosted runner switched on by
`UNREAL_LIVE_TESTS`.
