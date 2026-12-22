<p align="center">
  <img src="Public/banner.svg" alt="EngineWire: let any AI assistant work inside the Unreal Editor" width="100%">
</p>

<h1 align="center">EngineWire</h1>

<p align="center">
  <a href="https://opensource.org/licenses/MIT"><img alt="License: MIT" src="https://img.shields.io/badge/License-MIT-yellow.svg"></a>
  <a href="https://www.npmjs.com/package/unreal-engine-mcp-server"><img alt="npm" src="https://img.shields.io/npm/v/unreal-engine-mcp-server"></a>
  <a href="https://www.fab.com/listings/9407137f-14b3-44a8-af0e-e9c6a9c9f6fc"><img alt="Get it on Fab" src="https://img.shields.io/badge/Fab-Get%20EngineWire-0a0a0a"></a>
  <a href="https://www.unrealengine.com/"><img alt="Unreal Engine 5.0-5.9" src="https://img.shields.io/badge/Unreal%20Engine-5.0--5.9-orange"></a>
  <a href="https://registry.modelcontextprotocol.io/"><img alt="MCP Registry" src="https://img.shields.io/badge/MCP%20Registry-Published-green"></a>
  <a href="https://github.com/ChiR24/Unreal_mcp/wiki"><img alt="Documentation: wiki" src="https://img.shields.io/badge/Docs-Wiki-2f81f7?logo=github"></a>
  <a href="https://github.com/users/ChiR24/projects/3"><img alt="Project Board" src="https://img.shields.io/badge/Project-Roadmap-blueviolet?logo=github"></a>
  <a href="https://github.com/ChiR24/Unreal_mcp/discussions"><img alt="Discussions" src="https://img.shields.io/badge/Discussions-Join-brightgreen?logo=github"></a>
</p>

<p align="center">
  <b>EngineWire connects Claude, Cursor, VS Code or any other MCP client to a running Unreal Editor,</b><br>
  and let it build levels, Blueprints, UI, materials, effects and more, through a native C++ editor plugin.
</p>

<p align="center">
  <sub>🧭 One tool, over 750 capabilities &nbsp;·&nbsp; ⚙️ Native C++ editor plugin &nbsp;·&nbsp; 🌐 HTTP or stdio &nbsp;·&nbsp; 🔐 Local and token-protected by default &nbsp;·&nbsp; 🎮 Unreal Engine 5.0 – 5.9</sub>
</p>

<p align="center">
  <a href="https://enginewire.dev"><b>🌐 enginewire.dev</b></a> &nbsp;·&nbsp;
  <a href="https://www.fab.com/listings/9407137f-14b3-44a8-af0e-e9c6a9c9f6fc"><b>🛒 Fab</b></a> &nbsp;·&nbsp;
  <a href="https://github.com/ChiR24/Unreal_mcp/wiki/Quick-Start"><b>🚀 Quick Start</b></a> &nbsp;·&nbsp;
  <a href="https://github.com/ChiR24/Unreal_mcp/wiki"><b>📖 Wiki</b></a> &nbsp;·&nbsp;
  <a href="https://github.com/ChiR24/Unreal_mcp/releases"><b>📦 Releases</b></a> &nbsp;·&nbsp;
  <a href="https://github.com/ChiR24/Unreal_mcp/discussions"><b>💬 Discussions</b></a>
</p>

> 📌 **Which version is this?** This README follows `dev`, the branch betas are cut from. The newest beta is **0.6.1-beta-c** (npm `beta`; see the [changelog](https://github.com/ChiR24/Unreal_mcp/blob/dev/CHANGELOG.md)); what `dev` gains after `v0.6.1-beta-c` goes into the next beta. The stable release is **0.6.0**: the plugin on [Fab](https://www.fab.com/listings/9407137f-14b3-44a8-af0e-e9c6a9c9f6fc) and on the [Releases page](https://github.com/ChiR24/Unreal_mcp/releases) (Latest), and npm `unreal-engine-mcp-server` (`latest`), with 453 capabilities and none of the bridge plugins below. The previous release, **0.5.30**, exposes 23 separate tools instead of one; staying on a 0.5.30 plugin means pinning `unreal-engine-mcp-server@0.5.30`. See [Upgrading from 0.5.x](https://github.com/ChiR24/Unreal_mcp/wiki/Upgrading).

**Contents** · [What it does](#what-it-does) · [How it works](#how-it-works) · [Quick start](#quick-start) · [The `unreal` tool](#the-unreal-tool) · [Configuration](#configuration) · [Security](#security) · [Engine plugins](#engine-plugins) · [Docker](#docker) · [Documentation](#documentation) · [Development](#development) · [Community](#community)

---

## What it does

<table>
<tr>
<td width="33%" valign="top">

**🏗️ Levels and actors**<br>
Spawn one actor or hundreds in a single call, place and attach them, find the ones sunk into the floor, and load, stream and save levels.

</td>
<td width="33%" valign="top">

**🧩 Blueprints and UI**<br>
Create Blueprints, variables and components, build whole event graphs in one batch, and lay out UMG widgets, with a preview image to check them.

</td>
<td width="33%" valign="top">

**🎨 Materials and worlds**<br>
Material graphs and instances, procedural textures, lighting, landscapes, foliage, Niagara effects and PCG graphs.

</td>
</tr>
<tr>
<td width="33%" valign="top">

**🕹️ Gameplay**<br>
Characters and animation, Gameplay Ability System, AI (Behavior Trees, State Trees, EQS), inventory, networking and Enhanced Input.

</td>
<td width="33%" valign="top">

**🎬 Cinematics and audio**<br>
Level Sequences, cameras, Movie Render Queue and Take Recorder; Sound Cues and MetaSounds.

</td>
<td width="33%" valign="top">

**🧪 Play and verify**<br>
Run Play-In-Editor with synthetic input, judge a run as it plays, record video, take screenshots the model can see, read logs, profile, run Python, and package builds.

</td>
</tr>
<tr>
<td width="33%" valign="top">

**✅ Build it, then prove it**<br>
Levels proved reachable and finishable, dungeons solved so they can be played, buildings, interiors and lighting moods judged by matching audits, and play tests kept from what a call expects.

</td>
<td width="33%" valign="top">

**🧮 Engines inside**<br>
A Datalog engine, an e-graph, OR-Tools CP-SAT, the clingo answer set solver and a spatial core run inside the plugin, so layouts and budgets are solved rather than guessed.

</td>
<td width="33%" valign="top">

**🤝 Agents and evidence**<br>
Several agents in one editor with leases, per-agent rollback and branches; gateway `execute` calls (not discovery searches or local configure calls) in a tamper-evident receipt ledger; long calls as MCP tasks.

</td>
</tr>
</table>

Over 750 capabilities in all (453 in the 0.6.0 release), behind a single MCP tool. The assistant finds them by searching in plain words, so nobody has to learn their names. The full list is the generated [Action Reference](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/action-reference.generated.md).

<p align="center">
  <img src="https://raw.githubusercontent.com/wiki/ChiR24/Unreal_mcp/assets/screenshots/editor.webp" alt="Unreal Editor 5.8 showing a platformer level built with the MCP; the status bar reads MCP :3000 (1)" width="100%">
  <br><sub>A platformer level built with the MCP, in Unreal Editor 5.8. Bottom right: the plugin's status, <code>MCP :3000 (1)</code>, meaning the native server is running on port 3000 with one client session open.</sub>
</p>

## How it works

<p align="center">
  <img src="Public/architecture.svg" alt="Architecture: an AI client reaches the EngineWire plugin inside the Unreal Editor over Streamable HTTP on port 3000, either directly (Route A) or through the Node.js stdio proxy (Route B); the plugin drives the editor APIs on the game thread" width="100%">
</p>

The **EngineWire** plugin runs inside the editor, does all the work (every editor action on the editor's game thread) and serves MCP itself. Clients reach it in one of two ways, and both get the same single tool, `unreal`:

| | 🌐 Route A · Native HTTP | 🧩 Route B · stdio |
| --- | --- | --- |
| **Path** | Client → the plugin's Streamable HTTP server at `http://127.0.0.1:3000/mcp` | Client → `unreal-engine-mcp-server` (Node.js, stdio) → the same `/mcp` |
| **Node.js** | Not needed | 20.19 or later |
| **Capability token** | The client sends it in the `X-MCP-Capability-Token` header | Read from the project, given `UE_PROJECT_PATH` |
| **Editor restarts** | The client is cut off and may need reconnecting by hand | The session stays: calls answer `NOT_CONNECTED` until the editor is back |
| **Best for** | Claude Code, Cursor, VS Code, and several clients sharing one editor | Claude Desktop, clients that only launch local commands, and long sessions across editor restarts |

Everything listens on `127.0.0.1` and requires the project's capability token unless you change it. Cloud AI apps such as ChatGPT and claude.ai, which cannot reach `127.0.0.1`, come in through [remote access](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/remote-access.md): off by default, over a built-in [OpenTunnel](https://opentunnel.xyz) tunnel or your own, with a one-time link and an OAuth sign-in per app, never the capability token.

## Quick start

The [Quick Start](https://github.com/ChiR24/Unreal_mcp/wiki/Quick-Start) page walks through this with screenshots. You need Unreal Engine 5.0 to 5.9. Installing from Fab needs nothing else; building the plugin from source needs a project with C++ code (a Blueprint-only project can install from Fab or use [prebuilt binaries](https://github.com/ChiR24/Unreal_mcp/wiki/Installation#option-c-prebuilt-binaries)).

### 1. Add the plugin

**From Fab (no compiler needed).** Get [EngineWire on Fab](https://www.fab.com/listings/9407137f-14b3-44a8-af0e-e9c6a9c9f6fc). In the Epic Games Launcher, open **Unreal Engine › Library › Fab Library**, find **EngineWire** and click **Install to Engine** for your engine version. Open your project, enable **EngineWire** in **Edit › Plugins** and restart the editor. Fab's 0.6.0 build ships with the native server off: if the status bar reads **`MCP off`**, turn on **Enable Native MCP Server** in **Edit › Project Settings › Plugins › EngineWire › Native MCP** and restart once more. Fab updates follow Epic's review, so the Fab build can trail the newest release here.

**From a release.** Download `EngineWire-plugin-<version>.zip` from the newest release on the [Releases page](https://github.com/ChiR24/Unreal_mcp/releases), and copy the folders it contains into your project:

```text
MyGame/Plugins/EngineWire/
MyGame/Plugins/EngineWireDMX/   (and the other EngineWire* folders)
```

The `EngineWire*` folders beside `EngineWire` are its 16 bridge plugins: each holds the actions that link one engine plugin (Chaos Cache, Chaos Cloth assets, Chaos Flesh, DMX, Game Features, Groom, Live Link, Mutable, nDisplay, PlanarCut, RigLogic, Texture Graph, ZoneGraph lanes and Mass lane agents, the OpenUSD reader, the USD Stage actor, Epic's Unreal MCP server; the table is under [Engine plugins](#engine-plugins)), so EngineWire itself never links a plugin your project does not use. They are off by default; `system_control enable_plugin` on that engine plugin (DMXEngine, for example) turns its bridge on too, from the next editor start. `EngineWireRuntime` is a separate, opt-in plugin for reads of, and key presses in, a running Development or Test game ([its README](https://github.com/ChiR24/Unreal_mcp/blob/dev/plugins/EngineWireRuntime/README.md)).

Or use a clone of this repository: copy the `plugins/EngineWire*/` folders, or reference the folder from your `.uproject` with `"AdditionalPluginDirectories": ["C:/Path/To/Unreal_mcp/plugins"]`. A clone does not carry the OR-Tools CP-SAT libraries the layout engine loads, so fetch them first; each download is checked against the SHA-256 pinned in `scripts/fetch-ortools.mjs` (release archives already hold them for every platform):

```bash
npm run ortools:fetch            # this machine's platform
npm run ortools:fetch -- all     # linux-x64, linux-arm64, win64-x64, mac-x64 and mac-arm64
```

Open the project and let Unreal rebuild the plugin. When it's loaded, the status bar shows **`MCP :3000 (0)`**: the plugin serves MCP on port `3000`. If you see *"Engine modules cannot be compiled at runtime"*, build the project once in Visual Studio, Rider or Xcode. More in [Installation](https://github.com/ChiR24/Unreal_mcp/wiki/Installation).

https://github.com/user-attachments/assets/d8b86ebc-4364-48c9-9781-de854bf3ef7d

<details>
<summary><b>Prebuilt binaries (Blueprint-only projects, teams)</b></summary>

<br>

Build the plugin once on a machine with the engine and a compiler, then hand out the zip. No compiler is needed on the target machine:

```bash
node scripts/package-plugin.mjs "C:/Program Files/Epic Games/UE_5.7"
```

It fetches the OR-Tools libraries for the platform it builds, checks they are in the built plugin, and writes `build/EngineWire-v<version>-UE5.7-<Platform>.zip`, where `<version>` is the plugin's `VersionName` in `EngineWire.uplugin` (currently `0.6.1-beta-c`, kept equal to the `package.json` version). Unzip it into `YourProject/Plugins/`. Binaries only work with the engine minor and platform they were built for: a 5.6 build won't load in 5.5, 5.7, 5.8 or 5.9.

</details>

### 2. Connect your client

**Route A · Native HTTP (no Node.js)**

1. **Enable Native MCP Server** is on by default (**Edit › Project Settings › Plugins › EngineWire**, port `3000`); Fab's 0.6.0 build ships with it off. A project where it is off needs it on and an editor restart.

   <img src="https://raw.githubusercontent.com/wiki/ChiR24/Unreal_mcp/assets/screenshots/settings-native-mcp.png" alt="The Native MCP section of the plugin settings, with Enable Native MCP Server ticked" width="520">

2. Read the capability token the plugin generated: `<YourProject>/Saved/MCP/capability-token`. Treat it like a password.
3. Add the server to your client and send the token in the `X-MCP-Capability-Token` header. Claude Code:

   ```bash
   claude mcp add --transport http unreal-engine http://127.0.0.1:3000/mcp --header "X-MCP-Capability-Token: <token>"
   ```

   Or in a project `.mcp.json` (Claude Code), reading the token from an environment variable:

   ```json
   {
     "mcpServers": {
       "unreal-engine": {
         "type": "http",
         "url": "http://127.0.0.1:3000/mcp",
         "headers": { "X-MCP-Capability-Token": "${UNREAL_MCP_TOKEN}" }
       }
     }
   }
   ```

   Cursor (`.cursor/mcp.json`) takes the same `url` and `headers` without `type`. VS Code, Windsurf and others: [Connecting Clients](https://github.com/ChiR24/Unreal_mcp/wiki/Connecting-Clients).

4. **Check it:** when the client connects, the count in the status bar goes up.

   <img src="https://raw.githubusercontent.com/wiki/ChiR24/Unreal_mcp/assets/screenshots/status-bar.png" alt="Unreal Editor status bar showing MCP :3000 (1): the native MCP server on port 3000 with one client session open" width="520">

**Route B · stdio (Node.js 20.19+)**

The package is a small stdio proxy in front of the same `/mcp`. A client connected straight to `/mcp` is cut off whenever the editor closes or crashes, and may have to be reconnected by hand once it is back: the editor takes a session id from before its restart back once, but a client that gave up on the server does not send it. Through the proxy, every tool call answers `NOT_CONNECTED` while the editor is down, and the first call after it is back reaches it, with no reconnect. It keeps the editor's last tool list, so a session that starts before the editor still gets the real tool (a short placeholder the first time, before any list was kept).

Add this to your client's MCP configuration, for example Claude Desktop's `claude_desktop_config.json`:

```json
{
  "mcpServers": {
    "unreal-engine": {
      "command": "npx",
      "args": ["-y", "unreal-engine-mcp-server"],
      "env": {
        "UE_PROJECT_PATH": "C:/Path/To/YourProject"
      }
    }
  }
}
```

On Windows, a client that starts servers without a shell cannot run `npx` (a batch file there): use `"command": "cmd"` with `"args": ["/c", "npx", "-y", "unreal-engine-mcp-server"]`, which is what `init` writes.

Or let the package write it (0.6.1-beta-a and later, so `@beta` until a newer release than 0.6.0 is stable): `npx unreal-engine-mcp-server@beta init claude --project C:/Path/To/YourProject` shows the entry for Claude Code's `.mcp.json` (also `cursor`, `vscode`, `gemini` and `codex`), keeping the file's other servers, and `--write` saves it. The entry it writes starts `unreal-engine-mcp-server` with no tag, which npm serves as `latest` (0.6.0): to stay on the beta, change `unreal-engine-mcp-server` in its `args` to `unreal-engine-mcp-server@beta`. `npx unreal-engine-mcp-server@beta doctor` checks Node, the token (never shown), the editor's answer and that both sides run the same version.

`UE_PROJECT_PATH` (the project folder or its `.uproject`) is how the proxy finds the capability token (`MCP_AUTOMATION_CAPABILITY_TOKEN` overrides it) and, from 0.6.1-beta-c, from the editor's `Saved/MCP/endpoint.json`, the port the editor listens on; when the editor crashes, that proxy names the call it was running. The untagged name in the example above is npm `latest` (0.6.0), which does neither: for the beta, use `unreal-engine-mcp-server@beta` in `args`. `UNREAL_MCP_URL` points it at a fixed endpoint instead and turns the endpoint file off (without either, the proxy uses `http://127.0.0.1:3000/mcp`): set it only for an editor on another machine, or with a package older than 0.6.1-beta-c when the editor is not on port 3000. Pair it with a 0.6 plugin; a 0.5.30 plugin serves its 23 separate tools instead of the `unreal` gateway, and an older one has no native server to reach.

**ChatGPT, Claude and other cloud apps (0.6.1-beta-c and later)**

They run in the cloud, so they come in through [remote access](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/remote-access.md), over a built-in [OpenTunnel](https://opentunnel.xyz) tunnel with nothing to install:

1. In the editor, open **Tools › Connect AI Apps**, tick what the app may do, make a one-time link and copy it.
2. In ChatGPT, open **Plugins › Add › Add custom MCP server**; in Claude, **Customize › Connectors › + Add › Add custom connector**. Paste the link as the server URL and keep **OAuth** as the sign-in.
3. Start a new chat, turn the plugin or connector on, and ask for editor work.

[Every step with pictures, and how it works](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/remote-access.md#set-it-up).

### 3. Try it

With the editor open, ask your assistant to *"list the actors in the current level"*, *"spawn a point light 300 units above the origin"*, or *"take a screenshot of the viewport"*. If it doesn't connect, see [Troubleshooting](https://github.com/ChiR24/Unreal_mcp/wiki/Troubleshooting).

## The `unreal` tool

Both routes expose exactly **one** MCP tool, `unreal`, with four operations (an app signed in through remote access also gets `unreal_look`, its read-only twin). Only the contract the model is about to use gets loaded, instead of hundreds of tool schemas:

| Operation | What it does |
| --- | --- |
| `search` | Finds capabilities from 2-4 plain words, such as `spawn actor` or `save level`. Every row carries a ready-to-send `nextCall`. |
| `describe` | Returns one capability's exact contract: parameters, schemas, an example, and the consent grant when one is needed |
| `execute` | Runs one capability with validated parameters and returns the data plus a receipt of what changed |
| `configure` | Enables or disables groups of internal tools; never touches the editor |

<p align="center">
  <img src="Public/gateway.svg" alt="The gateway flow: search with a query returns rows with a nextCall; describe with tool and action returns the contract; execute with params, and consent when needed, returns data and a receipt listing changes, handles and warnings" width="100%">
</p>

A typical exchange:

```json
{ "operation": "search", "query": "spawn actor" }
```

```json
{ "operation": "describe", "tool": "control_actor", "action": "spawn" }
```

```json
{
  "operation": "execute",
  "tool": "control_actor",
  "action": "spawn",
  "params": { "classPath": "/Script/Engine.PointLight", "actorName": "KeyLight", "location": [0, 0, 300] }
}
```

- **Parameters are strict.** An undeclared name is refused with `UNDECLARED_PARAMETER` and the list of allowed names. Where the gateway can name the next step (an unknown name, a refused parameter, a policy refusal, an actor that was not found), the error carries an executable `nextCall`, with `suggestions` where it has some; a consent form you declined carries neither.
- **Destructive work needs consent.** Every destructive capability, plus some risky writes, runs only with consent: the `consentGrant` from `describe`, passed back as a top-level `consent` field. A client that can show a form (MCP `2026-07-28` with `elicitation`) asks you instead when the grant is missing, and a consent window (off by default) stands in for it while it is open.
- **Names.** A call names the `tool` + `action` pair or a capability id, such as `"capability": "control_actor.spawn"`.
- **Options.** `options.expect` states what should hold after the call (`"Lamp on Table"`, `"/Game/BP_Door compiles"`), and each verdict comes back with what was found and, for a failure, the call that fixes it when one is known; `options.require` must hold before anything runs. `options.select`, `omit`, `aggregate` and `maxReplyChars` shape the reply for a small context.
- **Long calls.** A call still open at 27 s answers a receipt whose task is still running, to read later with `manage_tools get_task_result`. A client that speaks MCP tasks gets a task instead (`tasks/get` and `tasks/cancel`, plus `tasks/result` and `tasks/list` on `2025-11-25`). Tasks are kept on disk, so a restart reports them.
- **Local models.** `describe` with `grammar: "gbnf"` or `"json-schema"` returns a grammar of that capability's execute call, for llama.cpp, XGrammar, Outlines or vLLM. A model held to it cannot name an undeclared parameter, leave out a required one, or send a value of the wrong type or outside an enum. The gateway still checks every call: a few rules stay with it, such as what one variant of a family requires.

Full reference with real replies: [Using the Gateway](https://github.com/ChiR24/Unreal_mcp/wiki/Using-the-Gateway).

### Migrating from direct tool calls

The single `unreal` tool is permanent on both routes; there is no opt-out and no 23-tool listing to restore. A client that still calls a canonical tool name directly (`tools/call` with `name: "manage_asset"`, `name: "control_actor"`, …) receives a bounded, copy-paste-executable `DIRECT_TOOL_CALL_REMOVED` receipt instead of a routed call. Its `nextCall` drills exactly one level: `{ "operation": "search" }` for an unknown name, `{ "operation": "describe", "tool": "<tool>" }` when no action was given, or `{ "operation": "execute", "tool": "<tool>", "action": "<action>", "params": { ... } }` when the call already named an action. Run that `nextCall` through `unreal` to finish the migration. See [Upgrading](https://github.com/ChiR24/Unreal_mcp/wiki/Upgrading).

### Protocol versions

Both routes negotiate the MCP protocol version at `initialize`: `2025-11-25` (latest), `2025-06-18` or `2025-03-26`. A client asking for an older version is answered with `2025-11-25`. An unsupported `MCP-Protocol-Version` header on the native route gets HTTP 400. Both also serve MCP 2026-07-28 per request, with no `initialize` or session, and answer `server/discover` with it. Details: [docs/protocol.md](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/protocol.md).

<details>
<summary><b>The 23 internal tools behind <code>unreal</code></b></summary>

<br>

These route requests inside the gateway; clients never list them. More in the [Tools Reference](https://github.com/ChiR24/Unreal_mcp/wiki/Tools-Reference).

| Category | Tool | Covers |
| --- | --- | --- |
| Core | `manage_asset` | Assets and folders, materials and material graphs, textures and render targets, data tables, structs, enums, source control and asset locks, node graphs as one graph form (export, diff, apply), material and Blueprint graphs made smaller, USD, import audits, project audits in Datalog |
| Core | `manage_blueprint` | Blueprints, components, variables, event graphs, UMG widgets, layout, bindings, widget animations; why a function or variable did not run (slices); gameplay systems written as Blueprints and proved (vertical slice, wanted system, diegetic HUD, UI theme, digital twin) |
| Core | `control_actor` | Spawning, transforms, attachment, components, materials, tags, placement audits, layout style learned from a level and the props that go with one |
| Core | `control_editor` | Play-In-Editor, synthetic input, screenshots, video capture, play tests, viewport camera, undo, editor preferences, Epic's Unreal MCP status |
| Core | `manage_level` | Create, load, save, stream, import and export levels; world settings |
| Core | `system_control` | Console commands, logs, project settings, profiling and crash analysis, builds and packaging, tests, Python, C++ classes, budgets, the receipt ledger, agents sharing an editor (leases, changes, rollback, branches), ship readiness and platforms, save systems, write contracts |
| Core | `inspect` | Read and write any UObject's properties, components and class info; a spatial memory of the level; rendering and style audits; looks compared with FLIP |
| Core | `manage_tools` | Which internal tools are enabled (through `configure`), tasks, playbooks, extensions, consent windows, remote access apps |
| World | `build_environment` | Landscapes and terrain, foliage and vegetation, lights and lighting builds, sky, lighting moods and weather cycles, water, roads, buildings, interiors and city blocks, lanes and traffic, streaming prediction |
| World | `manage_level_structure` | Sublevels, World Partition, streaming, data layers, HLOD builds, volumes, dungeons and scenarios generated and proved, arena audits |
| World | `manage_geometry` | Geometry Script meshes: booleans, deformers, UVs, collision, LODs, polygon cages, subdivision surfaces, material ids, vertex-color masks; manifold checks and repair, hard-surface and sculpt passes, mesh maps, Texture Graph |
| World | `manage_pcg` | PCG graphs: create, add and connect nodes, execute; biomes |
| Gameplay | `animation_physics` | Animation Blueprints, blend spaces, montages, skeletons, Control Rig and IK, ragdolls, cloth, vehicles, destruction, Chaos caches and Flesh, grooms, Mutable, pose search, facial animation, rigs, skin weights, flight, physics puzzles |
| Gameplay | `manage_character` | Character Blueprints, movement, MetaHuman, gameplay cameras |
| Gameplay | `manage_combat` | Weapons, projectiles, hit detection, combat feel, weapon handling, boss encounters |
| Gameplay | `manage_effect` | Niagara systems, emitters and modules (HLSL modules too), debug shapes, sparse volumes, vertex animation, juice |
| Gameplay | `manage_gas` | Gameplay Ability System: abilities, attributes, effects, tags, live state and audits |
| Gameplay | `manage_ai` | AI controllers, Behavior Trees, EQS, State Trees, Smart Objects, perception, navigation; reachability and lock-and-key proofs, flow fields, racing lines, crowds, squads, stealth, companions, bot play tests |
| Gameplay | `manage_inventory` | Items, loot tables, crafting recipes, economy audits |
| Gameplay | `manage_interaction` | Doors and other interactables, dialogue |
| Utility | `manage_audio` | Sounds, audio components, Sound Cues, MetaSounds, attenuation, mixes, concurrency |
| Utility | `manage_sequence` | Level Sequences, Movie Render Queue, media, Take Recorder, replays, nDisplay, DMX, Live Link, photo mode |
| Utility | `manage_networking` | Replication, RPCs, sessions, game framework classes, Enhanced Input, Iris, lag compensation and rollback, online services, hotfixes |

</details>

## Configuration

Most setups touch one setting: `UE_PROJECT_PATH` for Route B; Route A needs none. Everything is listed on the [Configuration](https://github.com/ChiR24/Unreal_mcp/wiki/Configuration) page.

**Plugin settings** (Project Settings › Plugins › EngineWire, saved in `Config/DefaultGame.ini`):

| Setting | Default | |
| --- | --- | --- |
| Enable Native MCP Server | on | Serve MCP over HTTP at `/mcp` (both routes use it) |
| Native MCP Port | `3000` | The `MCP_NATIVE_PORT` environment variable of the editor process overrides it. `0` gives the project a port of its own (49152-65535); the editor writes the port it bound to `Saved/MCP/endpoint.json` |
| Always Listen | off | Start the plugin's WebSocket listener when the editor starts, for a client of that protocol (such as another plugin's client of its own actions); neither route uses it |
| Listen Ports | `8090,8091` | The WebSocket listener's ports |
| Require Capability Token | on | Both routes refuse clients without the token |
| Allow Non Loopback | off | Let the WebSocket listener bind a LAN **Listen Host** (it also needs **Require Capability Token** and **Enable Tls**). **Listen Host** applies to the native server too, which never leaves this machine: with a LAN host it falls back to `127.0.0.1` while this setting is off, and with it on it does not start, so nothing answers on its port. Keep **Listen Host** on loopback to use native MCP, and reach it from another machine through an SSH tunnel or a TLS proxy. See [Security](https://github.com/ChiR24/Unreal_mcp/wiki/Security#lan-access). |
| Use Epic's Unreal MCP | off | Work with Epic's own Unreal MCP (UE 5.8 and later): Epic's editor toolsets in EngineWire's catalog, and an EngineWire toolset in Epic's Toolset Registry (with **EngineWire Toolset Profile**). Off, the two servers stay apart. Takes effect at once. The editor's `ENGINEWIRE_EPIC_MCP` environment variable (`1` or `0`) overrides it |
| Scoped Capability Tokens | none | More tokens, each held to some scopes (read, write, destructive), folders and projects, with per-minute quotas: one per agent, or one for a client that should only look. A caller held to folders sees and changes only what lies inside them |
| Allow Consent Windows | off | Let the consent form allow a capability under one folder for a few calls or minutes (never elevated consent or Admin); by default the editor asks you to confirm each window |
| Trusted Extension Providers | empty | Plugins whose capabilities may join the catalog ([Extending the plugin](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/editor-plugin-extension.md#capabilities-from-another-plugin)) |
| Record Write Traces / Check Write Contracts | off / on | Under **EngineWire Write Contracts**: record each write's observation for `system_control mine_write_contracts`, and judge each write against the contracts mined for it (`CONTRACT_VIOLATED`) |

**Environment variables** (Route B only, in the client's `env` block):

| Variable | Default | |
| --- | --- | --- |
| `UE_PROJECT_PATH` | unset | Project folder or `.uproject`; used to find the token |
| `MCP_AUTOMATION_CAPABILITY_TOKEN` | read from the token file | Token to present, when the proxy can't read the project folder, or when you typed your own **Capability Token** into the plugin's settings (the proxy reads the file, not the settings) |
| `UNREAL_MCP_URL` | `http://127.0.0.1:3000/mcp` (from 0.6.1-beta-c, the port in `Saved/MCP/endpoint.json` first) | A fixed `/mcp` endpoint; from 0.6.1-beta-c, setting it turns the endpoint file off |
| `UNREAL_MCP_ALLOW_REMOTE_TOKEN` | unset | From 0.6.1-beta-a: `1` sends the token to an endpoint on another machine, over plain HTTP; without it the proxy sends it only to this machine |
| `UNREAL_MCP_PROXY_CACHE` | a file under the user's cache folder | Where the proxy keeps the editor's last tool list, so a session that starts before the editor still gets the real tool |
| `LOG_LEVEL` | `info` | `debug`, `info`, `warn` or `error`; logs go to stderr |

## Security

- **Local by default.** Both routes listen on `127.0.0.1` only. The native server never binds off-loopback: it has no TLS, so reach it from another machine through an SSH tunnel (`ssh -L 3000:127.0.0.1:3000`) or a TLS proxy. The WebSocket bridge binds a LAN address only with **Allow Non Loopback**, **Require Capability Token** and **Enable Tls** all on. The proxy sends the token to another machine only with `UNREAL_MCP_ALLOW_REMOTE_TOKEN=1`.
- **Capability token.** Generated per project at `<Project>/Saved/MCP/capability-token` (a value typed into **Capability Token** overrides it) and compared in constant time. Delete the file and restart the editor to rotate it.
- **Consent for destructive work.** Deletes and some other writes need a per-call consent grant, which the plugin checks itself.
- **Scoped tokens.** A token can be held to some scopes, folders and projects: a caller held to folders is judged by what each value names, and what it changed, saw or is told outside them is undone or withheld.
- **Remote access** for cloud AI apps is off by default; each app signs in with OAuth and gets only what you allowed it, never `admin`, Python, C++ or a build.
- **Receipt ledger.** Every `execute` through the gateway that reaches the editor, and every one the policy refuses, is kept in a tamper-evident log (`Saved/EngineWire/Ledger/receipts.log`) that holds no parameter values. Each result names its entry and the log's root in `_meta` (`dev.enginewire/ledger`), where a client can keep them as proof and a model does not read them. A result-page continuation refused by its scope check is not recorded, and because a failed append does not fail or roll back the call, an append failure can also leave a call unrecorded.
- **Guard rails.** Asset paths are limited to `/Game`, `/Engine`, `/Script`, `/Temp` and `/Niagara`, and a content path may also sit under any content root the editor has mounted (a plugin's or a pack's); a file the plugin opens on disk is resolved inside the project folder, never under a content mount; console commands that chain or quit the editor are blocked; automation cannot change the plugin's own settings.

Details: [Security](https://github.com/ChiR24/Unreal_mcp/wiki/Security). Please report vulnerabilities privately through [GitHub security advisories](https://github.com/ChiR24/Unreal_mcp/security/advisories/new).

## Engine plugins

The plugin declares its engine-plugin dependencies, so Unreal enables them together with it.

<details>
<summary><b>Required (always enabled with the bridge)</b></summary>

<br>

| Plugin | Used for |
| --- | --- |
| **Python Editor Script Plugin** | Python-backed editor automation, `system_control` Python execution |
| **Editor Scripting Utilities** | Asset and actor subsystem operations |
| **Niagara** | Visual effects |
| **Gameplay Abilities** | `manage_gas` |
| **Smart Objects** | AI smart objects |
| **Movie Render Pipeline**, **Movie Pipeline Mask Render Pass**, **Takes** | `manage_sequence`: Movie Render Queue and Take Recorder |
| **MetaSound** | `manage_audio`: MetaSound authoring |

</details>

<details>
<summary><b>Optional (used when present, skipped when not)</b></summary>

<br>

| Plugin | Used for |
| --- | --- |
| **Level Sequence Editor**, **Electra Player** (with its VPx and Opus decoders) | `manage_sequence`: Sequencer, media playback |
| **Control Rig**, **RigVM**, **IK Rig**, **Animation Data** | `animation_physics`: Control Rig and IK |
| **Chaos Vehicles**, **Chaos Cloth** | `animation_physics`: vehicles and cloth |
| **Niagara Editor** | `manage_effect`: Niagara authoring |
| **Behavior Tree Editor**, **Environment Query Editor**, **StateTree**, **Gameplay State Tree**, **Mass Gameplay** | `manage_ai` |
| **Geometry Scripting**, **Geometry Processing**, **Mesh Modeling Toolset**, **Procedural Mesh Component** | `manage_geometry` (Catmull-Clark, Loop and bilinear subdivision need Mesh Modeling Toolset) |
| **PCG** | `manage_pcg`, through the `EngineWirePCG` module, which loads only where the PCG plugin is on |
| **Game Features** | `system_control`: game feature plugins (listed, activated, made with `create_plugin`) through the `EngineWireGameFeatures` bridge plugin, which `enable_plugin GameFeatures` turns on with Game Features (EngineWire never turns it on) |
| **Data Registry** | `manage_asset`: data registries listed, read and made over data tables, by reflection when the project itself enables Data Registry (EngineWire never turns it on) |
| **Synthesis** | `manage_audio`: source effect presets |
| **Enhanced Input**, **Online Subsystem**, **Online Subsystem Utils** | `manage_networking`: input mappings, sessions |
| **Interchange**, **Interchange OpenUSD**, **Data Validation** | Import/export, validation (`lint_blueprint`'s rules as a validator) |
| **Fab**, **Bridge** | Fab asset library access (optional `EngineWireFab` module) |

Other engine plugins (Water, Iris, Online Services, Chooser, Pose Search, Model View ViewModel and more) are reached by reflection, so EngineWire does not list them: an action whose plugin is off is refused with a code that names it (`WATER_PLUGIN_NOT_ENABLED`, `IRIS_NOT_BUILT`, ...), or reads unavailable when the classes it reaches are not there (`FEATURE_UNAVAILABLE`: Chooser, Pose Search, Model View ViewModel).

</details>

<details>
<summary><b>Bridge plugins (off until <code>enable_plugin</code> turns on their engine plugin)</b></summary>

<br>

| Bridge | Engine plugin | Used for |
| --- | --- | --- |
| `EngineWireChaosCache` | Chaos Caching | `record_sim_cache`, `verify_sim_cache`, `compare_sim_cache` |
| `EngineWireCloth` | Chaos Cloth Asset, Chaos Cloth, Chaos Cloth Asset Dataflow Nodes | `make_cloth_asset`, `make_cloth_dataflow` and their checks |
| `EngineWireDMX` | DMX Engine, DMX Protocol | `patch_dmx_fixtures`, `verify_dmx_library` |
| `EngineWireEpicMcp` | Model Context Protocol, Toolset Registry (UE 5.8 and later) | An EngineWire toolset in Epic's Toolset Registry |
| `EngineWireFlesh` | Chaos Flesh, Tet Meshing | `make_flesh_asset`, `verify_flesh_asset` |
| `EngineWireGameFeatures` | Game Features | Game feature plugins: listed, activated, made with `create_plugin` |
| `EngineWireGroom` | Hair Strands | `make_groom`, `bind_groom`, `verify_groom` |
| `EngineWireLiveLink` | Live Link | `bind_live_link_subject`, `verify_live_link` |
| `EngineWireMutable` | Mutable | `make_customizable_object`, `verify_customizable_object` |
| `EngineWireNDisplay` | nDisplay | `make_ndisplay_config`, `verify_ndisplay_config` |
| `EngineWirePlanarCut` | Planar Cut | The Voronoi cuts `make_destructible` makes (without it a call asking for cells, the default, is refused `PLANARCUT_NOT_BUILT`; `cells` 0 keeps each piece whole) |
| `EngineWireRigLogic` | RigLogic, DNA Calib, MetaHuman SDK, MetaHuman Core Tech | `compile_rig_profile`, `verify_rig_performance`, and `process_face_performance` (which also needs MetaHuman Animator) |
| `EngineWireTextureGraph` | Texture Graph | `compile_texture_graph` |
| `EngineWireUSD` | USD Core | `verify_usd` (the OpenUSD reader) |
| `EngineWireUSDStage` | USD Importer | `open_usd_stage`, `sync_usd_stage` |
| `EngineWireZoneGraph` | ZoneGraph (Mass for the agents) | `build_lane_graph`, `verify_lane_graph`, `simulate_traffic`, `populate_lanes`, `verify_lane_agents` |

While a bridge is off, its actions answer `<NAME>_NOT_BUILT` (`DMX_NOT_BUILT` for `EngineWireDMX`), or `<PLUGIN>_PLUGIN_NOT_ENABLED` first where the engine plugin itself is off. The game feature actions answer `GAME_FEATURES_DISABLED` instead, and the Epic MCP bridge has no action of its own: it registers EngineWire's toolset with Epic's server.

</details>

The plugin targets every Unreal Engine minor from 5.0 to 5.9. If it fails to build on yours, please [open an issue](https://github.com/ChiR24/Unreal_mcp/issues/new/choose) with the build log.

## Docker

The image runs the stdio proxy. It has to reach the editor's `/mcp` on `127.0.0.1:3000`, so use host networking (Linux), and pass the token because the container can't read your project folder:

```bash
docker build -t unreal-mcp .
docker run -i --rm --network host -e MCP_AUTOMATION_CAPABILITY_TOKEN=<token> unreal-mcp
```

Use `-i` without `-t`: a TTY corrupts the MCP stream on stdout.

## Documentation

| | |
| --- | --- |
| 📖 [Wiki](https://github.com/ChiR24/Unreal_mcp/wiki) | Quick Start, Installation, Connecting Clients, Using the Gateway, Configuration, Security, Troubleshooting, FAQ, Upgrading |
| 📋 [Action Reference](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/action-reference.generated.md) | Every capability with its effect, scope and consent, generated from the capability records |
| 🔌 [Gateway client guide](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/gateway-client-guide.md) | The gateway contract, with the source file behind each claim |
| 📡 [Protocol](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/protocol.md) | Transports, version negotiation, cancellation |
| 🔐 [Security and receipts](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/security-and-receipts.md) | Scopes, consent, path gating, idempotency, refusal codes |
| ☁️ [Remote access](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/remote-access.md) | ChatGPT, claude.ai and other cloud AI apps, through an [OpenTunnel](https://opentunnel.xyz) tunnel or your own, with an OAuth sign-in |
| 🧪 [Testing guide](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/testing-guide.md) | Test suites and how to add cases |
| 🧩 [Extending the plugin](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/editor-plugin-extension.md) | Adding an editor action: record, handler, route and tests, plus the rules for plugin code |
| 🗺️ [Roadmap](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/Roadmap.md) | Development roadmap |
| 📝 [Changelog](https://github.com/ChiR24/Unreal_mcp/blob/dev/CHANGELOG.md) | What changed in each release |

## Development

```bash
npm install                # also generates the TypeScript registry and the gateway manifest (npm run generate)
npm run build              # clean + compile TypeScript to dist/
npm run dev                # run from source with ts-node
npm run lint               # ESLint (CI fails on any warning)
npm run type-check         # tsc --noEmit, sources and tests
npm run test:unit          # Vitest unit tests (no Unreal required)
npm run test:params        # strict parameter audit
npm run registry:generate  # capability records -> generated contracts, native shards, action reference
npm run registry:check     # fail if generated artifacts drift
npm run manifest:check     # fail if the gateway manifest drifts
npm run eval:check         # search-ranking corpus
npm run tiers:check        # module tier rules (no pack depends on another, none links an optional plugin unguarded)
npm run version:check      # all version sources agree
npm run ortools:fetch      # the OR-Tools CP-SAT libraries a source build loads
npm test                   # integration suite (needs a live Unreal Editor serving /mcp)
```

The capability records in `src/tools/catalog/capabilities/records/` are the single source of truth; the generated registry, the gateway manifest, the plugin's `MCP/Generated/` shards and the action reference are generated from them (the console policy header has its own rules file). Never hand-edit generated files. How to add a capability: [Development](https://github.com/ChiR24/Unreal_mcp/wiki/Development) and [Extending the plugin](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/editor-plugin-extension.md).

**CI** runs on pushes and pull requests to `main` and `dev`, in order: ESLint (`npx eslint . --max-warnings=0`), type-check, unit tests, `registry:check`, `manifest:check`, `headers:check`, the OR-Tools pins for every platform, `tiers:check`, the strict parameter audit (`test:params`) and `eval:check`. A separate job runs a blocking runtime dependency audit (`npm audit --omit=dev --audit-level=moderate`) and an informational full-tree audit. A Node 20.19 / 26 matrix adds `build`. Plugin packaging runs only where the repository names an Unreal Engine root, and the live integration suite only where it also names a self-hosted runner that owns an editor, because CI runners don't ship an engine. Release archives exclude `Binaries/`, `Intermediate/` and `Saved/`.

## Community

| | |
| --- | --- |
| 💬 [Discussions](https://github.com/ChiR24/Unreal_mcp/discussions) | Questions, ideas, show and tell |
| 🐞 [Issues](https://github.com/ChiR24/Unreal_mcp/issues/new/choose) | Bug reports and feature requests |
| 🗺️ [Project board](https://github.com/users/ChiR24/projects/3) | Roadmap progress and priorities |

**Contributing:** keep pull requests small and focused, with a [Conventional Commits](https://www.conventionalcommits.org/) title; include reproduction steps for bugs; follow the existing code style. See [CONTRIBUTING.md](https://github.com/ChiR24/Unreal_mcp/blob/dev/CONTRIBUTING.md).

## License

MIT. See [LICENSE](https://github.com/ChiR24/Unreal_mcp/blob/dev/LICENSE).
