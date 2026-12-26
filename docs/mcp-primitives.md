<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/primitives-dark.avif">
    <img src="../Public/docs/primitives.webp" alt="Four words, each in the state it names. RESOURCES carries forests, seas, cities, snow and sand on its letters. PROMPTS is written on ruled paper, in the names of the prompts. COMPLETIONS is typed as far as COMPL, with a red caret, and the rest is offered in grey. PROGRESS stands as far as PROGR, where a red marker is, and is still an outline from there on." width="100%">
  </picture>
</p>

# MCP primitives — resources, prompts, completions, progress

What the server offers beyond `tools`, all served by the plugin's native `/mcp`: `plugins/.../Private/MCP/Primitives/` and `Private/MCP/Resources/`. The stdio proxy relays reads, prompts, completions and progress. It does not open the session GET stream needed for `resources/subscribe`.

| | What a client gets |
| --- | --- |
| [**Resources**](#resources) | things to look at: the catalog, the project, the server's health, what changed |
| [**Prompts**](#prompts) | fifteen jobs written out, step by step, with the traps |
| [**Completions**](#completions) | the rest of a name it has begun to type |
| [**Progress**](#progress) | word from a call that is still running |

## Advertised capabilities

```jsonc
{ "tools": {}, "resources": { "subscribe": true }, "prompts": {}, "completions": {} }
```

(native `Transport/Methods/McpNativeTransportToolDiscovery.cpp`.) A `2025-11-25` session is also told `tasks` (`list`, `cancel`, and task-augmented `tools/call`); the 2026-07-28 tasks extension is announced by `server/discover`.

## Resources

| URI | What it holds |
| --- | --- |
| `ue://capability/catalog` | The first 50 listed capability ids, with `totalCount` and `truncated`; search and describe page through the rest |
| `ue://project` | The project's name (redacted), the engine version and the content root |
| `ue://state/revisions` | Revision counters of the selection, the level, the asset registry and the packages |
| `ue://health` | Server health and performance metrics |
| `ue://automation-bridge` | The automation bridge's diagnostics and recent activity |
| `ue://changes` | Where the change journal stands (`{cursor}`); read what changed with `inspect changes_since`. A caller held to content paths reads where [its own changes](security-and-receipts.md#4-what-a-call-is-told) stand |

**One can be subscribed to: `ue://changes`** (`Transport/Methods/McpNativeTransportListen.cpp`).

| Client | Subscribes with | Hears of it |
| --- | --- | --- |
| 2026-07-28 | `subscriptions/listen` | on that one SSE answer, held open |
| earlier versions | `resources/subscribe` | on the session's GET stream |

The stdio proxy omits `resources.subscribe` from its `initialize` response.

**Payloads carry a revision.** `ue://state/revisions` moves with the editor's live-state revisions and `ue://changes` with the change journal; the others stay at 1.

### Named, but not served

| URI | Ask instead |
| --- | --- |
| `ue://assets` | `manage_asset` `list` |
| `ue://actors` | `control_actor` `find` |
| `ue://editor` | `control_editor`, or `inspect` `get_editor_state` |
| `ue://selection` | `inspect` `get_selected_actors` |

These four live-state URIs are only valid to read on the game thread. Native answers `resources/read` on the socket thread, where it may not block on editor work, so it neither lists nor serves them: a read answers `RESOURCE_UNAVAILABLE` (`McpResourceCatalog::IsNativeUnservedUri`, the same list the read classifier uses).

### Templates

`ue://capability/{capabilityId}`, `ue://knowledge/{topic}` and `ue://asset/{assetPath}` are listed, and `completion/complete` completes their variables, but a read of one answers `RESOURCE_UNAVAILABLE` (`McpResourceCatalog::MatchesKnownTemplate`): `describe` gives a capability's record, and the asset tools an asset.

## Prompts

`prompts/list` returns each prompt's name, title, description and argument definitions. `prompts/get` renders the chosen prompt as text using the supplied arguments. Neither method executes a step. Describe each step, fill in its `params`, and supply any required consent before executing it.

**Six workflows** (`McpPromptCatalog`), one reviewed call at a time:

| Prompt | The job | Arguments, the required ones in bold |
| --- | --- | --- |
| `inspect-fix` | Inspect and fix an object property | **`objectPath`**, `propertyName`, `newValue` |
| `asset-import` | Import an asset into the project | **`destinationPath`**, `sourceFormat` |
| `level-build` | Create and build a level. The execute step also needs `levelName` and saves the new map | **`levelPath`** |
| `blueprint-edit` | Edit a Blueprint | **`blueprintPath`**, `variableName` |
| `validation` | Validate assets and check that a level exists | `assetPath` |
| `sequence-render` | Render a level sequence | **`sequencePath`**, `outputFormat` |

**Ten playbooks** (`McpPromptPlaybooks`) cover common workflows and their pitfalls. Each accepts an optional `goal` in your own words:

| Prompt | The job |
| --- | --- |
| `blueprint-logic` | Write gameplay logic in a Blueprint |
| `input-setup` | Make keys and buttons drive a pawn (Enhanced Input) |
| `widget-ui` | Build a HUD or menu (UMG) |
| `niagara-vfx` | Author a Niagara effect |
| `material-authoring` | Build a material |
| `prop-modelling` | Model a prop |
| `world-building` | Shape terrain and lay out a level |
| `animation-setup` | Make a character animate |
| `cinematics` | Shoot and render a sequence |
| `play-testing` | Test the game in Play |

> [!NOTE]
> The [opening-text checks](../tests/unit/plugin/opening_text_contracts.test.ts) compare prompt step IDs and tool/action pairs with the catalog and check the suggested resource URIs. They do not run the steps in Unreal.

## Completions

`completion/complete` offers values for prompt arguments with a declared list (`asset-import`'s `sourceFormat` and `sequence-render`'s `outputFormat`), not arbitrary free text. It also completes the three template variables: capability names for `capabilityId`, known topics for `topic` and content roots for `assetPath`.

- **Best match first:** prefix, substring, then subsequence. One-edit suggestions appear only when none of those match.
- **Limits:** up to 100 values. After the first match, the server stops before the values together exceed 8 KiB of UTF-8 text. `total` and `hasMore` report matches beyond the returned list.
- **Empty results:** a prefix over 128 characters or one that looks like a host path or traversal returns no suggestions.

## Progress

| The call | Its notifications carry |
| --- | --- |
| sends `_meta.progressToken` on `tools/call` | that token, echoed as it was sent |
| sends none | an id the plugin made for the call (a GUID, not the JSON-RPC id) |

Either way it receives `notifications/progress`, correlated from Unreal's own progress events, and the pings that keep an open call alive. Send a `progressToken` to tell the notifications of several calls apart. The stream ends before the result is sent, and on cancellation.
