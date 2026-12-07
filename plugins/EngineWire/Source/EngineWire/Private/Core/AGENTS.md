# Private/Core — request queue, game-thread dispatch, handler registration

Core owns the request queue, the game-thread drain and the per-tool handler map: the routing spine between the transports (`../Transport/`, `../MCP/`) and the domain implementations (`../Domains/`). Hazardous editor ops go through `../Safety/`.

## STRUCTURE
- `Subsystem/` (15): `UEngineWireSubsystem` (declared in `../../Public/EngineWireSubsystem.h`) split into `...Subsystem.cpp`, `...RequestQueue.cpp`, `...RequestQueueCancellation.cpp`, `...Lifecycle.cpp`, `...HandlerRegistration.cpp`, `...Responses.cpp` + sanitization/enrichment headers and `...ContentPaths.h` (which content mounts a reply may name), `...ErrorCapture.cpp` with `McpRequestErrorDevice.h`, `...RequestQueueTests.cpp`, `...RequestQueueCancelTests.cpp`.
- `Requests/` (17): `McpInflightLedger` (`Saved/MCP/inflight.json`: each call from dispatch until its reply, written before its handler runs and ended in `RecordAutomationTelemetry`; at the next start another process's entries move to `last-crash.json`; plus its in-editor test), `McpProcessRequest.cpp` (`AutomationHandlers.Find(Action)`, else `UNKNOWN_ACTION`), `McpRequestOriginRegistry` (request id → originating transport), `McpResponseCaptureRegistry`, `McpModalRefusal.cpp` (answers queued requests while a dialog runs its own loop), `McpModalDialog` (that refusal's `dialog`: title, message, buttons with enabled, read once per window and never pressed; plus its in-editor test), `McpRunOutsideTicker.cpp` (work that must not run inside the core ticker: an engine wait that ticks it again asserts), `McpUndoLedger` (the undo steps a request left, read from the transaction buffer, plus its in-editor test).
- `Security/` (6): `McpPrequeueGate` + `McpPrequeueDemand` — scope/consent authorization before anything is enqueued, on both transports. `McpConsentLedger` mints every consent nonce (native describe and the 2026-07-28 consent ask) bound to its capability and burns it once; native `/mcp` sets `bRequireIssuedNonce`, so a missing, made-up or other capability's nonce is `CONSENT_NOT_ISSUED` (the WebSocket door, with no describe, keeps the older rule). `Authorize` keeps the principal it allowed per request id (`McpRequestPrincipals.cpp`) until the response funnel forgets it, so work a request runs in-process is authorized for the same caller: `AuthorizeStep` is the whole gate minus consent, for `run_script`'s steps, burning no nonce and recording nothing.
- `Journal/` (12): `McpChangeJournal` — what changed in the editor and who changed it (mcp, user, editor; for mcp, the clients by principal identity, `McpChangeJournalClients.cpp`), read by `inspect changes_since` and by `McpChangeJournalUnsaved.cpp`, which tells each reply listing `unsavedPackages` whose change each one holds since its last save (`unsavedBy`): the recorder (object and actor events), the values a property held before and after (`McpChangeJournalValues.cpp`: "before" only from `OnPreObjectPropertyChanged`, which the Details panel raises and a code edit does not), its package events and Start/Stop, the reader (values, an actor's transform then and now), the shared state and in-editor tests (attribution, values, clients).
- `Routing/` (7): the sub-action lists the handler table routes by (`McpConsolidatedActionRouting.h` is the umbrella with the `Is...Action` predicates; one header of lists per area), read by the table and by the domain dispatchers that split a parent the same way.
- `Module/` (3: the module, its PCH and `McpOwnPlugin()`, the one lookup of this plugin by name), `Settings/` (1), `Compatibility/` (4: the engine-version macros, the MetaSound detection, and `McpCompiledFeatures`, the names `MCP_COMPILED_FEATURE` registers inside each feature's compile guard for records' `availability.compiled`).

## REQUEST LIFECYCLE
1. A transport authorizes the request through the pre-queue gate, then calls `QueueAutomationRequest()`.
2. `QueueAutomationRequest()` locks `PendingAutomationRequestsMutex` and appends; it rejects with `EAutomationQueueRejection::{NotAccepting, AlreadyCanceled, QueueFull}` (cap `MaxPendingAutomationRequests`).
3. `Tick()` → `ProcessPendingAutomationRequests()` drains 16 per tick on the game thread (re-posts itself when called off it).
4. `ProcessRequest` looks up the tool name in `AutomationHandlers` and invokes the handler; the handler replies through its socket.
5. While the handler runs, `McpChangeWatch` (`../Domains/ControlActor/Placement/`) notes the editor-level actors it spawns or modifies, and `SendAutomationResponse` adds their placement and content checks to a successful reply's `warnings`. A reply sent after the handler returned carries none, unless the work behind it runs inside `RunLatentReply` (after `RunHandlerInProcess` in `McpProcessRequest.cpp`), which opens these brackets again around a latent edit and its reply (`settle_physics`, an import through `RunOutsideTicker`, a `run_script` that waited on a step: `McpUndoLedger::Park` lets its later bracket describe every step it left, and a captured reply keeps whether it came inside brackets and the errors logged there). Core only calls it: the checks live in the domain. Beside it, `McpUndoLedger` records the transactions the request closes and gives the reply its `undo` block from the buffer: the steps it left, a handler claim the buffer dropped (`NOTHING_CHANGED`), or a cleared history (`UNDO_HISTORY_CLEARED`), and `PLAY_WORLD_ONLY` for an unbacked claim while Play runs. `McpChangeJournal::BeginRequest`/`EndRequest` bracket the same span, so the journal marks what changes inside it as this server's, and a reply gains one warning when the user changed something in the editor since the previous request. Last, `McpValidateDelta` (`Journal/`) runs the editor's save-time Data Validation on the assets the journal says the request changed (loaded ones only, never inside a batch step) and adds what it finds to `warnings`.

## CHANGE JOURNAL
- Hot path: `OnObjectModified` fires on every Modify, thousands of times in one compile. Reject on pointers and flags first and judge each package once by its pointer; no string work for a package already judged.
- Attribution: inside a request = mcp; inside an editor transaction (`GUndo` or `GIsTransacting`) no request opened = user; else editor. The editor's own actor and object edits are not kept (loading, compiling, a new level's actors); a level that opens forgets the rows of its actors once the editor's `LoadMap` is done (`OnMapOpened` comes last).
- Never name a reply field "token": the receipt redaction masks it. The cursor is `<session>.<seq>`.
- The journal is game-thread state. The transports' threads read only what it publishes: `LatestSeq()` (atomic) and `LatestCursor()` (the session under a lock), which back `ue://changes`, the native subscription sweep and the bridge's `changes_moved`.

## HANDLER REGISTRATION
The wire contract is the 23 parent tools plus `console_command`. `InitializeHandlers()` in `...HandlerRegistration.cpp` is one table:
- direct parents map to one handler method;
- `Route(Parent, Fallback, { FSubRoute... })` sends the sub-actions a sibling domain claims (`IsLightingAction`, `IsWidgetAuthoringAction`, ... from `Routing/`) to that domain under its own action name, everything else to the fallback;
- `manage_asset` routes texture and material-authoring sub-actions to their domains.

`RegisterHandler()` is defined in the same file and refuses an invalid identifier or a duplicate. Bare action names are not registered.

## ADD A HANDLER
1. Implement it in the matching `../Domains/<Domain>/` file and declare it on the subsystem.
2. Reach it from its parent's handler, or add an `FSubRoute` when it is a sibling domain.
3. Add the capability record on the TS side (`src/tools/catalog/capabilities/records/`) and regenerate.
4. Defer editor work during package save, GC, async load or unsafe map transitions: always go through the queue.

## ANTI-PATTERNS
- Editor APIs off the game thread, or invoking a handler around `QueueAutomationRequest()`.
- A second dispatching drain (see `../../Public/McpQueueFairness.h`: exactly one game-thread path RUNS queued requests). Paths that only remove queued requests without running them are allowed: cancellation, and the modal-loop answer (`Requests/McpModalRefusal.cpp`, EDITOR_MODAL_ACTIVE while a dialog's own loop stops the ticker).
- Handler logic in Core: Core routes, Domains implement.
- More than 250 pure lines per file or 25 files per folder.
