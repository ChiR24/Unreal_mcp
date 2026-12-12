# PLUGIN SOURCE-CONTRACT TESTS

Vitest tests that read C++/C# **source text** and assert required or forbidden patterns. They never compile Unreal and run in CI (`npm run test:unit`). Only structural rules and security wiring are gated here; implementation spelling is not.

## WHERE TO LOOK
| Contract | Test file | What it enforces |
|----------|-----------|-------------------|
| 250 pure-line ceiling, no split artifacts, local includes resolve | `source_structure_contracts.test.ts` | Every plugin `.cpp/.cs/.h` ≤ 250 **pure** lines (non-blank, non-`#`/`//`); rejects `Common.*`, `Part\d+`, `.incl`; every `#include "Mcp..."` resolves |
| ≤25 source files per folder | `source_structure.test.ts` | Any folder under `Private/`. At cap (25, counted 2026-11-09): `MCP/Gateway`, `MCP/Transport`, `MCP/Execute`, `Foundation`, `Tests`, `Domains/ControlEditor`, `Domains/ControlActor`, `Domains/ControlActor/Placement`, `Domains/BlueprintGraph`, `Domains/BlueprintGraph/Code`; at 24: `MCP/Generated`, `Domains/Sequence`, `Domains/Sequence/Planner`, `Domains/LevelStructure` |
| Includes are self-sufficient | `source_include_self_sufficiency.test.ts` | Users of shared JSON helpers, the asset registry reads and the path refusal wording include a header that declares them (no unity-blob borrowing) |
| Builds on every compiler | `compiler_portability_contracts.test.ts` | No `/*` inside a block comment and no `//` comment ending in a backslash (clang `-Wcomment`, an error on macOS); a hidden friend never calls its own name unqualified (UE 5.0/5.1's MSVC then finds only the friend); no file-scope name that macOS declares globally (`Handle`, `Size`, `Point`...: ambiguous on Mac) |
| Crash and hang guards | `crash_guard_contracts.test.ts`, `undo_enum_guard_contracts.test.ts`, `enum_undo_contracts.test.ts`, `geometry_script_guard_contracts.test.ts`, `modal_refusal_contracts.test.ts`, `long_call_progress_contracts.test.ts` | A value the engine answers with a fatal error is refused first; an undo or rollback over an enum's saved state is refused from UE 5.7 (`UNDO_WOULD_CRASH`) and enum edits never record that state; GeometryScript calls refuse while its plugin is off; nothing is dispatched while a dialog runs its own loop; the keepalive thread never takes the lock a running handler holds |
| Token, bind, socket, SavePackage | `security_contracts.test.ts` | Constant-time token compare on both transports; non-loopback bind refused without `RequireCapabilityToken`; replies never reach an unrelated socket; import sources stay inside the project; no `UPackage::SavePackage` outside the Safety wrappers |
| Pre-queue gate | `prequeue-gate-contracts.test.ts` | Both transports authorize before enqueueing; the gate and the dispatcher resolve the same action |
| String length gate | `string_length_gate_contracts.test.ts` | Execute holds input strings to `maxLength` or the 1023 an FName holds (never a reply); the long-text params keep their raised `maxLength` |
| Browser-origin WS upgrade | `websocket_origin_contracts.test.ts` | Origin rejected before the 101 (code 4403) |
| Reflection targets | `reflection_target_contracts.test.ts` | get/set_object_property refuse `/Script` targets (outermost package) before reading or writing, and report `OBJECT_NOT_ADDRESSABLE` |
| Response identity redaction | `response_identity_redaction_contracts.test.ts` | Identity keys are redacted before a reply leaves; console_command output and the launch_build log tail go through the per-line sanitizer |
| Path refusals and registered mounts | `path_refusal_contracts.test.ts` | A refused content path is worded once (`McpPathRefusalMessage`) with the helper's own reason, never as traversal unless it was; a mounted root is a folder like `/Game`; a reply keeps a registered mount readable but hides host roots, and the inline log device never asks the engine for mounts |
| Fab bridge | `fab_bridge_security_contracts.test.ts` | No arbitrary script reaches the page; credentials never reach a reply or a log |
| Fab page scripts | `fab_add_script_behaviour.test.ts`, `fab_details_script_behaviour.test.ts`, `fab_search_script_behaviour.test.ts` (with `fab-page-script.ts`) | The page JavaScript is lifted out of the C++ raw literals and run in a `vm` against a scripted `fetch`: format, tier and engine-build selection, reply shape, refusals, and that no token or signed URL is reported |
| Python diagnostics | `execute_python_diagnostics_contracts.test.ts` | Logs carry `codeSha256`, never the code |
| Play session gate | `path_gate_play_session_contracts.test.ts` | Both dispatch entries ask `McpPlayGuard` after the resolved paths; every engine call that starts, ends, switches, re-times, redraws or feeds a Play session (or loads a level over it) sits in a file a guarded action reaches, or one with a stated reason; held input stays out of editor windows; latent work keeps the world it was judged in |
| Behaviour recipe files | `behaviour_recipes.test.ts` | Every `Resources/Recipes/<Domain>/<Name>.json` uses only the fields the plugin accepts, fills every placeholder it declares, calls no Blueprint-dependent function without `memberClass`, and ships (FilterPlugin.ini keeps `/Resources`) |

## CONVENTIONS
- Use `countPureLines()` and `sliceBetween()` from `plugin-contract-fixtures.ts`; do not hand-roll them.
- Tests read files with `fs.readFileSync` + regex; they never import plugin code.
- Add a test here only for a structural or security invariant, or one that runs the code it checks (the Fab page scripts). Behaviour belongs in an integration case (`tests/mcp-tools/`). A test that pins a handler's own lines is the anti-pattern below: 112 such files were removed on 2026-11-12.

## ANTI-PATTERNS
- Weakening a security contract to make CI pass; fix the source.
- Adding a 26th source file to a capped folder; split into a subdirectory first.
- Pinning implementation spelling (exact log strings, symbol names) as a "contract".
