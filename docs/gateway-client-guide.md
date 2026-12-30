<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/gateway-dark.avif">
    <img src="../Public/docs/gateway.webp" alt="The words ONE DOOR stand as a city wall. The wall has a single gate, red, with its doors open, and one red wire runs in through it. Behind the wall rises a city of hundreds of towers, one for each capability." width="100%">
  </picture>
</p>

# Gateway client guide — one tool, four operations

How a client configures this server, discovers a capability, and executes it.

| You want to | Read |
| --- | --- |
| connect a client | [Client configuration](#client-configuration) |
| find the right capability | [Discovery is progressive](#discovery-is-progressive-never-a-schema-dump) |
| run it | [The two execute request forms](#the-two-execute-request-forms) |
| say what must hold, trim the reply, page it, undo it | [Execute options](#execute-options) |
| get past a consent refusal | [Consent grants](#consent-grants) |
| understand a refusal | [Execute error codes](#execute-error-codes) |

> [!NOTE]
> Every claim below names the file that implements it. If you cannot find the behavior at the cited path, treat this document as wrong and fix it.

## The public surface is one tool

The plugin lists **one** MCP tool for local clients, `unreal`, at `/mcp`. The npm package is a stdio proxy to that same endpoint. Enabling or disabling actions does not change this listing.

| Operation | Purpose | Implementation (`plugins/.../Private/MCP/`) |
| --- | --- | --- |
| `search` | Find capabilities by query and filters | `Gateway/McpNativeGatewaySearch.cpp` |
| `describe` | Drill one level into a contract | `Gateway/McpNativeGatewayDescribe*.cpp` |
| `execute` | Run one validated action | `Transport/Methods/McpNativeTransportGatewayExecute.cpp` |
| `configure` | Run a `manage_tools` action, such as listing tool groups or checking a task. Use `execute` for actions that require a consent grant | `Transport/Methods/McpNativeTransportGateway.cpp` |

- **Remote access** also lists `unreal_look`, annotated `readOnlyHint`. It searches and describes the same catalog as `unreal`, but executes only actions classified as `read`. It refuses `configure` and attempts to execute `write` or `destructive` actions with `READ_ONLY_TOOL`. [Scope and consent checks still apply](remote-access.md).
- **The 23 canonical parent tools are an internal routing boundary.** `execute` runs `{ action, ...params }` on the record's parent tool (`Private/MCP/Transport/Methods/McpNativeTransportGatewayExecute.cpp`). They are not a client-visible listing and there is no legacy multi-tool listing to restore.
- **Built-in capabilities:** the [generated reference](action-reference.generated.md) lists each public pair, effect, base scope and consent mode, plus parameters that raise either requirement. Regenerate with `npm run generate` and verify with `npm run registry:check`.

## What a model reads before its first call

Wrong calls mostly come from guessed names, so the guidance a client sees before it calls anything is treated as part of the contract.

**What the server sends:**

- **Tool description.** `McpNativeGatewayDefinition.cpp` names the editor's areas, then states the search -> describe -> execute order, the copy-the-`nextCall` rule and the `params` rules, beside the input schema.
- **`instructions` at `initialize`.** The plugin reads `Resources/MCP/server-info.json` and inserts the project's **Notes for your AI** (`NativeMCPInstructions` in the settings) after the area list and before the rules. The proxy adds one line to the cached instructions. On a cold start it waits up to three seconds for the editor's instructions, then uses its own note if none are available.
- **Client length limits.** Some clients truncate text without warning. The [opening-text checks](../tests/unit/plugin/opening_text_contracts.test.ts) keep the tool description and the built-in instructions (including the proxy line) within 2,048 characters each. A project's own instructions can push the final rules past that limit.
- **Where to find a next step.** Search rows, a capability's describe and guided errors include an executable `nextCall`, and a browse listing carries one on each row. An empty search page says how to rephrase and points at `describe {}`. A `{ tool }` summary points at a filtered `search` via `browse` and at its first action via `drillDown`. A one-parameter describe carries none.

**How a capability gets its words:**

- **Search vocabulary lives on the records.** `discovery.topics` is the highest-weighted free-text ranking field, so a capability declares the phrases a caller types (`topics: ['spawn actor', 'place actor']` on a builder spec, or `withTopics()` from `records/utility/utility-record-builders.ts` for the positional builders). `tests/eval/plain-probe.data.ts` lists the plain-language phrasings that must rank the intended capability first.
- **A verb the action name does not carry is a declared alias.** `topics` alone cannot outrank a record whose action name IS the verb (`asset.move` beats every "move actor" phrasing), so such a record declares an alias id (`aliases: ['control_actor.move_actor']`). Search counts a record's own aliases as its names (`Private/MCP/Gateway/McpNativeGatewaySearchMatch.cpp`), and the alias resolves on `describe` and `execute` exactly like the canonical id, so a model that guesses it lands on the right capability. Question words are function words, so "how do i spawn an actor" ranks like "spawn actor".
- **A name callers keep inventing becomes an alias.** `scripts/mine-invented-names.mjs` reads Claude Code transcripts, pairs each `UNKNOWN_ACTION` / `UNKNOWN_CAPABILITY` name with the call that then worked, and proposes the ones two or more sessions agree on (`system_control.restart_editor` for `control_editor.restart_editor`). A person approves the list; the plain-request probes check that none moves a first hit. A name for one variant of a family is an `aliasMembers` entry that pins its selector value (`connect_nodes` for `edit_graph`'s `connect_pins`).

## Client configuration

| | [Native MCP](#native-mcp-streamable-httpsse-no-nodejs) | [stdio proxy](#stdio-proxy-nodejs) |
| --- | --- | --- |
| Needs Node.js | no | yes |
| Finds the port | you write it in the config | reads it from the project |
| Finds the token | you write it in the config | reads it from the project |
| While the editor is down | there is nothing to connect to | tool calls answer `NOT_CONNECTED`; the proxy stays connected to the client |

### Native MCP (Streamable HTTP/SSE, no Node.js)

The plugin serves MCP directly, on by default (**Enable Native MCP Server**). `GET /mcp` opens SSE, `POST /mcp` carries JSON-RPC, `DELETE /mcp` tears down a session. Every request carries the project's capability token (`Saved/MCP/capability-token`) in `X-MCP-Capability-Token`:

```json
{
  "mcpServers": {
    "unreal-engine": {
      "type": "http",
      "url": "http://127.0.0.1:3000/mcp",
      "headers": { "X-MCP-Capability-Token": "<token>" }
    }
  }
}
```

Default port `3000` (**Native MCP Port**, or the editor's `MCP_NATIVE_PORT`; `0` gives the project a port of its own), written to `Saved/MCP/endpoint.json` once it listens.

### stdio proxy (Node.js)

`node dist/cli.js` (or `npx unreal-engine-mcp-server`) speaks MCP over stdio and relays to the same `/mcp` (`src/proxy/native-proxy.ts`):

```json
{
  "mcpServers": {
    "unreal-engine": {
      "command": "node",
      "args": ["path/to/Unreal_mcp/dist/cli.js"],
      "env": { "UE_PROJECT_PATH": "C:/Path/To/YourProject" }
    }
  }
}
```

**Preview a client entry.** Run `npx unreal-engine-mcp-server@beta init claude --project C:/Path/To/YourProject` from the folder where you want the configuration. `--project` sets `UE_PROJECT_PATH` in the entry; it does **not** select where to save it. The preview can include other servers' settings, so do not post it unredacted.

| `init` target | File relative to the current folder, except Codex |
| --- | --- |
| `claude` (Claude Code, not Claude Desktop) | `.mcp.json` |
| `cursor` | `.cursor/mcp.json` |
| `vscode` | `.vscode/mcp.json` under `servers` |
| `gemini` | `.gemini/settings.json` |
| `codex` | `.codex/config.toml` in your home folder |

`--write` saves the entry. In plain JSON it replaces an existing `unreal-engine` entry, keeping the other servers. For Codex it appends a section only if there is no conflicting entry. The launcher uses the untagged npm package even if you ran `init` with `@beta`. For **Claude Desktop**, edit `claude_desktop_config.json` instead.

- **While the editor is down**, tool calls answer `NOT_CONNECTED`. The proxy keeps the stdio connection and opens a new upstream session when the editor is available again.
- **The token** comes from `MCP_AUTOMATION_CAPABILITY_TOKEN` when set, else from the token file under `UE_PROJECT_PATH`.
- **The address** comes from `UNREAL_MCP_URL` first, then the project's `Saved/MCP/endpoint.json`. The proxy defaults to port `3000` if the project path is unset or the file is missing, unreadable or malformed. A valid file identifying a stopped editor gives `NOT_CONNECTED` instead of a fallback connection.
- **Token refused:** when the editor rejects authentication during initialization, the proxy reports `TOKEN_REFUSED`, the token source (environment, file or none) and what to check, not the token itself.

### From another machine

The plugin binds loopback only. The native transport never binds anything else (it has no TLS): reach it from another machine through an SSH tunnel or a TLS proxy to loopback. The WebSocket bridge, off unless **Always Listen** is on, binds a LAN host only with `bAllowNonLoopback`, `bRequireCapabilityToken` and `bEnableTls`. Cloud AI apps come in through remote access ([`remote-access.md`](remote-access.md)). See [`security-and-receipts.md`](security-and-receipts.md).

### Which engine you can actually run this against

The plugin targets UE 5.0 to 5.9. The 2026-11-22 matrix covers **5.0 to 5.8**, one Linux editor build and automation run per minor; a run of 2026-12-27 covers **5.8 and 5.9 on Windows**. Neither certifies this checkout, macOS or packaged games.

Read the per-engine table and its limits in [`performance-and-evidence.md`](performance-and-evidence.md#engine-support-and-certification) before you pick an engine.

## Protocol version negotiation

The native `/mcp` transport supports exactly three versions at `initialize` (`McpSupportedProtocolVersions` in `plugins/.../Private/MCP/Transport/McpNativeTransportPrivate.h`), and the proxy negotiates the same three:

- `2025-11-25` (latest)
- `2025-06-18`
- `2025-03-26`

A client asking for another version, such as the legacy `2024-11-05`, is answered with `2025-11-25`, as the spec says; it may then disconnect. `2026-07-28` requests carry their own version and need no `initialize` or session.

Full negotiation and header-guard behavior: [`protocol.md`](protocol.md).

## Discovery is progressive, never a schema dump

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/readme/one-tool-dark.avif">
    <img src="../Public/readme/one-tool.webp" alt="Three words along one red wire. SEARCH is filled with hundreds of capability names, and a magnifier has found one, spawn. DESCRIBE is only its outline, measured, with the parameter names classPath, actorName, meshPath, location, rotation, scale, folder and tags. EXECUTE stands as buildings, and a light named KeyLight shines on it." width="100%">
  </picture>
</p>

`describe` drills exactly one level per call (`Private/MCP/Gateway/McpNativeGatewayDescribe*.cpp`):

| Call | Returns |
| --- | --- |
| `describe {}` | the 12 intent families, then the domain list |
| `describe { intent }` | the capabilities of that intent family, with a count per domain |
| `describe { domain }` | that domain's families |
| `describe { domain?, family }` | the capabilities in the family |
| `describe { capability }` | one exact contract; a long family's index of members ([below](#a-long-family-answers-as-an-index)) |
| `describe { capability, param }` | one parameter's schema, plus a fresh `consentGrant` when the capability or that parameter requires consent |
| `describe { tool }` | parent summary + action list (every name unless `limit` is sent, no `inputSchema` body) + a `browse` call: `search` filtered to that tool, whose rows carry per-action summaries |
| `describe { tool, action }` | the exact contract of the capability that pair resolves to |
| `describe { tool, action, param }` | one parameter's full schema, plus `consentGrant` as above |

- **Pages.** Search defaults to 12 rows and clamps `limit` to 1–25. Describe accepts `limit` from 1 to 50. Without it, a browse page lists up to 50 domains, families or capabilities, and a tool summary lists all matching action names. Use `offset` for listings and `nextCursor` for search.
- **`maxBytes`** budgets the sum of the rendered search rows in characters, not the UTF-8 size of the entire reply. The default is 24,576. The gateway can drop the first row's signature and ready call to fit it. If no row fits, `budgetExceeded` is true and there is no `nextCursor`: raise the budget. On describe it is the [family contract threshold](#a-long-family-answers-as-an-index).
- **`perActionSchemas: false`** marks the `{ tool }` summary, which lists action names without their schemas; no other answer carries the field.
- **A pair is a capability.** `describe { tool, action }` resolves the legacy pair to its canonical record (`McpNativeGatewayDescribe.cpp`) and returns that action's exact contract: `inputSchema` lists only the parameters the action declares, never the parent tool's union. Only the `{ tool }` summary is still a legacy view, which is why it also carries `browse`.
- **Examples show the call shape.** Use an example's `input` as `params`, substituting actor names, assets and paths from your project. The gateway removes the recorded `action`, adds the selector for a family member and combines duplicate calls. An example is not a guarantee that the required content, plugins or permissions are present.

### One member of a family

When the pair is one member of a [folded family](#folded-families) (`manage_gas` + `set_effect_stacking`, which `configure_gameplay_effect` took in as `setting: stacking`), the contract is that member's alone (`Describe/McpNativeGatewayDescribeMember.cpp`). It holds:

- **Parameters:** those every member reads and its own, each in the member's own words where members share a name but not a meaning (`routing.dispatchBy.describedBy`; a family's describe lists those words per member as the parameter's `describedBy`, members that say the same in one entry).
- **What it requires**, marked `required` (the selector too, where leaving it out would run the family's default member), the selector's one value, and a `requiredOneOf` of only what it reads.
- **The outputs it answers with** (`routing.dispatchBy.outputsBy`: what its record declares and what its own examples show; a reply is laid out by the family's outputs, so a list shortened to one member is not marked closed).
- **Its own examples**, as the call `nextCall` sends (the member pinned, no `action`, one per call, the one its record wrote first; never another member's), its when-to-use lines, and the selector pinned in `nextCall.params`.

`member` names the selector and the value, the other members (`otherMembers`: each by the action a describe of it takes), how many parameters were left out, and `wholeFamily`: the describe of the family.

<details>
<summary><b>When a search row already points at one member</b></summary>

A family's search row carries the member's describe as its `nextCall` when the request names one member (`Search/McpSearchMember.cpp`). It names one when it holds every word of that member's action past its verb that the family's own name does not, at least one word that is the member's own, and more than its verb alone:

| The request | Names |
| --- | --- |
| `remove component` | `remove_component` |
| `add` | nothing |
| `script` | not `add_construction_script` |
| `move a vertex` | not `append_vertex`: a word two members hold names one of them only with its verb |
| `find by tag` | `find_by_tag`: an action's function words are not asked for |
| `extrude`, but not `create` | a one-word action is named by its word unless half the catalog holds it |
| `close a floating editor window` | not `restore_editor_window`: no member is named when the request asks for a sibling by that sibling's own first word |

Two members that hold the same words name none.

</details>

### A long family answers as an index

When the compact contract of a multi-member family exceeds `maxBytes` (default 12,000 characters), `describe` normally returns an index (`Describe/McpNativeGatewayDescribeFamily.cpp`), `scope: "family"`:

- `parameters` holds what every member takes.
- Each `members` row gives the selector `value` and a `nextCall` describing that member. It can also include `about`, `required` and `params` (names of the member-specific parameters).
- The reply has no `nextCall` of its own: which member is the caller's to choose.
- `wholeFamily` is the describe, with the `maxBytes` it takes, that answers everything at once.

A family named after one of its members (`control_actor.get_transform`) answers that member's contract, with those rows as `member.otherMembers`.

### A limit of your own

A `describe` that carries `maxBytes` comes near it (`Describe/McpNativeGatewayDescribeFit.cpp`). A longer contract loses, in this order and only until it fits: the advice, the costs and where it is filed, the types of its output (`outputs` keeps the names), all but one example, what the other members take, and the ends of its longer texts. `leftOut` names what went. Every parameter keeps its name, type and requirement, and the consent grant and `nextCall` stay.

### Intent families: 12 verbs first

Every capability carries one of 12 intent families as `intent`, so a caller can choose among 12 verbs before choosing among the actions:

| Family | What a request of it wants |
| --- | --- |
| `world.query` | Read the level, its actors, components and properties, the editor view, logs and profiles: what is there now |
| `world.compile` | Build and change the level: spawn, place and arrange actors, landscapes, foliage, water, splines, PCG, sublevels and streaming |
| `asset.compile` | Create, import, organize and edit assets in the content browser: meshes, textures, data tables, enums, structs, USD |
| `rig.compile` | Skeletons, skinning, sockets, animation assets, animation Blueprints, Control Rig, retargeting, characters and MetaHumans |
| `sim.compile` | Physics simulation: ragdolls, physics assets and materials, vehicles, cloth, forces and settling |
| `render.compile` | How things look: materials, Niagara effects, sequences and cinematics, render and display settings, frame budgets |
| `audio.compile` | Sounds, sound cues, MetaSounds, attenuation, mixes and acoustics |
| `logic.compile` | Game logic: Blueprints and their graphs, widgets and UI, AI, abilities, combat, inventory, interaction, networking, input, C++ classes, builds and packaging |
| `verify.prove` | Prove a result holds: audits, verifiers, lint, playtests and Play-in-Editor runs, each answering pass or what fails and how to fix it |
| `patch.apply` | Apply a change in one checked call: `run_script`, saved recipes, a property write answered as a diff, console commands, reflected calls |
| `job.poll` | Long operations running as tasks: their status, their result, and cancelling them |
| `session.commit` | Commit and manage the session: save, undo, snapshots, source control, project settings, plugins, budgets and which tools are on |

They are declared in `Private/MCP/Gateway/Search/McpSearchIntentFamilies.cpp` and derived from what each record does by `src/tools/catalog/capabilities/records/intents.ts` (a read that audits, verifies or proves is `verify.prove` under any parent tool).

- `search` takes `intent` as a filter, and the first page of an unfiltered query carries `intents`: each family its ranking reached, in the order of its best row, as `{ intent, count, best }`. The same query with that `intent` pages through the family.
- `describe {}` lists the 12 with what each covers and how many capabilities it holds; `describe { intent }` lists that family's capabilities.

### Ranking reads words and meaning

Search ranks by the words a request shares with each record (BM25 and the match rules) and by what it means. Up to three readers look at a request:

| Reader | When | What it adds |
| --- | --- | --- |
| **The words** | always | BM25 and the match rules |
| **A small sentence encoder** shipped with the plugin (bge-small-en-v1.5, int8, `plugins/EngineWire/Resources/Search/`) | once the records are encoded | Every record is encoded once, the request at search time, and their cosine and rank are features of the same learned reranker (`Private/MCP/Gateway/Search/McpSearchRerank.cpp`). A request of five words or more, one that describes what it wants rather than naming it, takes the reranker's own weights for such requests, which lean more on the encoder's cosine and less on the match rules |
| **A small cross-encoder** (ms-marco-MiniLM-L-6-v2 tuned for this catalogue, int8, in the same folder) | for a request of three words or more whose hybrid ranking is unsure of its first record | It reads the request beside each of the hybrid ranking's first ten records and its score is fused with theirs, which tells apart records that share the request's words but not what it asks for |

The records are encoded on a background thread when the MCP server starts (a minute or two on first start) and cached under `Saved/EngineWire/Search`, keyed by the encoder and each record's text; until they are ready, search ranks by words alone. Each search reply says which in `ranking` (`hybrid` or `lexical`, with `rankingDetail` saying why when the encoder failed to load).

### Planners: the engine behind a step

Some capabilities are engines that plan a whole job and then apply it through the effect of lower-level steps: `compile_interior` solves a room's layout and spawns and moves every piece, `arrange_by_relations` moves actors until stated relations hold. Each declares the steps it composes (`composes` in describe, from `src/tools/catalog/capabilities/records/composes.ts`).

- A request phrased as the step a caller would take by hand ("set actor transform") gets that step's row with `planners`: every engine that composes it, each with what it does (only past twelve would the rest be ids under `morePlanners`). An engine already listed above the row is left out.
- `describe` of a step lists all its planners.
- **When the request is the whole job, describe and execute the planner instead.**

### A clear first hit can skip describe

A first-page hit can include `signature` and `executeCall` when the parent is enabled, the engine checks pass and the record's **base** consent is `none`. The query must be nonempty, the top score positive and the runner-up, if any, at most 30% of that score for `lexical` or 3% for `hybrid`. The pair is omitted if it does not fit or the hit is flagged as unclear. A parameter can still [require consent](#consent-grants).

- `signature` lists required parameters and an `example`. It can also include `oneOf`, a family's `selector` (`name`, `values`, optional `default`) and requirements per variant (`variantRequired`).
- `executeCall` is the execute call describe would hand over. Fill `params` from the signature and send it, or describe first for the full contract.
- When the request names one member of a family, the signature is that member's: `selector.values` holds its one value, what it requires is in `required`, `example` is its own, and `executeCall.params` carries the selector.

`tests/eval/confident-hit.test.ts` holds the word ranking's rule to 95% precision, and the `EngineWire.Gateway.SearchHeldOut` automation test the hybrid one's.

### When nothing clearly matches

For an unfiltered query of one to eight words, `McpSearchUnclear` checks the first hit's weighted word coverage and, when available, the cross-encoder score. It skips cursor pages, later offsets, pages with a matching saved recipe and results where no row fits `maxBytes`. A search with no matches has its own advice.

When it does not clearly answer the request:

- The reply opens with `noClearMatch`: the rows are only the nearest, take one if its summary does the job, and what to try when none does (other words, a property read or write, a function call, Blueprint code, Python last).
- The first row carries no `executeCall`.
- The search is kept with its first rows in the project's capability gap log, beside the Python runs. `system_control list_capability_gaps` lists them under `searches`, most asked first: what callers look for and do not find.

`noClearMatch` is not proof that the capability is missing. On 2026-12-23, the UE 5.8.3 run recorded in `McpSearchHeldOutTests.cpp` flagged 9 of 788 correct hits and detected 37 of 60 unsupported requests. Those figures describe that run, not every catalog or query.

### A typo is read as the word it was meant to be

Search uses the first 512 characters of the query and splits CamelCase before checking spelling. It considers an unknown ASCII word for correction only when it is absent from the catalog's action names, aliases, topics, families, domains, parent names and summaries. Summaries can prevent a correction but cannot supply a replacement. `corrected` lists replacements such as `[{ from: "spwan", to: "spawn" }]`.

A swap of adjacent letters, a missing or extra letter, or a slip onto a neighbouring QWERTY key costs one edit. Other substitutions cost two. Among equally close matches, the word that appears in more records wins, then case-sensitive lexical order. A word with no match inside its budget stays unchanged.

| A word of | Takes |
| --- | --- |
| 4 letters | only a swap ("lsit") |
| 5 to 7 letters | one edit |
| 8 letters or more | two edits |
| fewer letters, or with digits, or a function word | none |

`EngineWire.Gateway.SearchTypos` checks examples such as `spwan actor` → `spawn actor` and that `carve valleys` stays unchanged. A correction is a spelling suggestion, not a guarantee that the first result is right.

### Folded families

About a third of the records are **families**, and they hold most of the callable `{tool, action}` pairs: one record advertising one action whose selector parameter (`kind`, `edit`, `setting`, `info`, ...) picks the operation, so `manage_asset.create_texture { kind: "noise" }` is what the catalog used to call `create_noise_texture`. Nothing was retired:

- **An old pair still works.** `describe { tool: "manage_asset", action: "create_noise_texture" }` returns that member's own contract ([One member of a family](#one-member-of-a-family); its `member.wholeFamily` describes the family), and `execute` with that old pair still runs the old handler, because the pair pins the selector value it implied (`kind: "noise"`). A caller-supplied value is never overridden.
- **An old id still works.** The former capability ids (`texture.create_noise_texture`) are declared aliases of the family, so the canonical form accepts them too (a record may withhold some: the three trigger shapes of `manage_level_structure.create_volume` answer only as `{tool, action}` pairs or through the selector). So are the aliases a member declared, and each runs that member as its old pair does (`blueprint.add_component_to_blueprint` is `add_scs_component`, with `edit: "add_scs_component"` pinned).
- **Near names.** A parameter sent under a neighbour of its declared name is taken when exactly one declared name fits: `widgetName` for `widget`, `mesh` for `meshPath`, `path` for `savePath`, one `className` for the list `classNames`, or `query`, `text` and `searchText` for the filter an action reads. A destructive capability takes no search word under another name, and no `mesh` for `meshPath`. A read whose `limit` is over its page answers a full page.
- **Inferring a selector.** A folded name pins its member first. Otherwise the gateway can infer a missing selector when exactly one member reads all the variant-specific parameters supplied. If that is ambiguous, the declared default applies (for example, `inspect.get_editor_state` defaults to `world_settings`), or the caller must supply the selector. An explicit selector that contradicts a folded name is refused.
- **What the selector says.** Its description lists each variant whose summary differs from the family's with what it does, its defaults, replies and refusals included, one line each as `value: summary`; a sibling action named there appears as the selector value to send (`setting=vsync`). A few hand-written families describe the selector in one sentence instead (`manage_level_structure.create_volume`).
- **What a grant covers.** When `describe` returns a grant, it names the canonical capability. A grant naming a folded `tool.action` pair covers just that variant. A canonical ID or an alias that is not itself a folded pair covers the family, still for a single call.

### A name that does not exist

An unknown tool, action or capability returns a guided error with a `nextCall`. An unknown action or capability can also get up to three closest-match `suggestions` (`Private/MCP/Gateway/McpNativeGatewayGuidance.cpp`), those that share a word with it first. A `describe` of a parameter by a name that is none lists `availableParameters`, and `nearest` holds the contract of the one that shares a word with it (`type`: `variableType`). A selector value outside the family's list is a schema refusal (`INVALID_PARAMETER_VALUE`): its message names the allowed values, and its `nextCall` describes the parameter.

## The two execute request forms

Execute (`Private/MCP/Execute/McpNativeGatewayExecuteRequest.cpp`) accepts two forms, and **neither wins by precedence**.

**Canonical (v2)**, preferred for new clients:

```json
{
  "operation": "execute",
  "capability": "asset.import",
  "params": { "sourcePath": "Saved/Imports/mesh.fbx", "destinationPath": "/Game/Imported/mesh" }
}
```

`sourcePath` names a file inside the project folder (`<Project>/Saved/Imports/mesh.fbx` here); a path outside it is refused with `SECURITY_VIOLATION`.

**Legacy**, the pre-gateway `{tool, action}` spelling, generated from each record's `legacyIds`:

```json
{
  "operation": "execute",
  "tool": "manage_asset",
  "action": "import",
  "params": { "sourcePath": "Saved/Imports/mesh.fbx", "destinationPath": "/Game/Imported/mesh" }
}
```

Rules the resolver enforces:

| Sent | Answered |
| --- | --- |
| **both** forms | allowed only when they designate the same capability. Disagreement is a `FORM_CONFLICT` refusal, never a silent pick |
| **neither** | `UNKNOWN_CAPABILITY` with a `describe` nextCall; a `tool` with no `action` gets `describe { tool }`, or the contract of the one action its `params` fit |
| an alias | resolves visibly; one owned by more than one capability is `ALIAS_CONFLICT` rather than a guess |
| a `{tool, action}` that names none of that tool's actions but one record's alias written `tool.action` (`system_control` + `restart_editor`) | resolves to that record on `describe` and `execute` alike, and the reply says so: a describe by `resolvedFromAlias` or `migratedFrom`, an execute by the `capabilityId` that ran |
| an unknown selector | `UNKNOWN_CAPABILITY` / `UNKNOWN_TOOL` / `UNKNOWN_ACTION`, each with an executable `nextCall`, and `suggestions` for an unknown capability (where no name is near, what a search for its words finds) or action (an unknown tool has none to offer) |

## Consent grants

Some capabilities ask before they run. The grant comes from `describe` (`consentGrant`), and execute takes it as a top-level `consent`, beside `params`. The rules are in [Security and receipts](security-and-receipts.md#consent); this is what a client meets.

**A grant works once.** It carries a single-use `nonce` minted for that capability:

| Sent | Refused with |
| --- | --- |
| the same grant again | `CONSENT_REUSED` |
| a grant whose nonce this server did not mint for the capability: missing, made up, or too old | `CONSENT_NOT_ISSUED` |

Nonces live in the editor's memory, so an editor restart ends every grant. If the nonce is no longer held, request a new one (`McpConsentLedger.cpp`).

**Check `onlyWith`.** A full `describe` can return a grant even when the action usually needs none. `consentGrant.onlyWith` names the parameters that raise consent. For example, `asset.import` needs consent for `overwrite: true`, not for a normal import. `onlyWith` is guidance, not an input field. Copy `capability`, `acknowledge` and `nonce` unchanged into `consent` when required.

**Refresh a grant without the full contract.** Send `describe { capability, param }` with the parameter that raises consent (`overwrite`, `calls`, `destructive`). If the action always asks, any parameter it accepts works.

**The refusal tells you the call.** An execute's consent refusal carries as `nextCall` that small `describe { capability, param }` for the capability that was sent: the parameter that raised the consent, else one the call sent, else no `param` (`McpNativeTransportGatewayExecute.cpp`). A consent form the user declined and a refused `configure` carry no `nextCall`.

**When a grant comes back.** A call refused before its handler runs (an unmet `options.require`, a dialog in the way) gets its grant back. Once the handler starts, the grant is spent, unless the handler itself reports that it changed nothing (a refused folder move, editor restart or graph write hands it back).

## Execute options

`options` sits beside `params` and never inside it. These are all of them (`McpExecutionOptionKeys`); any other key is refused `UNSUPPORTED_OPTION`:

| Option | What it is for |
| --- | --- |
| `expect` | [What should hold afterwards](#stating-what-should-hold-expect-and-require), judged once the call succeeds |
| `require` | [What must hold first](#stating-what-should-hold-expect-and-require), or nothing runs |
| `generateTest` | `false` keeps no Play test of the expectations that held (on by default) |
| `aggregate` | [Count a list](#counting-instead-of-reading-aggregate) instead of reading it |
| `select`, `omit` | [Keep or drop fields](#reading-only-some-fields-select-and-omit) of the reply |
| `maxReplyChars` | [A ceiling on the reply](#a-ceiling-on-one-reply-maxreplychars), 1000 to 100000 characters |
| `pageCursor` | [The next page](#long-lists-come-in-pages-by-default) of a long list; nothing runs again |
| `verify` | `false` skips [comparing a write with what it reads back](#did-the-write-take-receiptverified) |
| `idempotencyKey` | For editor actions, the same caller can replay a retained success with the same capability, key, effective parameters and matching options. An in-flight request or a changed fingerprint conflicts. The [ledger](security-and-receipts.md#execute-idempotency) does not survive an editor restart |
| `expectedCatalogRevision` | Refuses the call (`STALE_STATE`) when the catalog is no longer the one you read |
| `expectedRevisions` | Refuses it when the editor's state moved on: `selection`, `level`, `assetRegistry` or `package`, as `ue://state/revisions` reports them |
| `timeoutMs` | The gateway validates an integer from 1 to 600000 but does not apply it as an execution deadline. For scripts use `params.deadlineMs`; for `start_render` use `params.renderTimeoutMs` |

### A success can carry warnings

A successful receipt's `warnings` name what the call left wrong. Every request that spawns, moves or re-meshes editor-level actors, whichever capability did it, has those actors checked in the plugin before it replies (`McpChangeWatch`):

- one now sunk, floating, intersecting another or sharing a face plane with one (z-fighting)
- a mesh slot on the engine's default grid material
- a text still reading "Text"
- a copy pasted onto its original

Play In Editor caveats and engine warnings logged during the call land there too.

A reply sent after its handler returned is checked only when its later work runs inside the request's brackets again (`RunLatentReply`, as `settle_physics`, an import and a playtest do); other long-running work carries no placement checks. `control_actor audit_placement` sweeps the whole level.

### A repeated call names the call that takes the rest

A caller often asks one thing a call where one call would take them all. When three calls in a row run the same capability and only some parameters change, the third success carries a `hint`: the list parameter whose items hold every changed name (`actors takes a list of {actorName, location}`), or that is the changed name's plural (`objectPaths`).

A list counts only when its own description says that it takes several in one call, so a parameter that merely shares a name is never offered, and where there is no such list nothing is said. The hint comes once a run. The same call sent again (a poll) does not count, and a call that already sends a list is left alone (`Private/MCP/Execute/Guidance/McpRepeatedCallHint.h`). `inspect_graph` takes such lists too: `searches` looks up several functions, `nodeIds` reads several nodes.

### Stating what should hold: `expect` and `require`

| | `options.expect` | `options.require` |
| --- | --- | --- |
| Judged | once the call succeeds, against the editor itself | on the game thread just before the handler |
| When one does not hold | the call still succeeded: the change was made, and answering failure would make a retry repeat it. The receipt's `expectations[]` says so, and a warning is added | nothing runs. The call answers `PRECONDITION_FAILED`, naming each unmet requirement, and a consent grant is handed back |
| When one cannot be judged yet | its verdict is `unknown` or `deferred` | nothing runs either |

**The language:**

| Kind | Such as |
| --- | --- |
| Relations | `Lamp on Table`, `A inside B`, `A nextTo B`, `A against B` (its back to B), `A facing B`, `A near B within 50` |
| Comparisons | `Cube.location.z in 0..10`, `Lamp.LightComponent.Intensity > 1000` |
| Predicates | `A exists`, `A hidden`, `A visible`, `/Game/BP_Door compiles` |
| The log | `logged "text"`: lines holding the text logged during the call, or since Play began in the running game. `logged "Ready" == 1` compares the count |
| Warnings | `noWarnings` |
| The editor itself | `editor.level == L_Main` (its name or its path), `editor.project == MyGame`, `editor.engine == 5.8`, `editor.playing == false`, `editor.unsaved == 0`, `editor.unsavedAssets == 0` (levels left out), `editor.building == 0` (shader jobs, meshes and textures still being built), `editor.freeMemoryGB > 4` (what is free of the machine's memory) |
| The running game alone | `inPlay A`: the editor leaves it `deferred`, and the Play test the call keeps judges it at every sample (`inPlay logged "Door opened"`) |
| Combined | with `not`, `and`, `or` and parentheses |

**In an editor several sessions share,** `require: ["editor.level == L_Main", "editor.unsavedAssets == 0"]` keeps a call or a script from running in another level than it was written for, or over somebody's unsaved work. A script needs no steps of its own for that.

**A verdict** in `expectations[]` is `ok`, `failed`, `deferred`, or `unknown` when it cannot be observed yet, with what was found and, for a failure, the call that fixes it.

<details>
<summary><b>Arithmetic, time windows and widgets</b></summary>

- **Terms.** A comparison's sides and a range's ends are terms: `+ - * /` (spaces round `-` and `/`, which names may hold) over numbers, reads, `abs floor ceil round min max`, and in a Play test the clock `t`, the game seconds since Play began (`Guard.Timer in t - 0.6 .. t + 0.1`, `Rifle.Ammo == Rifle.Magazine - 1`).
- **Windows.** A Play test judges windows over its time; outside a test they are `deferred`:

  | Window | Judges A |
  | --- | --- |
  | `at 1.2: A` | at the first sample from 1.2 s |
  | `during 1..2: A` | at every sample in it |
  | `eventually 1..2: A` | at some sample in it |

- **Widgets.** In the running game a read or `visible`/`hidden` may name a widget the game shows, by its User Widget class (`WBP_Hud.Title.Font.Size == 24`, `WBP_Menu.Play visible`).

</details>

Both lists are part of the idempotency fingerprint, so a key resent with other assertions is refused with `IDEMPOTENCY_CONFLICT`, never served the first call's receipt.

### Counting instead of reading: `aggregate`

`options.aggregate` counts a list in the plugin instead of sending it. "How many actors of each class" is one call:

```json
{ "options": { "aggregate": { "groupBy": "class" } } }
```

- **Which list.** `field`, one inside an object by its dotted path such as `widgetInfo.widgets`; default the largest list in the reply, else the largest one object down. It comes back empty, and the reply's `aggregate` gives its `total`.
- **`groupBy`**, a field of the items such as `class`, adds each value's `count`, most common first, at most 50 groups (`otherGroups` counts the rest), each with a `sample` of up to `sample` items (0-10, default 3) named by their `name`, `label`, `actorName`, `assetPath`, `path` or `id`.
- **It counts what the call returned.** A paged list counts its page, and `aggregate.note` says so, so raise the call's own `limit` to count everything at once (the actor list returns 100 unless told more, and has no cap).

<details>
<summary><b>How names and classes are grouped</b></summary>

- Grouped by `label`, `name` or `actorName`, a value counts by its stem: the number the editor gives each copy is dropped, so `Wall_12` and `Wall_3` count as `Wall` and a level reads as what it is made of. A row with no `label` (a find row names its actor by `name`) counts by its name.
- Grouped by `class`, a row with no `class` counts by its `classPath` or `className` (an asset row names its class `classPath`).
- A `groupBy` no item carries counts every item as `(none)`, and `aggregate.note` names the fields an item can be counted by.
- A reply without that list keeps its data and `aggregate.note` says so.
- The aggregate is part of the idempotency fingerprint, as `expect` is.

</details>

### Reading only some fields: `select` and `omit`

`options.select` keeps only the fields of the reply's `data` it names; `options.omit` drops the ones it names, after `select`. Each is a list of up to 32 dotted paths of up to 128 characters, and a path crosses lists: `actors.label` (or `actors[].label`) keeps each actor's label, and `["actors.label", "actors.class"]` keeps both per actor, in one list.

- **Every item keeps its place**, as an empty object when it has none of the fields.
- **Paths name what `data` holds as the reply shows it**, so a field folded into `details` is `details.<field>`; its own name alone finds it as well (`exportedText`).
- **What is never trimmed:** the receipt (its `warnings` included), and the `undo` block, which stays in `data` whatever the paths say.
- **A path that matched nothing** adds a warning that names the fields found where it stops (`Each 'actors' row holds: name, class, box.`), so the path can be put right without a second look at the reply.
- **A picture** the call returns (`imageBase64`, sent as an image content block) stays under `select` without being named; `omit: ["imageBase64"]` leaves it out.

<details>
<summary><b>When a missing field is no mistake, and how trimming meets paging</b></summary>

- A field the contract declares and the reply does not have (`truncated`, a test's `errors`) adds no warning, as long as another path matched, and neither does a path into the rows of a list that came back empty: the empty list is the answer.
- Both run after `aggregate` and after the output contract is checked.
- A reply's size is judged on what it keeps: kept fields that fit one page are not paged, a longer list pages at about 5,000 characters of them, and the page block's `nextCall` repeats both options, so each page is trimmed alike.
- Both are part of the idempotency fingerprint.
- An element index (`actors[2]`) is refused with `INVALID_OPTIONS`.

</details>

### Long lists come in pages by default

Without `maxReplyChars`, the gateway tries to page a large top-level list at about 5,000 characters per page. If you use `select` or `omit`, only the fields you keep count toward that size.

The reply's `page` block (`field`, `offset`, `returned`, `total`, and `cursor` with `nextCall` while rows remain) reads on (it repeats the call's `select` and `omit`); `options.maxReplyChars` up to 100000 takes larger pages. A result that cannot be paged (no such list, an image) is sent whole up to the 100k safety limit, to which an image's own `imageBase64` (up to 6,000,000 characters) is added.

### Ask a long list a question: `query_result`

Each paged list is also kept whole, as a table, behind a handle: `page.handle`, or one in each row of `page.lists` when several lists page in turn. The first page names the columns and their types and carries `page.queryCall`, the `system_control query_result` call that reads the table. A query runs nothing again:

| Send | To |
| --- | --- |
| `where` | filter rows |
| `orderBy` | sort them |
| `fields` | pick what each row shows |
| `groupBy` with `aggregates` | count or sum instead of listing |
| `diff` | compare two handles by a `key` |
| `rule` | give Datalog rules for what `where` cannot say |

`matched` and `total` are exact, and `stale` says when the editor changed since the list was made. A handle lasts 30 minutes after its last use (`RESULT_HANDLE_EXPIRED`: run the call again; a list larger than the whole memory budget gets no handle) and answers only the caller that made it, while that caller may still make the call.

### A ceiling on one reply: `maxReplyChars`

`options.maxReplyChars` sets a character budget for the reply's text. Whole numbers outside 1000–100000 are clamped to the nearest bound. When the data is too large, `cuts` records how the gateway reduced it:

1. Its `details` and `examples` go (unless its output contract requires them).
2. Its largest list goes out a page at a time (the `page` block's `nextCall` reads on, so nothing is lost).
3. When the other lists alone are still too large (a material's `parameters`, `expressions` and `connections` together), every top-level list goes out in turn, in the reply's own order.
4. If paging cannot fit the result, the gateway tries shortening long strings to 8000, 4000, 1000 and finally 200 characters, testing after each cut whether the result fits whole or in pages.
5. If that fails, it starts again with the unshortened strings and leaves out the largest optional fields. `cuts` names them and says how to read them.

Without an explicit ceiling, the 100k safety limit still allows paging. It does not shorten a read to make it fit.

- **A read that cannot fit** returns `RESULT_TOO_LARGE` with `resultChars` and ways to narrow it (`select`, `aggregate` or the capability's own filters).
- **A write may already have taken effect.** Under either limit the gateway can omit large optional fields and shorten strings in required fields, such as returned graph code. If even that cannot fit, `RESULT_TOO_LARGE` says the change remains. Read back the result instead of repeating the write.
- **A picture** rides in its own image content block, so its base64 is not counted and never cut: the ceiling is on the text.

<details>
<summary><b>With <code>select</code>, and with several lists at once</b></summary>

- With `options.select` or `options.omit` the ceiling (and the 100k limit of a call that sets none) is held against what the call keeps: when those fields fit, nothing is dropped, cut, paged or refused, however large the rest of the result is. Where they leave more than the ceiling holds, the list pages all the same, each row sized by the fields kept of it, so a page is as full as the ceiling allows.
- When every list goes out in turn, each page carries every list, empty where the page has none of its rows. The `page` block's `lists` gives each one's `field`, `offset`, `returned` and `total`, while `field`, `offset`, `returned` and `total` name the first list the page has rows of.
- A list the output schema holds to a length (a `[width, height]` pair) is never cut: it comes whole on every page, as every other field does.
- The ceiling is part of the idempotency fingerprint.

</details>

### Did the write take: `receipt.verified`

A write whose reply carries what it wrote as read back afterwards (its record declares `behavior.readBack`, as `inspect` `set_property` does for `value`) is judged by the gateway: the receipt says `verified: true` when every compared field matches what was sent, or `verified: false` with `mismatches` (each `field`, what was `sent`, what was read back). `options.verify: false` skips it.

<details>
<summary><b>What counts as the same value</b></summary>

- Numbers match within a small tolerance. A list of numbers matches an object of `X`/`Y`/`Z`, `R`/`G`/`B` or `Pitch`/`Yaw`/`Roll`, whichever of the two was sent.
- A string matches another spelling of the same value (an enum's scope, an object path's repeated name, a `Class'...'` wrapper).
- Strings compare with their case, except an object path or a scoped enum value, which the engine matches in any case; a bare identifier that differs only in case (a name or enum value matches, a string property does not) gives no verdict.
- Struct, list and map text (`(R=0.2,G=0.03)`) is compared field by field over what was sent, numbers as numbers, with the struct read back, which holds every field.
- A field that cannot be compared gives no verdict.

</details>

### What each write changed: `before` and `unchanged`

`inspect` `set_property` and the component property writes on one actor (`inspect` `set_component_property`, `control_actor` `edit_component` `set_properties`, whose rows are under `properties`) answer each write as a diff, beside the `value` read back:

| The write | Carries |
| --- | --- |
| changed the value | `before`, the value it replaced |
| set what the target already held | `unchanged: true` |

With `properties` (several writes on one target) every row of `properties` is such a diff, `{propertyName, applied, value, before | unchanged}`, and with `objectPaths` every row of `targets` is one under `objectPath` (`{objectPath, applied, value, before | unchanged}`, or its own `properties` rows when both are sent), so one call both makes several writes and says which of them did anything, with no read before it. A value that cannot be compared (an instanced object, which reads back under a new name each time) has neither.

### Taking a call back: the `undo` block

A write's `data.undo` says whether `control_editor undo` takes the call back: `undoable: true` with the step's name (`transactionScope`), or `undoable: false` with a `reasonCode`:

| `reasonCode` | What it means |
|---|---|
| `NO_UNDO_STEP` | the call changed assets outside any undo step (a new asset is the plain case): undo would revert the call before it |
| `NOTHING_CHANGED` | what the call set matched what was there |
| `PLAY_WORLD_ONLY` | only the running game was changed, which ends when Play stops |
| `UNDO_HISTORY_CLEARED`, `UNDO_CLEARED_BY_COMPILE` | something the call ran (a level load, a compile) cleared the editor's history |

- **One undo takes back everything the newest call left in the history**, a script's as one call, and one redo brings it all back; never send undo once per step. The reply names the step it took back. A step made by hand in the editor goes alone.
- **Every step is checked before the first is applied**, so a refusal leaves no call half undone.
- **Undo restores a Blueprint, not its compiled class:** the reply names the Blueprints to compile afterwards. It does not write to disk either, so save what it changed.

### An editor somebody plays in: `afterPlay`

A change sent while Play In Editor runs is refused (`EDITOR_STATE_MISMATCH`, with
whose Play it is), since it would land on assets the running game uses. In an
editor that several sessions or a player share, `options.afterPlay: true` sends it
once instead: the call waits in the queue and runs by itself the moment Play has
ended, before anything else, the next Play included. After a Play that somebody
started in the editor it waits 15 seconds longer, since a person who tests their game
often starts it again at once. It is answered at once with a
task: `manage_tools get_task_result` reads the result (with `waitSeconds`, up to 25,
it answers the moment the task ends), `cancel_task` takes the call back while it waits. With no Play running the option changes nothing.

- **A read can disturb Play too.** Work on the game thread can hold up the player. A call that does so for at least 0.1 seconds adds a warning with the duration. Somebody plays when the Play was started in the editor, or when the editor is in front and its keys or mouse were just used. `noWarnings` does not count it.
- **`control_editor play` starts no second Play:** while one runs that the user or another session started it is refused (`PIE_ACTIVE`, with whose it is), so a script that begins with it stops there instead of going on in their game. A script whose own Play they ended may read in the one they start next, and stops at its first change there. `stop` leaves a Play the user started running as well, unless they asked for its end (`userAsked` true). Asked to look at the running game or to drive it, leave the call out.
- **Waiting calls take no one's place:** they are not counted among the calls a session may have open (a remote app's are, within its share), so they never keep `stop` out.
- **Two things are asked again before one runs:** whether the access settings are still those it came in under (`REAUTHENTICATION_REQUIRED`), and whether another agent has leased what it names since (`LEASE_HELD`).
- **A call about the Play that runs now cannot wait for its end:** `control_editor stop`, a pause, a frame step or anything that needs a running game is refused with the option (`INVALID_OPTIONS`).

### Many calls in one: `run_script`

`system_control run_script` runs a script of capability calls in one request, in the S-expression grammar `read_graph_as_code` prints:

```lisp
(let r (control_actor.list :filter "Crate"))
```

`(for c r.actors ...)`, `(if ...)`, `(expect "...")` in the language above, `(wait 2)` (seconds of the running game, or of the clock where none runs) and `(return ...)` do the rest.

- **What it answers.** `returned` holds the value of `(return ...)`, and the message how many calls ran. `steps` lists the calls that failed inside a `(try ...)`; a script that returns nothing, or stops, lists all of them.
- **Checked first.** The whole script is checked before anything runs (capability ids, each call's parameters against its contract, names bound before use).
- **Reading a step.** Its field is read by its name wherever the reply holds it (`r.count` finds `r.details.count`, and the other way round), also straight off the call (`(control_actor.list :limit 5).actors`), and its text as `r.message`. A field the reply left out reads as null, or as an empty list, if the capability declares it or another row of the same list has it (the `staticMesh` of a component without a mesh). Any other missing field stops the script; `(try r.field value)` takes the value instead. A name with a blank, or one the script works out, is read with `(nth row "Scale Alpha")`.
- **Rows from a file.** What is too much to send goes as JSON into `Saved/Imports`, and the script reads it with its numbers: `(for row (system_control.read_output_file :path "Saved/Imports/rows.json" :asJson true).data ...)`.
- **Statements from a file.** `(include "opening.txt")` puts the statements of `Saved/Imports/opening.txt` in its place, before the script is checked: the steps every test of your game begins with are written once. They read the names bound before the include (`(let stage 3)`) and bind theirs for what follows, are held to every rule lines sent with the call are, and an error names the file and its line. A recipe takes no include.
- **Gated like any call.** Each call then goes through the same validation and pre-queue gate as a direct execute, for the same caller, except consent: every capability the script calls that asks for consent, by itself or through a parameter the script sends (`sample_motion` with `calls`), must be listed in `destructive`. A run that lists any needs one elevated grant, which covers them (`describe { capability, param: "destructive" }` returns it); a run that lists none needs no grant.
- **An optional step.** `(try (control_actor.get_transform :actorName "Boss") null)` returns the step's result if the actor is there. If the step reports an error, the script records it in `steps` and uses the fallback (`null` if omitted). Invalid scripts, engine errors, writes outside the caller's paths, exhausted step budgets and deadlines still stop the run.
- **Rollback is limited.** On an uncaught failure or failed expectation the script attempts to roll back through its restore point; with `keep: true` a long batch keeps what its finished steps did instead. With `rollback: true` a script that finished is taken back in the same way, so it is run for what it returns: three settings of a light, a picture of each, and the level as it was. An asset undone whole is saved again, so its file goes back too. A compile or level load can clear undo history, and undo reaches only the steps that left an undo step: the assets a step changed without one are listed in `notUndone`, the packages whose file still holds more than the editor in `filesNotUndone`, `rolledBack` is then false, and the assets the script created are in `cleanupCall`. What the refused call says beside its message (the outputs a node does have, the packages that are not saved) is in `stepDetail`.
- **A test of the game in one call.** A script may start Play, play, take pictures and end Play:

  ```lisp
  (control_editor.play :control "play")
  (wait 1)
  (let before (control_editor.screenshot :mode "game_viewport" :filename "before" :returnBase64 false))
  (let run (control_actor.sample_motion :actorName "PlayerPawn" :durationSeconds 3
    :inputs (list (obj :key "D" :atSeconds 0 :holdSeconds 3))))
  (let after (control_editor.screenshot :mode "game_viewport" :includeUI true :filename "after" :returnBase64 false))
  (control_editor.play :control "stop")
  (return (list run.end (system_control.read_output_file :paths (list before.screenshotPath after.screenshotPath))))
  ```

  The pictures come back with the script's answer, on one numbered sheet. Use `options.afterPlay: true` to wait for an existing Play session to finish. `deadlineMs` defaults to 20000 and accepts 100 to 600000 milliseconds. A script that holds the game thread for 25 seconds at a stretch lets the editor go for a second before its next call, then goes on until the deadline; 25 seconds of plain lines with no call among them stop it. A call still open at 27 seconds returns a task. Use `manage_tools get_task_result` to follow it or `cancel_task` to stop it while it waits. A script that stops early ends the Play it started before rolling back.

**A script that worked can be kept as a recipe.** `save_recipe { name, summary, script, paramNames, tests }` checks it as `run_script` would, runs its `tests` (1 to 8 runs of `{args, expect}`; none is refused `RECIPE_UNTESTED`) and, once they pass, stores it under `Saved/EngineWire/Recipes/`. `run_recipe { name, args }` runs it as `run_script` runs one.

Search lists matching recipes beside the capabilities, under `recipes` (at most three, only on an unfiltered first page, and only for a caller whose token holds the read scope, as `list_recipes` needs). Each is `{ name, summary, paramNames, verified?, nextCall }`, listed when its name and summary name every content word of the request or at least two of them; its `nextCall` describes `run_recipe`, which hands over the consent grant.

## Deprecation and removal behavior

One removal behaviour exists: a direct call to a tool name other than the gateway's.

### A direct call to a canonical tool name

A `tools/call` whose `name` is neither `unreal` nor `unreal_look` is **not routed**. It returns a bounded, copy-paste-executable `DIRECT_TOOL_CALL_REMOVED` receipt (`McpNativeGatewayDirectCallMigration.cpp`, sent from `McpNativeTransportGateway.cpp`). The receipt's `nextCall` drills exactly one level:

| Situation | `nextCall` |
| --- | --- |
| unknown tool name | `{ "operation": "search" }` |
| known tool, no action | `{ "operation": "describe", "tool": "<tool>" }` |
| known tool with an action | `{ "operation": "execute", "tool": "<tool>", "action": "<action>", "params": { … } }` |

The migrated `params` are the original arguments with the nested `params` wrapper flattened (top-level keys win) and the control fields `action`, `subAction`, `params`, `operation` removed. Re-running the `nextCall` through `unreal` completes the migration.

## Execute error codes

**Match on `errorCode`**: it is a refused call's own reason (`OBJECT_NOT_FOUND`, `PROPERTY_NOT_FOUND`, a code below). The pre-queue gate's authorization refusals (`SCOPE_NOT_GRANTED`, `CONSENT_REQUIRED`, `PATH_NOT_PERMITTED`, `LEASE_HELD`, ...) are documented in [`security-and-receipts.md`](security-and-receipts.md#refusal-codes).

**The call names something wrong**

| Code | Raised by |
| --- | --- |
| `UNKNOWN_CAPABILITY`, `UNKNOWN_TOOL`, `UNKNOWN_ACTION` | selector lookup (also a call that names no capability and no tool) |
| `FORM_CONFLICT`, `ALIAS_CONFLICT` | form resolution |
| `UNDECLARED_PARAMETER`, `MISSING_REQUIRED_PARAMETER`, `MISSING_REQUIRED_ONEOF`, `INVALID_PARAMETER_TYPE`, `INVALID_PARAMETER_VALUE`, `OUT_OF_RANGE` | schema validation (`pointer` names the field, `allowedParameters` lists the declared ones; of a family, those of the member the call named, and `nextCall` describes that member) |
| `INVALID_OPTIONS`, `UNSUPPORTED_OPTION`, `INVALID_PARAMS` | `options` is malformed or holds a value out of form; a key execute does not take; `params` is not an object |
| `DIRECT_TOOL_CALL_REMOVED` | a `tools/call` on a name other than `unreal` and `unreal_look` |

**It cannot run here, or not now**

| Code | Raised by |
| --- | --- |
| `READ_ONLY_TOOL` | `unreal_look` was asked to configure tools or execute a capability whose effect is not `read` |
| `TOOL_DISABLED` | the capability's parent tool was switched off through `configure` |
| `SWITCHED_OFF` | an opt-in integration that is off |
| `FEATURE_UNAVAILABLE` | a feature this build left out, or an engine role nothing plays here |
| `EDITOR_STATE_MISMATCH` | the editor is in a state the record does not run in (an edit while Play runs) |
| `LIVE_CODING_ACTIVE` | a change asked for while a Live Coding compile runs |
| `EDITOR_MODAL_ACTIVE` | a dialog is open in the editor |
| `EDITOR_BLOCKED` | its game thread has not ticked for 15 s, or for a minute while another call holds it (until then a call waits its turn, and after 27 s is answered with its task; so does one sent before the editor's first frame, while it still opens its level) |
| `AUTOMATION_QUEUE_FULL`, `AUTOMATION_SESSION_QUEUE_FULL` | the request queue is full (64 requests), or holds 16 of this session's already |
| `TOO_MANY_PENDING_TOOL_CALLS` | too many calls are open at once (HTTP 429): 4 of this session, 16 of the whole editor, or 8 of the apps signed in from outside. It was not run: send it again once one has answered |
| `AUTOMATION_NOT_ACCEPTING` | the editor is shutting down |
| `REPEATED_FAILURE` | the same call (same capability and params) failed three times in a row with the same message, each within a minute of the one before; it was not run |

**Something you pinned did not hold**

| Code | Raised by |
| --- | --- |
| `PRECONDITION_FAILED` | an `options.require` assertion did not hold; nothing ran (a handler may answer the same code for a precondition of its own, as `build_metahuman` does) |
| `STALE_STATE` | `options.expectedCatalogRevision` or `options.expectedRevisions` no longer matches |
| `IDEMPOTENCY_CONFLICT` | The call with this key is still in flight, or the key is retained for a different request fingerprint |
| `CONTRACT_VIOLATED` | a write broke a contract mined for its capability (**Check Write Contracts**) |

**Its result**

| Code | Raised by |
| --- | --- |
| `UNREAL_EXECUTION_ERROR` (or the handler's own code) | dispatch: what the editor's handler answered |
| `OUTPUT_SCHEMA_VIOLATION` | output validation |
| `RESULT_TOO_LARGE` | a result that cannot be paged to fit. One whose size is one top-level list comes in pages past about 5,000 chars when the call sets no `maxReplyChars`, and one over the 100k limit (or the call's `maxReplyChars`) in pages of its largest list or of every list in turn, each reply's `page.nextCall` reading the next |
| `PAGE_CURSOR_EXPIRED`, `PAGE_CURSOR_MISMATCH` | `options.pageCursor` unread for 5 minutes or never issued; or sent with another capability or params |
| `RESULT_HANDLE_EXPIRED`, `RESULT_HANDLE_FORBIDDEN`, `INVALID_QUERY` | `query_result`: the handle was unused for 30 minutes or dropped for space; it belongs to another caller, or this one may no longer make the call; the query is malformed or past its work budget (the text says which) |

**The connection**

| Code | Raised by |
| --- | --- |
| `NOT_CONNECTED` | the editor is unreachable |
| `TOKEN_REFUSED` | the stdio proxy: the editor runs and refused its capability token (HTTP 401); the text names the token sent and where it came from |
| `INVALID_SESSION` | the session ended while the call waited |
| `NOT_AVAILABLE` | the editor's automation subsystem is not up |
| `CANONICAL_RECORDS_UNAVAILABLE` | the capability records did not load |
| `UNSUPPORTED_SCHEMA_KEYWORD` | a record's schema uses a keyword execute cannot check (a defect in that record) |
| `RATE_LIMITED` | a request past the native transport's per-client rate limit (the plugin settings `MaxClientRequestsPerMinute` and `MaxClientToolCallsPerMinute`). It is JSON-RPC error `-32000`, with `data.errorCode` `RATE_LIMITED`, `data.retryAfterSeconds` and a `Retry-After` header (an `initialize` refused this way carries the body alone) |

### `errorCode` and `typedError`

`typedError` classes the same refusal: `kind` is its category (`validation`, `execution`, `authorization`, ...) and `code` is a general error label for where it was refused, such as `UNREAL_ENGINE_ERROR` for every refusal from an editor handler, whatever the handler said, or `EXECUTION_ERROR` for an expired page cursor. One kind can carry different codes, so do not infer `code` from `kind`; match on `errorCode`. The handler's code is `typedError.handlerCode`, left out of a reply where it would only repeat `errorCode`.
