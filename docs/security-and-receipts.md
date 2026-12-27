<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/readme/eight-gates-dark.avif">
    <img src="../Public/readme/eight-gates.webp" alt="A walled road that spells the word yes. A call drives along it through eight gates, 1 Loopback, 2 Token, 3 Contract, 4 Scope, 5 Consent in red, 6 Paths, 7 Commands, 8 Quota, to your editor at the end." width="100%">
  </picture>
</p>

# Security model, scopes, consent, receipts and errors

Every automation request is gated **before it reaches the editor queue**, by the plugin, on every door: native `/mcp`, the remote-access door and the WebSocket listener.

> [!IMPORTANT]
> **The plugin authorizes requests.** The stdio proxy checks where it can send a token, but it cannot grant a caller permission to run an action.

A local `/mcp` execute request goes through the following checks. The [refusal table](#refusal-codes) gives the detailed order, including early restrictions on callers confined to folders.

| | Gate | A call that fails it gets | Read on |
| :-: | --- | --- | --- |
| 1 | **Loopback** | no answer: the port listens on this machine only | [Network posture](#network-posture) |
| 2 | **Token** | `401` on `/mcp` | [Who the local port answers](#who-the-local-mcp-port-answers) |
| 3 | **Contract** | `UNDECLARED_PARAMETER`, `MISSING_REQUIRED_PARAMETER`, `INVALID_PARAMETER_TYPE`, ... | [Stage order](#native-execute-stage-order) |
| 4 | **Scope and caller restrictions** | `SCOPE_NOT_GRANTED` or `PATH_NOT_PERMITTED` for operations that cannot be confined to folders | [Scopes](#scopes) |
| 5 | **Consent** | `CONSENT_REQUIRED` | [Consent](#consent) |
| 6 | **Paths** | `PATH_NOT_PERMITTED` | [Path gating](#path-gating) |
| 7 | **Commands** | `COMMAND_BLOCKED` | [Refusal codes](#refusal-codes) |
| 8 | **Quota** | `QUOTA_EXCEEDED` | [Scoped tokens and quota](#scoped-tokens-and-quota) |

Behind the gates: [idempotency](#execute-idempotency), the [receipt ledger](#the-receipt-ledger) and [editor safety](#editor-safety). Kept in the open: [advisories](#dependency-advisory-posture) and [known gaps](#known-security-posture-gaps).

## Network posture

The plugin listens on loopback by default. The stdio proxy opens no listening socket: it is an HTTP client of the native `/mcp`.

| Surface | To reach it from another machine | Notes |
| --- | --- | --- |
| **Plugin native `/mcp`** | no way in: it **never binds** non-loopback | it is plain HTTP, so a token sent over a network is readable by anyone on the path. A remote client comes in through an SSH tunnel (`ssh -L 3000:127.0.0.1:3000`) or a TLS proxy that forwards to loopback |
| **Remote access door** (cloud AI apps) | Off by default. Enable for this machine, or for one run with `ENGINEWIRE_REMOTE_URL` | a second loopback port (3001) that a tunnel forwards to: TLS ends in the editor (built-in tunnel) or at your own tunnel; only OAuth access tokens or scoped tokens as Bearer, never the capability token; never `admin`, Python or C++. See [`remote-access.md`](remote-access.md) |
| **Plugin WebSocket listener** | `bAllowNonLoopback`, `bRequireCapabilityToken` **and** `bEnableTls` | off unless `bAlwaysListen` is on; **refuses to bind** non-loopback without the token requirement, and without TLS: the token travels in `bridge_hello` |
| **stdio proxy** (`UNREAL_MCP_URL`) | `UNREAL_MCP_ALLOW_REMOTE_TOKEN=1` | sends the capability token only to a loopback upstream unless this is set |

The fail-closed coupling means a LAN-exposed surface can never start unauthenticated, and no token crosses a network in clear text unless the proxy is told to send it there (`UNREAL_MCP_ALLOW_REMOTE_TOKEN=1`).

> [!CAUTION]
> **Keep token authentication on.** Loopback limits which machine can connect, not which processes on it can make calls. Do not expose the local endpoint through an unauthenticated forwarder.

Capability tokens arrive as the `X-MCP-Capability-Token` header (native MCP) or `bridge_hello.capabilityToken` (WebSocket). Both transports compare them in **constant time** (`McpConstantTimeTokenEquals` in `Private/Foundation/McpSecureTokenCompare.h`), so comparison time never leaks how much of a token matched.

<details>
<summary><b>What the WebSocket listener holds its clients to</b></summary>

- At most 32 clients.
- A client that stops reading (over TLS or not) is disconnected after a 2 s write stall instead of holding the game thread. A heartbeat timeout closes only the socket that missed it.
- A connection whose token authority changed (a settings edit, a token file replaced) must say `bridge_hello` again (`REAUTHENTICATION_REQUIRED`).
- A `requestId` still in flight is refused (`REQUEST_ID_IN_USE`), as is one holding `#` (`INVALID_REQUEST_ID`, see [What a call changes](#3-what-a-call-changes)). A cancel names only a request that socket sent.
- Payload keys starting with `_` belong to the server (a handler's own retry state) and are dropped at that door.

</details>

### Who the local `/mcp` port answers

Whatever the token setting, the local port turns away what a browser or a tunnel can be made to send (`McpRemoteAccess::RefuseOnLocalDoor`, `FMcpNativeTransport::AdmitRequest`). Host and Origin are judged before the token, the content type after it.

| | Passes | Otherwise |
| --- | --- | --- |
| **Host** | A request without a token must name this machine (`localhost`, `127.x.x.x` or `[::1]`, with a port or nothing after it; an empty or missing `Host` names nothing) and must carry no forwarding header (`Forwarded`, `Via`, any `X-Forwarded-*`, `X-Real-IP` and the client-address headers of the common edges) | `421` |
| **Origin** | A request with an `Origin` header passes only when the token requirement is on and the origin is itself a loopback page. `null` is never allowed. The WebSocket listener refuses every browser origin | `403` |
| **Token** | The project's capability token, or a scoped one, while the requirement is on | `401` |
| **Content-Type** | A `POST` must be `application/json` (a charset or other parameter after it is fine), on the remote door too | `415` |

- **Why Host.** A page that re-points its own DNS name at 127.0.0.1 names itself in `Host`, so it stops here. A request that presents a token is judged by the token alone: a tunnel in front sends it.
- **Why Content-Type.** A page of another site can make a browser post a form or `text/plain` without asking first, never JSON, so this holds where a browser sends no `Origin` at all.

> [!WARNING]
> **Keep the token on behind any proxy or tunnel.** With `bRequireCapabilityToken` off, anything that opens a loopback connection to the port acts with full authority. A raw TCP forward (`ssh -R`, `socat`, a published container port) passes on whatever `Host` its far end chooses to send, and a reverse proxy that rewrites `Host` to its upstream and adds no forwarding header (nginx `proxy_pass` with its defaults) looks exactly like a local client.

## Scopes

Four scopes (`Public/McpCapabilityScopes.h`): `Read`, `Write`, `Destructive`, `Admin`.

**Membership is exact-set with an `Admin` wildcard. It is NOT rank-based.** Holding `Write` does **not** imply `Read`. A principal must hold precisely the scope a capability declares.

- A capability that does not resolve in the canonical catalogue demands `Admin`, so an unknown action is refused by default.
- Each capability's required scope is published per-row in [`action-reference.generated.md`](action-reference.generated.md).

**A parameter can demand more as well** (`policy.raisedBy`): sending it adds that scope to the capability's own.

- `sample_motion`'s `inputs` press keys (Write).
- A screenshot's `path` and `export_mesh`'s `outputPath` pick where a file is replaced (Write; the default folders hold only captures and exports).
- Inside a folded family a name raises every sibling, so `set_view_target` checks its own case in the handler: `location` or `rotation` move the target actor, which a read-only caller is refused (`SCOPE_NOT_GRANTED`).

### Predicates vs composition

Pure, side-effect-free predicates live in `Private/Foundation/McpCapabilityAuthorization.h`. They depend only on Foundation, are shared by **both** transports, and are reproducible in a no-editor test.

Composition with the canonical catalogue, the console-command policy and the quota ledger happens one layer up in `Private/Core/Security/`. The predicate header must not reach into `Domains/` or `MCP/`.

## Consent

Three modes (`CONSENT_MODES`). The one a capability declares is published per-row in the [action reference](action-reference.generated.md).

| Mode | Takes the acknowledgement |
| --- | --- |
| `none` | none: nothing to send |
| `explicit` | `explicit` or `elevated` |
| `elevated`, such as `asset.delete` | `elevated` only |

Consent arrives as an **execute-envelope sibling, never a handler parameter**:

```json
{
  "operation": "execute",
  "tool": "manage_asset",
  "action": "delete",
  "params": { "assetPath": "/Game/Old/mesh" },
  "consent": { "capability": "asset.delete", "acknowledge": "elevated", "nonce": "<from describe's consentGrant>" }
}
```

**Copy `capability`, `acknowledge` and `nonce` unchanged from `describe`'s `consentGrant`.** If present, `onlyWith` lists which parameters trigger the grant; it is not part of the execute input. The plugin revalidates the grant:

- Its `acknowledge` must satisfy the consent level required for this call, including any parameter that raises it.
- A grant is honored **only when it names that capability**.
- On native `/mcp` its single-use `nonce` must be one describe (or the 2026-07-28 consent ask) minted for that capability (`CONSENT_REUSED`, `CONSENT_NOT_ISSUED`).
- Sent with a call that asks for none, it is neither spent nor a reason to refuse that call.

> [!NOTE]
> Never infer consent from loopback, from a prior call, from an idempotency key, or from a preview. None of those are consent.

**Which capabilities ask.** Use `describe` to check the action and its parameters. The [action reference](action-reference.generated.md#capabilities-requiring-consent) distinguishes base consent from parameter-specific requirements. Examples that ask by default include asset deletion, moves, renames and reimports, removing material nodes or wires, and source control. Neither the action name nor its scope alone determines consent.

**A parameter can raise the demand.** `policy.raisedBy` adds a scope and `policy.consentRaisedBy` can require stricter consent. An omitted parameter, `null`, `false`, an empty list or an empty object raises neither. `sample_motion` is a read, but a nonempty `calls` list runs functions as `call_actor_function` does, so it also needs destructive scope and an elevated grant. Describe with `param: "calls"` mints that grant, and the refusal's `nextCall` says so.

**A script's step carries no grant of its own.** One that asks for consent, its parameters judged too, must be named in the script's `destructive`. Otherwise it is refused (`CONSENT_NOT_LISTED`), before anything runs and again when it is about to. Naming any makes `run_script` and `save_recipe` ask for one elevated grant, which covers the list, and the consent form a client shows the user names it. A script that names none needs no grant, since it can do nothing that direct calls without one could not. `run_recipe` always asks: its list is in the recipe's file.

**When a nonce comes back.** A request refused before its handler starts (an unmet `options.require`, a dialog in the way) gives its nonce back. Once the handler starts, the nonce is spent whatever the reply says, since a handler can write a file or run a script that no change journal records. The one exception is a handler that itself vouches it changed nothing (`RefundUnchangedConsent`: a refused folder move, editor restart or graph write).

### Consent windows (opt-in, off by default)

With **Project Settings > EngineWire > Allow Consent Windows** on, the consent form a 2026-07-28 client shows the user offers a second answer beside "allow this call": also allow this capability while every path it names is under the call's folder, for its next few calls or minutes, whichever ends first (Consent Window Max Calls, at most 50; Consent Window Minutes, at most 30).

A window is explicit, bounded user consent, never inferred:

- **Only the user opens one**, by that answer. The folder is the narrowest one holding every path the call named, never a content root such as `/Game/`, and it is signed into the form's `requestState`, so an answer cannot widen it.
- **The editor asks as well.** Confirm Consent Windows In Editor (on by default) keeps a new window pending until the user also presses Allow on a notification in the editor. A client can answer its own forms (an auto-approving elicitation hook does); this setting is what keeps such a client from opening a window alone.
- **It covers little.** One capability, one caller (the token's principal) and the native `/mcp` door only; never elevated consent (`run_script`, `run_recipe`, `call_actor_function`) and never an Admin-scope capability. A covered call's payload must pass the strict path scan complete, with at least one path, every one canonical and inside the folder.
- **It can be seen and closed.** The receipt of a call a window covered names it: `consentWindow {id, usesLeft}`. `manage_tools list_consent_windows` lists the open ones and `revoke_consent_window {id?}` closes one, or all. An editor restart closes every window (they live in memory only).
- **Its limit.** A window checks the paths a call **names**. A capability that writes to a default folder when an optional path is left out is covered by the paths it does name.

## Path gating

### What holds for every caller

- **Content** must sit under `/Game`, `/Engine`, `/Script` or another content root the editor has mounted, such as `/Temp`, `/Niagara` or an enabled plugin's content (`Private/Foundation/BridgeHelpers/Security/McpProjectPaths.h`). A WebSocket client is told the mounts in `bridge_ack.contentRoots`, kept current by `content_roots_changed`.
- **A drive-letter path and a `..` segment are refused.** Backslashes become slashes and doubled separators are collapsed (`McpNormalizeSlashes`) before a path is judged.
- **A file on disk** is resolved inside the project folder (`McpResolveProjectFilePath`, `McpProjectPathsResolve.h`), never under a content mount. More under [Files a caller places on disk](#files-a-caller-places-on-disk).
- **The gate scans request values, not an allowlist of key names.** It canonicalizes first, so it sees the same string the handler will resolve. The `/Content` alias is mapped in one shared canonicalizer.
- **A truncated scan proves nothing, so it fails closed.** The scan is depth- and node-bounded and reports `bTruncated` honestly.

### A caller held to folders

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/one-folder-dark.avif">
    <img src="../Public/docs/one-folder.webp" alt="A project seen from above. TEAM A is alive, with forest, sea, snow, a city and a meadow on its roofs, inside a loop of red wire marked held to /Game/TeamA/. Around it SHARED, MAPS, TEAM B and TEAM C stand blank and without windows, marked: outside this caller's paths." width="100%">
  </picture>
</p>

A [scoped token](#scoped-tokens-and-quota) or the link of a [remote app](remote-access.md) can name the folders its caller may touch. Naming a path is only the first way out of a folder, so such a *path-restricted* caller is held in eight places:

| | What is held | By | What lies outside the prefixes |
| :-: | --- | --- | --- |
| 1 | [What a call names](#1-what-a-call-names) | the gate, then `McpResolvedPaths` | is refused before anything runs |
| 2 | [What a handler reaches](#2-what-a-handler-reaches) | the shared save, load, delete and find functions | is refused, or left out of what is found |
| 3 | [What a call changes](#3-what-a-call-changes) | `McpWriteBarrier` | is undone, and the reply becomes `PATH_NOT_PERMITTED` |
| 4 | [What a call is told](#4-what-a-call-is-told) | `McpReplyScope` | is left out or replaced, and the reply says that something was |
| 5 | [The open level](#5-the-open-level) | `McpHandlerUtilsWorlds` | reads as absent |
| 6 | [The Play session](#6-the-play-session) | `McpPlayGuard` | cannot be played, stopped or steered |
| 7 | [The log](#7-the-log) | `McpLogReaders` | keeps its lines to itself |
| 8 | [The undo history](#8-the-undo-history) | `McpUndoLedger` | is not this caller's to undo |

#### 1. What a call names

`CheckPathCoverage()` closes what value scanning structurally cannot see: folder/name joins, an omitted optional path parameter that hits a server-side default, bare-relative values. A path-restricted principal running a mutating capability that declares a path parameter must present at least one provable in-prefix target from a scan that **ran to completion**, and names every path in full: a relative one under a path key is refused, not read as `/Game/...`.

**The target must be under a parameter the action that runs reads.** A folded family's action reads only the parameters it declares (`declaredBy`), so a path another of its actions declares (a `sequencePath` beside `queue_render`) proves nothing, and neither does one under a key no record declares, which the bridge passes on. An old name a family took in is judged as the action it stands for (`create_blackboard_asset` reads `path`, not `savePath`). Whether the action declares a path parameter is judged the same way.

**A capability that changes something and names no content path** has nothing for the path checks to see, so its record says what a path-restricted caller may do with it (`policy.heldCallers`, from `records/held-callers.ts`). A record without the field (an extension's, from before it) is refused when it changes something and the action that runs declares no content path.

| `policy.heldCallers` | What it says of the capability |
| --- | --- |
| `refused` | It acts on the whole editor or project: the project's settings and config files, plugins and the `.uproject`, code, tests, builds and other processes, restarting the editor, the tools every caller sees, files outside content that every caller shares, or other callers' sessions, tasks and records. The pre-queue gate refuses it with `PATH_NOT_PERMITTED` before it is queued, on both routes and for a script's steps, before consent is asked |
| `confined` | What it changes stays the caller's own (its content, a level open in the editor that is its own, display settings the action itself names and the viewport, state kept per caller), except the folded actions and parameters its record still lists (`heldRefusedActions`, `heldRefusedParams`): `configure_editor`'s preferences save the editor's preferences, `configure_upscaler` with `persist`, `configure_game_mode` with `makeDefault` and `configure_replication`'s `net_driver` write `DefaultEngine.ini`, `play` with `separateProcesses` starts game processes that load from disk what every caller left unsaved (so whether it may start, and the count of what is left to save, would be other callers'), and `stop_sound`, `pause_sound` and `resume_sound` with `all` act on, and count, every sound the editor plays, other teams' actors' among them |

<details>
<summary><b>Folded actions, native code, SaveGames, leases, renders and recipes</b></summary>

- **A folded action** is looked up by the name the server resolved for the call, or the one the family's selector picks, never by a field the client controls.
- **A folded family one of whose actions declares no content path** carries the field too, as the gate judges the action that runs by its own parameters: revision control's `source_control_enable`, `source_control_init` and `source_control_commit_all`, Fab's `cancel_fab_import` and `download_fab_asset`, `configure_net_driver` (which writes the engine ini) and the Take Recorder's `create_take_recorder_panel` and `stop_recording` are refused, whatever path the family's other actions read.
- **A sublevel named by its plain name or a relative path** (`configure_level_streaming`, `set_streaming_distance`, `stream`, `remove_sublevel`, `set_current_level`, `move_actors_to_level`) is found only inside its paths, among the sublevels the open level streams and on disk: another caller's is answered as one that does not exist, and none is streamed in.
- **The PCG world grid** (`set_pcg_partition_grid_size` with scope `world`, the default) regenerates every partitioned PCG component in the world, so it is refused; scope `component` sets the grid of one component of its own.
- **`set_light_flicker`** keeps its materials in `/Game/Materials/Lights`, so turning a flicker on is refused to a caller whose paths leave that folder out; `enabled: false` is not.
- **Native code.** Live Coding and Module console commands, which compile or load it, are refused to such a caller as they are to a remote app, and it lists and closes only the consent windows opened for it.
- **`audit_save_games`** audits only its own SaveGame classes: the slots in `Saved/SaveGames` are every caller's, so asking for the `files` check is refused.
- **Logpoints.** Every caller sets them in one list (`set_logpoints`, `read_logpoints`, `clear_logpoints`). It reads, clears and counts only those on Blueprints inside its paths, so a clear with no `blueprintPath` leaves another team's marks and no count says how many there are. The limit of marks counts its own.
- **Leases.** It leases folders and assets by path, never an actor label, which names actors in every level. Of another caller's leases it is shown only the targets inside its paths or a folder above them, with no holder or note; a lease wholly outside its paths is neither listed nor counted, and a write refused under a lease is told only the lease's id and time left.
- **Renders and recipes.** It stops only a Movie Render Queue render its own `start_render` began (asked while another caller's runs, it is answered as when none does), and its run of a recipe does not stamp the recipe file, which is every caller's.
- **The render queue** is one for the editor, and it reaches only the jobs whose sequence and map both lie inside its paths:
  - `create_render_job` makes no job whose map (the level open in the editor, when `mapPath` is not sent) lies outside them.
  - Another caller's job asked for by id or name is answered as a job no one has, and a call naming no job takes its own last one.
  - `queueJobCount` and `remove_render_job`'s `allJobs` count and remove its own jobs, `onlyJob` puts down only its own other jobs, and the queue's job and work limits weigh its own jobs.
  - Its `start_render` renders its own enabled jobs alone: the others are put down until that render is over, also when the call ends first, and then enabled again.
  - The editor renders one queue at a time and goes from job to job of it, so while any caller's render runs `start_render`, `create_render_job`, `queue_render` and `remove_render_job` are refused `MRQ_ALREADY_RENDERING`.

</details>

The socket-thread scan cannot read the editor's mounted roots, so values it cannot root are read again on the game thread just before the handler, or a script step, runs (`McpResolvedPaths`): every value under any key and every JSON object key, rooted as handlers root it. What leaves the prefixes is refused with `PATH_NOT_PERMITTED` before anything runs.

<details>
<summary><b>How each kind of value is judged</b></summary>

| A value that is | Is judged |
| --- | --- |
| a path under a mount (`Game/TeamB/SM_Rock`) | as that path; the engine's own, such as `Engine/BasicShapes/Cube`, passes as the shared rooting lets it |
| a file inside a content folder | the whole value read as one path first, spaces and all; a file whose name makes no package name, such as a source file with a space in it, by the content folder it sits in |
| export text (`StaticMesh'/Game/...'`), a path inside a type spec or list (`Object:/Game/...`) | by the path inside it |
| a redirector | by its destination. One on disk that the asset registry has not read yet (asset discovery after the editor starts) is read from its file before it is judged, or refused while it cannot be |
| a relative path under `/Game` (`TeamB/SM_Rock`) | where a handler reads it as content, since it may as well be a label, a ratio or a MIME type. The shared rooting (`McpRootedContentPath`) roots it only inside the prefixes or the engine's own, whether or not anything is there, and no reply turns on what exists outside |
| a bare name | where a handler resolves it. Path rooting, the asset loaders, and the class, Blueprint, struct and enum lookups by name resolve only to content inside the prefixes or the engine's own, and their not-found listings and the receipt's `similarAssets` name nothing else |

**References a property write adds.** A property write that adds a reference outside the prefixes and the engine's own anywhere in its value (a struct's fields, a container element, a soft path, a redirector whose chain leads out) is put back and refused, whether the write succeeded or not. References are counted per slot, so a second slot taking an object the value already held is judged too.

</details>

#### 2. What a handler reaches

The gate sees what a request names; a handler can still reach other packages (a default folder, an actor by label, a reference, a dependent). So the request's principal stays active while its handler runs (`McpCapabilityPrincipal::FActiveRequestScope`, a latent reply included), and the shared sinks ask it before they act:

- the asset save, level save and delete wrappers
- the reflection target check (`McpSafeReflectionTarget::IsAddressable`), every object-reference hop of a property walk too
- new-asset package creation
- the actor finders, searches and listings, which leave out what lies outside the prefixes. An actor counts as its level's map package

#### 3. What a call changes

What a request changes is judged too, whatever named it (`McpWriteBarrier`). A handler also writes where no value points: the level open in the editor (a spawn, a placed brush, a world setting) or what an edit spreads to. While a path-restricted caller's request runs, every package it marks dirty is held to the prefixes (an actor by its level's map, wherever its own file is), and its reply waits until the handler has returned.

A request that changed content outside them has the undo steps it left undone, and its reply becomes `PATH_NOT_PERMITTED`, giving only how many of its own undo steps were undone (`undoneSteps`) and whether all of the change went with them (`fullyUndone`): nothing says what or where it changed outside them.

<details>
<summary><b>Late replies, scripts and what undo cannot take back</b></summary>

- **A reply that comes later** (a latent reply, a watched `set_property`, a script waiting on a step) has that change undone as soon as the bracket that made it ends, before another call can stack a step on it, and its later reply is still the refusal.
- **A `run_script` step** that changes content outside the prefixes stops the script there, and a watched `set_property` that did answers at once.
- **An enum's saved state.** The undo stops before a step that holds one (from UE 5.7 applying one crashes the editor), and the refusal then says the change stays, unsaved. `split_enum` records its display names as one step undo can apply.
- **`#` in a request id.** On the WebSocket bridge a `requestId` may not contain `#`, which joins a request's id to the ids of the steps the server runs for it (`INVALID_REQUEST_ID`, nothing runs).
- **`save_all`** leaves another prefix's dirty packages unsaved, neither named nor counted: the count it gives is of the caller's own packages it left dirty (one `assetPaths` left out, an actor's file beside its own level), so it stays the same however many other callers leave unsaved.
- **The unsaved packages a level read or load gives** (`unsavedPackages`, their count, the dirty package counts of `load` and `create_level`, a `saveDirtyPackages` that saves only the caller's own) are the caller's alone in the same way. A load over another team's unsaved level is still refused, since it would drop that work, in the same words however many there are. `discardUnsaved` drops only the caller's own (`load`, `create_level`, `create_level_structure` with `loadAfterCreate`, the lighting level bootstrap).
- **A delete** cannot be undone, so it is judged before it runs: a path-restricted caller never deletes an asset, folder or level that content outside its prefixes still uses, `force` or not (`manage_asset` `delete`, `delete_enum`, `delete_struct`, `manage_level` `delete`, and the duplicate an import cleanup replaces; the delete wrappers `McpDeleteAssetAndFile` and `McpSafeDeleteFolder` refuse it too, whatever calls them). The asset is kept, and its users there are given as one `[outside this caller's paths]`, never named or counted (`delete_struct` lists none).

</details>

<details>
<summary><b>Edits that spread past what they name</b></summary>

An action whose effect spreads past what it names refuses before changing anything when the spread leaves the prefixes:

- `recompile_struct` with a user of the struct elsewhere.
- A write to a Blueprint's default or component template, by `set_property`, `edit_variable` `set_default` or `edit_scs` `set_property` and `set_transform`, or a behaviour recipe's new default for a variable the Blueprint already has, that would change copies placed in a level outside them that still follow it, and for `set_property` and the recipe a Blueprint made from it there. `set_transform`, and each edit in a `modify_scs` batch, count only the fields they change, a field set twice in one edit once, by the value it had before.
- A second edit of one component in a `modify_scs` batch, whatever name it uses for it, or an edit of one the batch adds: it counts any copy outside.
- A placement or a non-empty `properties` object on a component that `modify_scs` or `add_scs_component` adds, while any copy is placed in a level outside them, since every copy has the new component by the time those are written.

What changes only the class spreads nowhere, and is allowed:

- **Adding, attaching, reparenting and removing a component**: each copy takes it as it is rebuilt. The overlap setting such an edit gives the copies of a Blueprint that floats is left as it is on a copy outside the prefixes (and on the class default while such a copy follows it).
- **A mesh or material given as a component is added** goes on its template before the compile, on both routes. With a copy placed outside the prefixes, a batch that adds one name twice, the second time with something to set, is refused whole before its first add, and an add that only finds an earlier one's component as the batch runs is refused by itself.
- **A new variable's `defaultValue`**, an object or array (`{x,y,z}`, a list) as much as text, goes in with the variable before the compile that adds it, so nothing is written to a copy afterwards.

</details>

#### 4. What a call is told

A reply can name content the request never pointed at: a listing or audit of the whole project, the world the call ran in, a reference held by the caller's own content. So what a path-restricted caller is told is held to its prefixes as well, on both routes (`McpReplyScope`, in the one funnel every reply leaves through, after the funnel's own additions such as `worldName`).

Each value is read for what it is: every `/`-rooted content path in it, whole, in export text, a type spec, prose or a JSON key, is judged by its package (a Play In Editor copy by its map, an actor's own file by its level's map).

| A path outside the prefixes | What becomes of it |
| --- | --- |
| in a list entry | the entry is left out whole, so nothing else it says gets out either |
| as the key of a field | the field is left out |
| anywhere else | the path, with any sub-object after it, becomes `[outside this caller's paths]` |

Content inside the prefixes, the engine's own, the folders above a prefix (`/Game`) and what the request itself named stay. A reply that lost anything says so in its `warnings`, without saying how many entries or paths went. A path whose canonical form cannot be trusted (`..`) counts as outside.

<details>
<summary><b>Names and labels of other teams' actors</b></summary>

- **An actor's name or label is judged by its level.** In a world the caller is given, the names and labels of actors in a level outside its prefixes (one streamed in from another team's folder) become the same placeholder, unless an actor inside its prefixes has that name too, the engine gave it (its own class and a number: `PointLight2`), or the request itself said it. A name is matched as the actor spells it.
- **A label that is an ordinary word** (`Camera`, `Cube`: letters, with no capital inside) is also a field, a component's name or a word of a warning, so it is taken for the actor only where a field says an actor (`actorName`, a list of `actors`, `mountedOn`, `usedBy`, `camera` and the like, `parent` in a reply about an actor, or `name` and `label` beside that actor's `class`).
- **A log line** that names one is not shown to the caller.

</details>

<details>
<summary><b>Lists, and the counts beside them</b></summary>

- **An entry that says which content it is** (its `path`, `objectPath`, `package`, `packagePath`, `assetPath`, `levelPath` or `actorPath`) is decided by that path alone. The caller's own entry stays, with what it says of other content replaced (an actor of its own level whose class is a Blueprint in `/Game/Shared` is listed, its `class` replaced).
- **An entry with none of these keys** still goes on any outside path in it.
- **An entry left empty** by what it lost (an audit cycle of other teams' packages) goes too.
- **A count beside a list that lost entries** (`allMapsCount`, `brokenCount`, `folderCount`, `matchCount` beside `matches`, and `count`, `total` or `totalCount` beside one such list) is set to what is left when it counted the whole list. It is left out when it counted past it (a total of other pages, a list cut at a limit) or may count another list (beside a second cut list, or one as long as it).

</details>

<details>
<summary><b>Numbers a handler counts itself</b></summary>

A number names no content the reply can be judged by, so a count or total a handler makes of the project is held where it is made: the asset registry is enumerated as the caller may see it (`McpHandlerUtils::GetHeldAssets`). For a path-restricted caller, these count only content inside its prefixes and the engine's own:

- `list_levels`' `allMaps` and `allMapsCount`
- an asset listing's `totalCount`, `hasMore`, `nextOffset` and `folderCount` (a listing with no path reads all of `/Game`, its name `filter` included)
- the reports, searches, audits and inventories whose root is `/Game` when none is given: `generate_report`, `find_text`, `thumbnail_sheet` and `find_assets_like`, `get_ai_info`'s inventory, `manage_sequence` `list`, the Blueprint slice, the GAS, input, Niagara data channel, shader, SaveGame and ship readiness audits, the viewmodel listing
- the data registry listing
- the referencers and dependencies a reply follows or counts: `get_asset_graph`'s `nodeCount`, a blend space's recompiled AnimBlueprints, an input or data channel audit's users
- `caption_assets`' `totalCaptions`
- `audit_project`'s facts, findings and message

**`find_text`** neither lists nor counts a hit whose text names content outside them (a reference, or a soft path kept in a string), so its `matchCount`, `truncated` and message count only what its reply may show.

**`audit_project`** reads references from its own packages only (an asset of its own that only another team uses reads as unused), runs on an incremental engine of its own, so what came and went since its last call is its own work's, and is told no config-named package of another team. Whether another team's package exists is not its to learn, and the registry drops a deleted package's referencers' edges to it, so a reference of its own to one is left out of its facts, on the incremental engine and on clingo alike: no `dep`, `soft` or `exists` fact names it, `hardReferences` and `softReferences` count only references to packages inside its prefixes and the engine's own, it is never reported broken, and the package is never looked up or read again, so its being made or deleted changes none of the caller's facts, counts or findings, a forced rebuild's included.

The open level's facts are held the same way: an actor of its own that uses another team's Blueprint, mesh or material gets no `uses` fact for it, its `actor` fact gives the nearest class above it inside the prefixes or the engine's own (which follows that Blueprint's own parents), and no `cls` or `parent` fact names a class in another team's package.

**`generate_report`**'s `unreferenced` report likewise counts only referencers inside the caller's prefixes, so its own asset that only another team uses is listed whether or not that team still uses it (a [delete](#3-what-a-call-changes) keeps it).

**A pagination `cursor`** carries the folder it continues, which the gate cannot read: one into a folder outside the prefixes is refused with `PATH_NOT_PERMITTED`.

</details>

<details>
<summary><b>Where the editor stands: revisions, change cursors and what every caller asked</b></summary>

How often these move counts what every caller does, so they are held the same way:

- **Live state revisions** (`ue://state/revisions`, a reply's and a receipt's `liveRevisions`, the `expectedRevisions` a call pins, and what `query_result` says has changed since a kept result was made) are counted for its prefixes alone, each set from a start of its own (`FMcpLiveStateRevisions::SnapshotFor`), so a pin read under other prefixes is stale. Its selection revision moves only when what of the selection lies inside them changes, its package and asset registry revisions only with packages inside them (an actor's own file as its level's map), and its level revision when a new map opens or one of its levels becomes or stops being current. Another team's edits neither move what it reads nor refuse its pinned call with `STALE_STATE`.
- **The change journal's number** counts every caller's changes, so such a caller is never given it. Its cursor (`changes_since`, `ue://changes`, the bridge's `changesCursor`) is the number of the latest change inside its prefixes (at first, of where the journal stood when it asked; of a `changes_since` reply that says `truncated`, of the last change it lists, so the caller calls again with it until no `truncated` comes back), sealed under a key of this editor run and its prefixes, which it hands back but cannot read. A plain number of this run or another caller's cursor is refused (`INVALID_ARGUMENT`), and its cursor expires only when the journal drops one of its own rows. A cursor of an earlier editor run, plain or sealed, has expired for every caller (`CHANGE_CURSOR_EXPIRED`).
- **What a subscription hears** (`ue://changes`' revision, `notifications/resources/updated`, the bridge's `changes_moved`, each at most once a second on its own clock) moves only with changes inside its prefixes, those of its token as they are now. After a settings edit or a replaced token file it hears nothing until its authority is taken again. On `/mcp` its next request does that: an open subscription is told at once if something moved inside its prefixes meanwhile, or if the prefixes themselves changed, and follows the new ones from then on. A bridge socket's next request is refused with `REAUTHENTICATION_REQUIRED` and it must send `bridge_hello` again: that `bridge_ack` gives the `changesCursor` to go on from, and `changes_moved` follows with the next change inside its prefixes.
- **`system_control reprove`** runs an audit the first time it is asked for, with `force: true`, when a file it reads changed, and always when it judges live state no change record carries (`audit_rendering`, `audit_budgets`). Otherwise it runs again only for a change to the caller's own content or to what that content uses, however widely that is used (an audit naming no folder reads its prefixes), and one a full journal dropped counts too; the reason it gives names its own content alone. Only its own dropped rows run every audit again, and it is given no `journalSeq`.
- **How many requests every caller made** is not told it: its receipts' `ledger` carries `paramsNonce` alone, a queue refusal's and a timeout's too (the log's `index`, `size` and `root` count every call), `system_control verify_ledger` is refused to it as `read_ledger` and `prove_ledger` are, `ue://health` gives it readiness alone (no diagnostics, sessions or metrics), and `ue://automation-bridge` no `pendingRequests` or session summary.

</details>

<details>
<summary><b>What is added to a reply on its way out</b></summary>

Such a reply is built as its caller from the moment its handler returns until it is sent, however late it comes (held until the handler returned, from a ticker or a task, or turned into a refusal). So what the funnel adds to it is what that caller may see:

- the world it names and whether its game is paused (a world the caller is not given adds no `worldName` or `gamePaused`)
- the warning that the user changed something
- the verdicts of `options.expect`
- the assets a miss is told are near

On `/mcp` the receipt built from the reply (its `suggestions`, `similarAssets` and `nextCall`) is confined again, last, before an idempotent replay, the ledger or a task keeps it. A script step's reply (`run_script`, `run_recipe`, a reprove audit) is confined the same way before the script reads it, so nothing the script builds from it (a value, a count, a branch) can say what was left out. A step's refusal still names what the step itself named.

</details>

#### 5. The open level

The level open in the editor is content too. A path-restricted caller is given the editor world, the game Play In Editor runs (judged by the map it was copied from), the level's actors, the selection and the level viewports only when that world's map lies inside its prefixes (an unsaved level, under `/Temp`, does not). Every handler reaches them through one place (`McpHandlerUtilsWorlds`), where a withheld world reads as absent.

The editor's own windows show every prefix's content (the Content Browser, the Outliner, the level's tab), so such a caller is given none: `read_editor_ui` and `full_editor_window` screenshots are refused, and a call made while a dialog holds the editor is answered `EDITOR_MODAL_ACTIVE` without the dialog's title, words or buttons.

<details>
<summary><b>What is said when the level is withheld</b></summary>

- A request that was not given one of these says so, its latent reply too: the reason is added to a failure's message. A failure the handler answered as having no world, viewport or Play session (`NO_WORLD`, `PIE_NOT_RUNNING` and the like) becomes `PATH_NOT_PERMITTED`, while any other failure keeps its own code. A success says it in its `warnings`.
- Whether a play session runs is still known to every caller, so an edit the engine cannot take mid-play is refused alike.
- The editor's own bookkeeping and safety checks (the write barrier, the change journal, the refusal to load a map over unsaved levels) still see the open level whoever's it is (`GetEditorWorldUnheld`, for no reply).

</details>

<details>
<summary><b>Other teams' actors in a level the caller is given</b></summary>

- **Each actor is judged by its own level's map**: another team's streamed sublevel or Level Instance keeps its actors out of the actor list, the selection, `get_scene_stats` and `get_performance_stats`, and its sublevels out of the counts and lists of `get_level_details`, `get_world_settings` and `get_level_structure_info`.
- **Unbuilt lighting** takes in every level loaded in the world, so those three never give such a caller its count. Asked why a static light lights nothing (`explain` lit), it is told only whether the built lighting of that light, and of the actor it asked about (`targetActor`), is there.
- **Another team's level made the current one** is neither named, counted nor said to be unsaved by `get_current_level` or `get_summary`.
- **`audit_placement`** sweeps such a caller's actors in full each time, with no count of what changed since its last sweep (every team's edits moved that count and what was reused), and looks for a copy of its actor standing in the same place among its own actors only.
- **`set_nanite`** gives the Nanite usage flag to, saves and counts only materials the caller may change: those in the mesh's own slots and those its copies in the caller's own levels draw with, never one a copy in another team's streamed level puts on it.
- **Map Check** (`run_map_check`, and the findings a write's reply gives) lists and counts only the messages on the caller's own actors that name nothing outside its paths, never a note on the whole world (texture streaming, BSP material references, lighting to rebuild), and not those the log's filters hide. A message the check draws from other content in the world (an actor in the same place, a light sharing a light GUID, another active sky light or sky atmosphere) is worked out again among the caller's own actors, as is the file name length of its own levels, unless the log's filters hide its severity.
- **A benchmark during Play** (`tickCosts`, `tickingClasses`, `blueprintTickMs`) names, counts and sums only the caller's own Blueprints, in its own levels.
- **A preview world** (an asset editor's, the Blueprint editor's, a thumbnail's), or one the navigation probe keeps for itself, is never given to such a caller and is never given as the reason a call failed, so an SCS edit or a call made while an asset editor is open is answered as for any other caller.
- **A `game_viewport` screenshot** captures only a running game the caller is given, never the engine's game viewport in its place.
- **An edit made in the editor** (making a cloth, flesh, groom binding, Geometry Collection, sim cache or replay, opening a USD stage) answers `PIE_ACTIVE` only while Play runs. One that only makes assets runs while another team's level is open, and one that places actors in the level answers `NO_WORLD` for want of one.
- **Clearing or replacing the selection** (`focus_actor`, `set_selected_actors` with replace, a swarm rollback's paste) leaves another team's selected actors selected, deselects BSP surfaces only in the levels inside the prefixes, and tells the editor of the change as the engine's own clear does.
- **`get_editor_focus`** lists, counts and names only the open asset and Blueprint editors whose asset lies inside the prefixes or is the engine's own (`/Engine` content), as every held read gives it.
- **`ensure_single_sky_light`** counts, names and keeps only the caller's sky lights. How many another team's level streamed into its world holds moves when that team adds or deletes one, so nothing the call says or does depends on them (a caller with none of its own is given one in its own level), and its reply says in the same words every time that those outside its paths are neither counted nor changed. A caller not held to paths counts every sky light in the level, since their light adds up.

</details>

#### 6. The Play session

A Play session copies the level open in the editor, so the same rule holds for the session itself (`McpPlayGuard`, called in both dispatch entries before any handler runs).

| While | These are refused |
| --- | --- |
| a session runs whose world is withheld from the caller | every action that acts on it through the engine, with `PATH_NOT_PERMITTED` and the withheld sentence alone: `stop`, `eject`, `possess`, `pause`, `resume`, `step_frame`, `set_game_speed`, `set_fixed_delta_time`, `set_camera_fov`, `set_view_mode`, `set_show_flags`, `simulate_input`, `sample_motion`, `measure_juice`, and a level load (which would end the session). `play` is refused too, never answered as already playing |
| no session runs, and the level it would copy is withheld | `play`, `run_play_tests`, `settle_physics`, `record_sim_cache`, and `sample_motion` with `startPlay` |

**The user's own Plays are remembered for `get_last_play`:** where the player was, where the game put them back, and what the camera saw last. It is the last 8 Plays, in the editor's memory until it closes, and never a key, button or pointer. A caller held to folders is told of a Play only when every level in it lies in them, and never that there were others.

<details>
<summary><b>Streaming, input and captures</b></summary>

- `manage_level` `load` with `streaming` adds the level to the editor's world instead, as `add_sublevel` does, and is judged there like it, not as an action on the session (`open_level` never streams).
- A failure such a caller's handler answered as having no Play session while one runs says only the withheld sentence, never that no session runs or that Play ended.
- Its `simulate_input` keys and pointer reach only its own Play viewport: a key, click or pointer move that would land in an editor window is refused, and a refused key release leaves a pressed key's scheduled release in place.
- A path-traced screenshot, a frame budget fit and the replay and photo mode probes keep the world they were judged in and end (`VIEWPORT_CHANGED`, `PIE_NOT_RUNNING`) when another one takes its place.
- **`host_lan_server`** travels such a caller's Play session only to a map it names by a package path inside its paths; an engine map is outside them. A name with no leading `/` and no `:` is taken from `/Game` first, so it is judged as the path it stands for. The engine's travel also loads a map given as a file on disk or, behind `unreal:`, as a bare name it looks up, and joins a server at an address, so those are refused (`PATH_NOT_PERMITTED`) whatever exists. A path that holds no map (nothing there, another kind of asset, a redirector) is `LEVEL_NOT_FOUND`, and the session stays as it was. The game mode the URL's last `game=` option names, through the project's game mode aliases, as export text or by a native package's short name, must be inside its paths or the engine's, and so must what a redirector there leads to.
- Its travel options, for a host and a join (`serverOp: join`) alike, may not have the engine load something else, record or write: `closed`, `failed`, `restart`, `SeamlessTravel`, `Mutator`, `DemoRec`, `NetDriverDef` and any option that starts with `-` (which removes a project player setting) are refused by name (`PATH_NOT_PERMITTED`). The rest pass: the session's own (`Name`, `MaxSpectators`, `LAN`...) and any key the game's own code reads.
- A join's `serverAddress` is an IP address or a host name with a dot in it, for every caller: from anything else (`localhost`, a text with `#`) the engine reads no host and loads a map of that name instead, so it is refused (`INVALID_ARGUMENT`).

</details>

#### 7. The log

The editor's log is held the same way (`McpLogReaders`). Each line keeps whose request logged it, with the prefixes that caller held then, so the same caller with its prefixes changed reads none of its earlier lines. A line no request logged belongs to no caller.

A path-restricted caller reads only the lines its own requests logged that name nothing outside its prefixes, by path or by a bare name:

- in `read_log`
- in the live log it subscribed to (on a bridge socket and on an `/mcp` session alike)
- in the log warnings a reply carries
- in a debug contract's `logged` count, where the running game's log, which no request owns, reads as unknown

Records of the whole editor, every caller's work at once, are refused to it with `PATH_NOT_PERMITTED`: the log of an earlier run, UnrealBuildTool's and Live Coding's logs, crash reports, Unreal Insights traces, and listing or deleting the MCP's output files.

<details>
<summary><b>How a bare name in a line is judged</b></summary>

- The engine names a world it closes, an asset or a class by its short name, so each word that is the name of an asset or world in memory when the line is logged is judged by its package. A line whose names cannot be looked up then is withheld.
- A bare name counts as outside content only when the caller's own request did not supply that word and no object of that name lies within its reach. A name holding `-` or a sub-object's name is looked up whole.
- Every name a request supplies is kept for that judgement for as long as the request is open, however long a latent call runs and however many calls come meanwhile, and dropped once it has ended. A path-restricted call supplying more than 65,536 distinct names, or nesting them more than 32 levels deep, is refused with `INVALID_ARGUMENT` before it runs.

</details>

<details>
<summary><b>Live-log subscribers whose token changed</b></summary>

- A subscriber with no principal on record, such as a bridge socket told to authenticate again (`REAUTHENTICATION_REQUIRED`), is sent no line, and that socket's log subscription ends with its principal.
- Nor is one whose token authority changed since it signed in (a settings edit, a token file replaced), whoever it is. A bridge socket's subscription then ends, as the refusal of its next request ends it, and an `/mcp` session is sent lines again once its next request takes its authority as it is now.
- The live log does not read the token file once per line: it stats it, and reads it only when the stat changed since the last read, or the last read came within two seconds of the file's times (file systems keep them to the second), or the last read is two seconds old. So a token file written over, renamed over or removed before a line is sent is seen by that line, one with the size and times of the old within two seconds, and a settings edit at once. A request reads the file each time, so the first one after the file is replaced is refused.

</details>

<details>
<summary><b>Console commands, Blueprint errors and the crash notice</b></summary>

- **The caller's own lines only.** `console_command`'s `log`, an import's failure reason and a level save's refusal reason hold only the lines the caller's own call logged that it may read, so another thread's lines are left out of them.
- **Console commands.** A path-restricted caller reads console variables (a name alone, or with `?`) and runs the display commands `stat`, `show` and `viewmode`, though never a `stat` verb that writes, reads or ends a stats file or switches the stats system or which stat groups are collected for every caller (`startfile`, `stopfile`, `testfile`, a dump, `testdisable`, `toggledebug`, `namedmarker`, `group`; `show_stats` takes none of them as a stat group either). What such a command prints itself, `console_command`'s `output`, is judged line by line the same way, since a variable's value or its history can name another team's asset by a bare name.
- **Console variables are read, not set.** It sets no variable it names, by `console_command` or `configure_display`'s `set_cvar`: a variable is every caller's setting, and some name the files, programs or hosts the editor then uses (a shader symbol folder, the RenderDoc library, an HTTP mock). Text after the name sets it as the console reads it, so `?x` or `""` sets it too. The display settings an action names stay the caller's: `configure_display`'s quality, resolution and fullscreen, `set_viewport_resolution`, and `configure_performance`'s session settings.
- **Nor through a Level Sequence.** A console variable track sets the variables its sections name while the sequence plays or renders. A path-restricted caller adds none (`add_track`, whose types `list_track_types` leaves out), and a property write that gives its variables to a section of one, or to a console variable preset a section can read, on any route or as an object made inside another value, is put back and refused. A sequence inside its prefixes whose track a caller not held to paths made still plays and renders, setting what that caller chose; the engine puts the variables back when it ends.
- **Blueprint runtime errors** (`playtest`'s message and verdict, `explore_level`'s findings, `runtime_report`, the warnings a reply carries) keep the level (or package) of the object behind each hit. A path-restricted caller is told of an error whose Blueprint lies inside its prefixes or is the engine's own and that an object counted inside them (or the engine's own) raised, with only those hits counted and those objects named.
- **The error's words.** Each level (or package) keeps what its own first hit said: the message, the Blueprint variables and the cause read from that hit's object. The caller is told the message and cause of the first of its own levels whose message and cause name nothing outside its prefixes, by path or by a bare name, and of that hit's variables those whose values name nothing outside them by a bare name.
- **Bare names in them** are looked up when the hit is recorded and their packages kept with it, so an object one names still counts after it is gone (a destroyed actor the cause names, once garbage is collected). A hit whose names could not be looked up (a save or garbage collection running) leaves them to its level's next hit.
- **A shared Blueprint.** Another team's hits of it, and what they said, neither hide the error from the caller nor reach it, nor push the caller's own hits out of a window's count: each level keeps the times of its own newest hits, and when hits of a window were dropped the error is still told, as at least the hits kept.
- **The notice that the last editor ended while running a capability** goes to each caller once: to a caller held to paths only when the call that was running was its own, and to a caller held to none whoever's call it was. Telling one caller uses up no other caller's notice.

</details>

#### 8. The undo history

The editor keeps one undo history for every caller, so its steps are held by whose they are (`McpUndoLedger` keeps the caller of the request that left each step). A path-restricted caller undoes and redoes only a step its own calls made that changes nothing outside its prefixes. Another caller's step, or the user's, is refused with `PATH_NOT_PERMITTED` and nothing of it is named, neither its title nor what it changed. With nothing to undo it is not told what cleared the history (the engine names the level another caller loaded).

Its own step that also changed objects outside its prefixes (a side effect of its edit) is refused to its undo, redo and rollback without naming or counting them: how many there are is the other team's. So are `rollback_agent` and a branch's shelve and merge (`system_control branch`) that would write outside its prefixes.

<details>
<summary><b>Restore points and scripts</b></summary>

- Each caller has a restore point of its own, which no other caller reads, ends or is kept by from opening its own.
- A path-restricted caller's restore point lists only its own steps (`stepsByOthers` says another's lies since) and its own content, and its rollback undoes only its own steps.
- Whether a caller is held is judged on each call, not when its point opened, so a settings change that holds it applies to the point it has open.
- A step's caller stays known for as long as the undo buffer holds the step. A point begun on an empty history still finds a reset that took its steps (`UNDO_HISTORY_CLEARED`).
- Scripts (`run_script`) run one at a time across callers, so one script's steps never stand in the way of another's rollback, and a failed script is offered for deletion only the assets its own run made.

</details>

### Files a caller places on disk

A file a caller places on disk (a report, a screenshot, a thumbnail, an environment snapshot, a heightmap, an exported object, capture passes) is resolved by `McpResolveProjectFilePath`: inside the project, no device name, no link on the way.

The write itself goes through `McpWriteProjectFile`, which refuses a file reached through a link, so a link made between the check and the write cannot carry it outside the project.

- **Refused before anything is moved:** a file the editor's user may not write (read-only, such as one source control has not checked out), and on Linux and Mac one in a folder that takes no new entries, as the new bytes are made beside it. A file that is not the one a call expects stays as it is.
- **Whole on Linux and Mac:** a write the editor does not finish is put right on the next write in that folder or when the editor starts (`.mcp-op-*` folders beside the file and `Saved/EngineWire/FileOps`, whose entry stays while the folder is not found), and a file another program puts there meanwhile is kept.
- **In place instead:** a file with a second name (a hard link) or owned by another user, and every file on Windows, so a stop can leave part of the new bytes there.
- **Without folder locks,** which some file systems lack, `.mcp-op-*` folders a stop left are named in the log and left as they are.

A file an engine exporter opens itself is checked before the engine writes it: `export_mesh`'s is resolved the same way, and Movie Render Queue output must lie under the project's `Saved` folder, with no `..` segment and no link on the way (`McpSequencePathSecurity::ValidateLocalPath`).

## Scoped tokens and quota

The token the plugin makes for your project carries every scope, `Admin` included. A scoped token carries less. To make one, open **Project Settings > Plugins > EngineWire > Advanced > Safety** and add an entry to **Scoped Capability Tokens** (`FMcpScopedCapabilityToken` in `Public/McpCapabilityScopes.h`, `EngineWireSettings.h#ScopedCapabilityTokens`):

| Field | What goes in |
| --- | --- |
| **Profile** | A name for it, such as `level-artist`. The caller is then known as `scoped:level-artist` |
| **Token** | A long random secret of your own. The client sends it where it would send the project's token |
| **Scopes** | Any of `Read`, `Write` and `Destructive`, **never `Admin`** |
| **Allowed Path Prefixes** | The folders it is [held to](#a-caller-held-to-folders), such as `/Game/TeamA`, which does not admit `/Game/TeamAB`. Empty: no limit |
| **Allowed Projects** | The projects it works in, by name. Empty: no limit |
| **Max Requests Per Minute**, **Max Tool Calls Per Minute** | Its quotas. 0: no limit. A minute runs from the first call that is counted, and reconnecting does not start a new one |

- An entry without a profile or a token, one that lists `Admin`, or one that repeats a profile or token is ignored, with a warning in the log that never shows the token.
- A scoped token colliding with the legacy token (the project's own) **wins**, because it is narrower.
- The secret never appears in a log line, receipt, authority descriptor, principal identity, or evidence file.

## Refusal codes

The pre-queue gate (`Private/Core/Security/McpPrequeueGate.cpp`) checks these rules in order. The same error code can occur at different stages: the gate checks whether a caller can run the operation before asking for consent, then checks individual paths after consent.

| Code | Meaning | Send it again? |
| --- | --- | --- |
| `SCOPE_NOT_GRANTED` | the principal does not hold the required scope | no |
| `PATH_NOT_PERMITTED` (caller restriction) | a path-restricted caller asked for an operation that cannot be confined to its folders. `CheckHeldCallers` refuses it before asking for consent | no |
| `CONSENT_REQUIRED` | the action or a supplied parameter requires consent and neither a matching grant nor an applicable consent window covers it | with the grant `describe` returns |
| `PROJECT_NOT_PERMITTED` | the request targeted a project outside the token's allowed set | no |
| `PATH_NOT_PERMITTED` | a target path fell outside the permitted prefixes, or coverage could not be proven | no |
| `COMMAND_BLOCKED` | a console command matched the block policy | no |
| `LEASE_HELD` | a write names a folder, asset or actor another caller holds a lease on (`system_control lease`) | yes, once the lease is gone |
| `CONSENT_REUSED`, `CONSENT_NOT_ISSUED` | the grant's single-use nonce was spent already, or was not minted for this capability (by describe or the 2026-07-28 consent ask) | with a fresh grant from `describe` |
| `QUOTA_EXCEEDED` | the principal's per-minute request or tool-call quota was exhausted | yes, once the window rolls |
| `AUTOMATION_QUEUE_FULL` | too many calls are still open in the editor; this one was not started | yes, once some have answered |

Elsewhere:

| Code | Refused by |
| --- | --- |
| `REAUTHENTICATION_REQUIRED` | the queue, as a call that waited for Play to end (`options.afterPlay`) starts: the access settings changed since it came in (`McpPrequeueGate::StillAllowed`, which asks for leases again too) |
| `REPEATED_FAILURE` | native execute, before the gate: the same call, by capability and params, failed three times in a row with the same message, each within a minute of the one before (`MCP/Execute/Request/McpNativeGatewayLoopGuard.cpp`) |
| `PATH_NOT_PERMITTED` | also the game-thread value stage and the write barrier described under [Path gating](#path-gating) |
| `REMOTE_NOT_PERMITTED` | the handler of a call that runs code (Python, a build or packaging, a C++ class edit, the console's `LiveCoding` and `Module` commands), when it came from an app signed in through remote access |

Console commands are filtered by the native policy generated from `src/utils/commands/console-command-policy-rules.ts` (`npm run headers:generate` writes `McpConsolePolicy.generated.h`); the plugin enforces it.

## Execute idempotency

A principal-scoped ledger in the plugin, `Private/Foundation/McpIdempotencyLedger.{h,cpp}` (4096 entries, default TTL 24 hours). Its properties are load-bearing, not incidental:

- **The raw idempotency key is never the map's key.** The slot is `SHA-256(principal ‖ capabilityId ‖ key)`, so the key reaches no log line and no ledger or evidence file. The caller's own receipt echoes it as `idempotencyId`, and the receipt ledger keeps that receipt as a digest only.
- **A failure is never cached.** `abandon` deletes the entry so the key stays retryable, and a refusal, which never reaches `begin`, can never be replayed as a success.
- **Eviction removes only COMPLETED entries** (`EvictCompletedOverCap`). Evicting an in-flight entry would admit a concurrent duplicate as a second real mutation, which is the exact thing the ledger exists to prevent.
- **A key replayed with a different request fingerprint** is a `conflict` that discloses no prior receipt.

## The receipt ledger

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/readme/receipts-dark.avif">
    <img src="../Public/readme/receipts.webp" alt="A tree whose leaves are paper receipts, a few of them red. One has fallen and can be read: control_actor.spawn, ok, changes KeyLight, undoable, 3 of 3 expectations hold, ledger entry 1042, and the root of the tree." width="100%">
  </picture>
</p>

Each project keeps a log of what its editor was asked to do, one line for each call, in `<Project>/Saved/EngineWire/Ledger/receipts.log`. Every editor of the project appends to the same file, in turn (`Private/MCP/Ledger/McpReceiptLedger.{h,cpp}`).

| Status | Which calls |
| --- | --- |
| `ok`, `error` | every `execute` on native `/mcp` that reached its handler |
| `refused` | every one the pre-queue gate refused, or that the editor's state did not allow (an edit while Play runs) |

Not in it: `search`, `describe` and `configure`; what `manage_tools` answers without the editor; a call that did not pass its contract; a next page its scope check refused; and calls over the WebSocket listener. A receipt that cannot be written fails nothing and undoes nothing: that call's result comes without its ledger block.

**An entry holds no parameter value.** It names the time, the caller's principal, the capability, tool, action and effect, the status and error code, and the names of the parameters sent. The parameters themselves and the receipt are there as BLAKE3 digests. The digest of the parameters starts with a random nonce that only the caller is given, so a reader of the log cannot find out even a yes or a no by trying both.

**A result says where its entry is.** `_meta["dev.enginewire/ledger"]` carries `index`, `size`, `root` and `paramsNonce`. It is there for the client to keep; the text a model reads leaves it out.

**A change shows.** Each line starts with the hash of its own bytes. The hashes are the leaves of a Merkle tree, joined two by two into one root as Certificate Transparency does it (RFC 6962, RFC 9162), with BLAKE3 for the hash. An edited, dropped or reordered line changes every later root, and `head.json` beside the log keeps the last size and root, so a tail that was cut off shows as well.

> [!TIP]
> **Keep a root somewhere else.** Whoever can write to the project folder can rewrite both files into a new history that agrees with itself. Only a root held outside that folder shows it. One `ledger` block from any earlier result is enough: it stands for everything before it.

| `system_control` action | What it does |
| --- | --- |
| `read_ledger` | Entries, newest first, by capability, principal or status |
| `verify_ledger` | Reads the log again and judges every line. With `anchorSize` and `anchorRoot` from a block you kept, it proves that nothing up to there has changed |
| `prove_ledger` | The proof that one entry is in the log (`index`), or that the log only grew from a size it once had (`fromSize`), to check without reading the log |

## Native execute stage order

The native validation stage order is normative (`Private/MCP/Execute/McpNativeGatewayValidation.h`):

| | Stage | Refuses with |
| :-: | --- | --- |
| 1 | Resolve request form and alias, find the record and check `options` | `UNKNOWN_CAPABILITY`, `FORM_CONFLICT`, `INVALID_OPTIONS`, ... |
| 2 | Read-only tool: `unreal_look` runs reads only | `READ_ONLY_TOOL` |
| 3 | Registry lookup | `UNKNOWN_TOOL` |
| 4 | Dynamic enabled state | `TOOL_DISABLED` |
| 5 | Folded-name pins, missing selector inference, declared defaults and supported vector conversions | `INVALID_PARAMETER_VALUE` for a conflicting pin |
| 6 | The record's input schema and the selected member's own required fields and alternatives | `UNDECLARED_PARAMETER`, `MISSING_REQUIRED_PARAMETER`, `INVALID_PARAMETER_TYPE`, `OUT_OF_RANGE`, ... |
| 7 | [String lengths](#string-lengths) | a schema refusal, as stage 6 |
| 8 | Availability: an integration switched off, a compiled feature this build left out or an engine role nothing plays on this engine; then the editor state a change needs (Live Coding compiling, Play running, a world it needs) | `SWITCHED_OFF`, `FEATURE_UNAVAILABLE`, `LIVE_CODING_ACTIVE`, `EDITOR_STATE_MISMATCH` |
| 9 | A pinned `options.expectedCatalogRevision` | malformed: `INVALID_OPTIONS`; one the live catalog has moved past: `STALE_STATE` |

Then the loop guard (`REPEATED_FAILURE`) and the pre-queue gate ([Refusal codes](#refusal-codes)).

**Nothing reaches the subsystem queue until every stage passes.**

Under an idempotency key the editor-state refusal of stage 8 is held until the key's earlier call has been looked up (a finished one is replayed whatever the editor is doing now), so stage 9 can answer first.

### String lengths

Every string and object key the call sends, inside free-form (reflection-boundary) objects too, is at most its schema's `maxLength`, or 959 characters where none applies: the 1023 an `FName` holds, less room for the prefixes and suffixes handlers and the engine add to a name (an `FName` past 1023 asserts in the engine and closes the editor) (`Private/MCP/Execute/Request/McpNativeGatewayStringLimits.h`). A parameter that carries code or prose declares a larger `maxLength`; one that declares none is held to the default. Replies are not held to it.

### On the way out

`McpProjectCanonicalOutput` keeps the capability's declared output properties and, where the schema has a `details` object, folds the handler's other fields into it, so an undeclared field alone never breaks the closed output schema. The result is still validated (a required field missing, a wrong type): a violation returns an error receipt that preserves the raw handler payload as structured detail rather than discarding what Unreal reported.

## Editor safety

Editor API work enters through the subsystem queue and runs on the game thread; unsafe save/GC/async-load states are deferred (`ProcessPendingAutomationRequests()`, 16 requests per tick).

Hazardous operations go through the wrappers in `Private/Safety/` (`McpSafeAssetSave`, `McpSafeLevelSave`, `McpSafeLoadMap`). Direct `UPackage::SavePackage()` calls are forbidden and a source-contract test fails the build if one appears.

## Dependency advisory posture

| Audit in CI | Covers | A finding |
| --- | --- | --- |
| `npm audit --omit=dev --audit-level=moderate` | the production dependency tree | fails the build |
| `npm audit --audit-level=moderate` | the full tree, dev dependencies included | is reported, never gated (`continue-on-error`): that tooling is not installed by a consumer of this package |

The first gate, not this page, is the current answer to "does an advisory reach shipped code". Its verdict changes whenever the advisory database does, which is why no count is written down here. Both live in the `dependency-audit` job rather than inside `lint`, so an advisory published upstream cannot take the deterministic gates red with it.

The stdio proxy uses Node's built-in `http` module. The package has no runtime dependencies. Removing `@modelcontextprotocol/sdk` also removed the former production dependency on `@hono/node-server` affected by `GHSA-frvp-7c67-39w9`.

## Known security posture gaps

Gaps are carried openly rather than closed when closing one requires a decision this project is not authorized to take alone. Remediated advisories are recorded below rather than deleted, so the remediation stays on the record.

### Advisory GHSA-x982-3jx2-x6q3 — loopback WS → Admin → `execute_python` / `console_command` RCE (patched in 0.6.0-beta-a; 0.5.30 and earlier are affected)

A local process with access to the loopback WebSocket bridge could invoke `execute_python` or `console_command` without presenting a capability token. Because loopback is the default binding and no token was required by default, any user on the same machine could reach the bridge and escalate to arbitrary Python execution or console command invocation inside the editor process.

**Fix (0.6.0-beta-a and every release since):** `bRequireCapabilityToken` is **on by default**.

- A 32-byte random token (64 lowercase hex chars) is auto-generated by the plugin on first use and persisted at `<ProjectRoot>/Saved/MCP/capability-token`. Unless `MCP_AUTOMATION_CAPABILITY_TOKEN` is set, the stdio proxy reads the file for each upstream request via `UE_PROJECT_PATH`.
- A manually configured `CapabilityToken` in Project Settings wins over the generated file.
- Existing projects that never touched the setting are automatically protected; projects that explicitly disabled `Require Capability Token` retain the opt-out (and the documented risk).

**Token rotation:** for a generated token, close the editor, delete `<Project>/Saved/MCP/capability-token` and restart with token authentication enabled. For a manually configured token, replace it in Project Settings and update your clients. Clearing the setting alone falls back to any existing file; it does not rotate that file.

**Who picks a rotated token up, and when:** the native `/mcp` transport resolves the token on every request, so it picks up a rotated file mid-session. The WebSocket bridge resolves it at every `bridge_hello`, and a socket authenticated under the previous token is refused `REAUTHENTICATION_REQUIRED` until it says hello again with the new one (fail closed).

**Who can read the file:** the token file is created with the editor's default file permissions and is readable by the editor's operating-system user, which matches the trusted boundary documented in the plugin README (a process already able to mutate that user's project files is outside the transport's remote-client threat model). Tighten directory ACLs if `Saved/` sits on a shared location.

**What stayed the same:** constant-time comparison (`McpConstantTimeTokenEquals`), fail-closed LAN posture (native `/mcp` never binds non-loopback; the WebSocket bridge only with token auth and TLS), loopback-first binding, and a browser `Origin` the endpoint does not allow is refused. `bEnableNativeMCP` is on by default, because the npm package is now only a stdio proxy in front of `/mcp`. The token value is never logged, never appears in health or telemetry bodies, and is never emitted in a receipt.

### The authorization stack is tested in an editor, not in hosted CI

The gate's predicates are pure (`Private/Foundation/McpCapabilityAuthorization.h`), and in-editor automation tests drive the composed stack as requests do:

- `EngineWire.Core.Security.*`: consent nonces, consent windows, the principal kept per request
- `EngineWire.PathGate.*`, a caller held to paths: values, name resolvers, the write barrier and when it settles, replies and their counts, the open level and Play, the undo history and restore points, the log

Those need a running editor (`npm run native:check`, or the Session Frontend), so hosted CI runs none of them; what it runs are the source contracts in `tests/unit/plugin/`, which fail when a piece stops being wired, not when its behaviour changes.
