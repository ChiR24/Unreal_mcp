# EngineWire

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/license/MIT)
[![Unreal Engine](https://img.shields.io/badge/Unreal%20Engine-5.0--5.9-orange)](https://www.unrealengine.com/)
[![GitHub](https://img.shields.io/badge/GitHub-ChiR24/Unreal__mcp-blueviolet?logo=github)](https://github.com/ChiR24/Unreal_mcp)

EngineWire lets MCP clients drive Unreal Editor through one local tool, `unreal`. The plugin runs editor actions on the game thread. This guide follows `dev`, including [changes since the last release](CHANGELOG.md).

Local clients connect in either of two ways:

- **Native HTTP:** the plugin's own Streamable HTTP server at `http://127.0.0.1:3000/mcp`. No Node.js.
- **stdio:** the `unreal-engine-mcp-server` Node.js package, a stdio proxy that relays to the same `/mcp` server.

📖 Full documentation: the [wiki](https://github.com/ChiR24/Unreal_mcp/wiki), starting with [Quick Start](https://github.com/ChiR24/Unreal_mcp/wiki/Quick-Start).

---

## Features

| Area | Capabilities |
|------|-------------|
| **Levels and actors** | Spawn, place, attach and inspect actors, in batches; load, stream and save levels |
| **Blueprints and UI** | Blueprints, variables, components and whole event graphs; UMG widgets with preview images |
| **Materials and worlds** | Material graphs and instances, textures, lighting, landscapes, foliage, Niagara, PCG |
| **Gameplay** | Characters, animation, Control Rig, Gameplay Ability System, AI (Behavior Trees, State Trees, EQS), Enhanced Input, networking |
| **Cinematics and audio** | Level Sequences, cameras, Movie Render Queue, Take Recorder, Sound Cues, MetaSounds |
| **Play and verify** | Play-In-Editor with synthetic input, runs judged as they play, video capture, screenshots, logs, profiling, Python, packaging |
| **Build it, then prove it** | Levels proved reachable and finishable, dungeons solved so they can be played, buildings, interiors and lighting moods judged by matching audits, play tests kept from what a call expects |
| **Engines inside** | A Datalog engine, an e-graph, OR-Tools CP-SAT, the clingo answer set solver and a spatial core over Manifold |
| **Agents and evidence** | Several agents in one editor (leases, per-agent rollback, branches), a tamper-evident receipt ledger, long calls as MCP tasks |

The full list is the generated [Action Reference](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/action-reference.generated.md).

---

## Requirements

- **Unreal Engine** 5.0 to 5.9
- **Platforms:** Win64, macOS and Linux editors. The plugin is editor-only and never ships in a packaged game.
- **A project with C++ code** to build the plugin from source. Installing from [Fab](https://www.fab.com/listings/9407137f-14b3-44a8-af0e-e9c6a9c9f6fc) or from [prebuilt binaries](https://github.com/ChiR24/Unreal_mcp/wiki/Installation#option-c-prebuilt-binaries) needs no compiler and works in Blueprint-only projects.
- **Node.js 20.19+**, only for the stdio route

---

## Installation

### Install from Fab

1. Get [EngineWire on Fab](https://www.fab.com/listings/9407137f-14b3-44a8-af0e-e9c6a9c9f6fc), then open the Epic Games Launcher.
2. In **Unreal Engine › Library › Fab Library**, find **EngineWire** and click **Install to Engine** for your engine version.
3. Open your project: EngineWire is enabled by default (turn it off in **Edit › Plugins** for a project that should not load it, and restart the editor). Fab installs it as an engine plugin, so there is nothing to copy into the project.
4. Fab's 0.6.0 build ships with the native server off: if the status bar reads **`MCP off`**, turn on **Enable Native MCP Server** in **Edit › Project Settings › Plugins › EngineWire › Native MCP**, and restart the editor once more.

Fab updates follow Epic's review, so the Fab build can trail the newest [release](https://github.com/ChiR24/Unreal_mcp/releases).

### Install from source

**Upgrading:** `EngineWireGroom` and `EngineWirePlanarCut` are now modules inside `EngineWire`. With the editor closed, back up the `.uproject`, remove the old bridge entries from its `Plugins` list and move the old sibling folders outside plugin search paths before rebuilding. Keep Unreal's own `HairStrands` and `PlanarCut` plugins. Rebuild any other bridges with the same version of EngineWire.

1. Copy this `EngineWire` folder into your project, with the `EngineWire*` bridge plugin folders that come beside it (each holds the actions that link one optional engine plugin, and stays off until `system_control enable_plugin` turns that engine plugin on and the editor restarts):

   ```text
   YourProject/Plugins/EngineWire/
   YourProject/Plugins/EngineWireDMX/   (and the other EngineWire* folders)
   ```

   Using a clone of the repository instead? You can reference the plugins in place, so `git pull` updates them, by adding the repository's `plugins` folder to your `.uproject`:

   ```json
   "AdditionalPluginDirectories": ["C:/Path/To/Unreal_mcp/plugins"]
   ```

   A clone does not carry the OR-Tools CP-SAT libraries the layout engine loads: run `npm run ortools:fetch` in it first (release archives already hold them).

2. Open the project. When Unreal asks to rebuild the missing modules, answer **Yes**. If it says *"Engine modules cannot be compiled at runtime"*, generate project files (right-click the `.uproject`), build the Editor target once in Visual Studio, Rider or Xcode, and reopen.
3. Check the status bar at the bottom-right of the level editor: **`MCP :3000 (0)`** means the plugin is loaded and serving MCP on port `3000`; **`MCP off`** means it is loaded with the native server off.

The plugin declares the engine plugins it uses, so Unreal enables them with it:

- **Always enabled:** Python Editor Script Plugin, Editor Scripting Utilities, Niagara, Gameplay Abilities, Smart Objects, MetaSound, Movie Render Queue and its Additional Render Passes, Takes
- **Optional**, used when present: Sequencer, Control Rig, IK Rig, Niagara Editor, Behavior Tree and EQS editors, StateTree, Enhanced Input, Geometry Scripting, PCG, Interchange, Online Subsystem, Fab and others. The full table is in [Installation](https://github.com/ChiR24/Unreal_mcp/wiki/Installation#engine-plugins-it-uses).

A capability whose engine plugin is missing returns an error naming it; everything else keeps working.

---

## Connect a client

### Route A: native HTTP (no Node.js)

1. The server is on by default, on port `3000`: the status bar reads **`MCP :3000 (0)`**. If it reads **`MCP off`**, click it, turn on the switch at the top of the page that opens, and restart the editor.
2. On the same page, **Copy for Claude Code** gives the command to run once in your project folder, and **Copy for Cursor and others** the entry for your client's MCP configuration, with the port and the token filled in. The next steps do it by hand.
3. Read the capability token the plugin generated at `<YourProject>/Saved/MCP/capability-token`. Treat it like a password.
4. Add the server to your client, sending the token in the `X-MCP-Capability-Token` header.

   **Claude Code:**

   ```bash
   claude mcp add --transport http unreal-engine http://127.0.0.1:3000/mcp --header "X-MCP-Capability-Token: <token>"
   ```

   **Cursor**, now Grok Build (`.cursor/mcp.json`):

   ```json
   {
     "mcpServers": {
       "unreal-engine": {
         "url": "http://127.0.0.1:3000/mcp",
         "headers": { "X-MCP-Capability-Token": "<token>" }
       }
     }
   }
   ```

   Other clients: [Connecting Clients](https://github.com/ChiR24/Unreal_mcp/wiki/Connecting-Clients).

5. When the client connects, the count in the status bar goes up: **`MCP :3000 (1)`**.

### Route B: stdio (Node.js)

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

`UE_PROJECT_PATH` points to the project folder or its `.uproject`. The proxy reads the token there unless `MCP_AUTOMATION_CAPABILITY_TOKEN` is set. From 0.6.1-beta-c the proxy also reads the editor's port from `Saved/MCP/endpoint.json`. Older proxies use port `3000` by default. For a different port, set `UNREAL_MCP_URL` to the full address, including `/mcp`. A fixed address overrides discovery. Use a 0.6 or newer plugin for the `unreal` gateway.

### Cloud AI apps

Remote access lists `unreal` and `unreal_look`. The latter runs only actions classified as `read`; parameters can still require additional permissions. Local clients see only `unreal`.

ChatGPT, claude.ai and other apps that run in the cloud cannot reach `127.0.0.1`. The card **In the cloud** in Project Settings › Plugins › EngineWire (**Tools › Connect AI Apps** opens it) gives the editor a public https address through a built-in tunnel ([OpenTunnel](https://opentunnel.xyz), nothing to install) and makes a one-time link per app; remote access is off by default. A saved project setting needs a local switch on this machine. To enable it for one run only, use **Allow Remote Clients For This Run** or supply `ENGINEWIRE_REMOTE_URL` at launch. A remote app never gets `admin`, Python, C++ or a build. Paste the link in ChatGPT under **Plugins › Add › Add custom MCP server**, or in Claude under **Customize › Connectors › + Add › Add custom connector**, with OAuth as the sign-in. [Remote access](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/remote-access.md) has every step with pictures.

### Try it

With the editor open, ask your assistant to *"list the actors in the current level"* or *"spawn a point light 300 units above the origin"*.

---

## The `unreal` tool

Both routes expose the same single tool with four operations: `search` finds capabilities from a few plain words, `describe` returns one capability's exact contract, `execute` runs it, and `configure` enables or disables groups of internal tools. Only the contract the model is about to use gets loaded, instead of hundreds of tool schemas. A direct `tools/call` to one of the 0.5 tool names returns `DIRECT_TOOL_CALL_REMOVED` with a `nextCall` that runs the same request through `unreal`.

Both routes negotiate MCP protocol versions `2025-11-25`, `2025-06-18` and `2025-03-26`; a client asking for an older one is answered with `2025-11-25`. Details: [Using the Gateway](https://github.com/ChiR24/Unreal_mcp/wiki/Using-the-Gateway) and [protocol.md](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/protocol.md).

---

## Configuration

### Plugin settings

**Edit › Project Settings › Plugins › EngineWire**, saved in `Config/DefaultGame.ini`. The first line switches EngineWire on and off, a card each connects apps on this computer and in the cloud, and **Notes for your AI** tells every app about your project. Every other setting is under **Advanced**, which most projects never need. The editor says so when a change needs a restart.

| Setting | Default | |
|---------|---------|---|
| **Enable Native MCP Server** | on (off in Fab's 0.6.0 build) | The switch in the first line: serve MCP over Streamable HTTP at `/mcp`; both routes use it |
| **Native MCP Port** | `3000` | Must differ from the WebSocket ports. The `MCP_NATIVE_PORT` environment variable of the editor process overrides it, for example to run several editors at once: an editor does not share a port another one listens on, it says so and serves no client. `0` gives the project a port of its own (49152-65535, from its path; the next free one when taken). Whatever the port, the editor writes it to `Saved/MCP/endpoint.json` once it listens. |
| **Load All Tools on Start** | on | When off, only the `core` internal tools start enabled; `configure` can enable the rest |
| **Notes for your AI** | empty | What every AI app should know about your project, in the instructions it receives when it connects, ahead of the default rules; keep it short, some clients cut the whole at about 2,000 characters |
| **Listen Host** | `127.0.0.1` | Bind address for both listeners |
| **Always Listen** | off | Start the WebSocket listener when the editor starts, for a client of that protocol (`bridge_hello`, then `automation_request`), such as another plugin's client of actions it registered with `RegisterHandler`; neither route uses it |
| **Listen Ports** | `8090,8091` | The WebSocket listener's ports; one that another program has is tried for half a minute, then not again until the editor is started again |
| **Require Capability Token** | on | Both routes refuse clients without the token |
| **Capability Token** | empty | Your own token; the stdio proxy does not read the settings, so give it the same value as `MCP_AUTOMATION_CAPABILITY_TOKEN`. When empty, the plugin generates one in `Saved/MCP/capability-token`. |
| **Allow Non Loopback** | off | Let the WebSocket listener bind a LAN **Listen Host** (with **Require Capability Token** and **Enable Tls** on). The native server never leaves this machine: with a LAN **Listen Host** it falls back to `127.0.0.1` while this is off and does not start while it is on, so keep **Listen Host** on loopback to use native MCP |
| **Enable TLS** | off | `wss://` for the WebSocket listener, from PEM certificate and key files. UE 5.7 and later; on earlier engines a TLS listener refuses every connection |
| **Max Client Requests / Tool Calls Per Minute** | `600` / `120` | Native HTTP limits per client, not per session: a client's sessions share one count, and an app signed in through remote access has one count for all its sessions; `0` disables |
| **Max Messages / Automation Requests Per Minute** | `0` (off) | WebSocket limits per client |
| **Scoped Capability Tokens** | none | More tokens, each held to some scopes (read, write, destructive), folders and projects, with per-minute quotas; a caller held to folders sees and changes only what lies inside them |
| **Allow Consent Windows** | off | Let the consent form allow a capability under one folder for a few calls or minutes (never elevated consent or Admin), confirmed in the editor by default |
| **Trusted Extension Providers** | empty | Plugins whose capabilities may join the catalog |
| **Use Epic's Unreal MCP** | off | Epic's editor toolsets in EngineWire's catalog, and, with the EngineWireEpicMcp bridge on and **EngineWire Toolset Profile** naming a scoped-token profile, an EngineWire toolset in Epic's Toolset Registry (UE 5.8 and later; `ENGINEWIRE_EPIC_MCP` overrides it). Takes effect at once |

Every setting, including the Movie Render Queue and Take Recorder limits: [Configuration](https://github.com/ChiR24/Unreal_mcp/wiki/Configuration).

### stdio server environment variables

| Variable | Default | |
|----------|---------|---|
| `UE_PROJECT_PATH` | unset | Project folder or `.uproject`; used to find the token and, from 0.6.1-beta-c, the endpoint file |
| `MCP_AUTOMATION_CAPABILITY_TOKEN` | read from the token file | Token to present, when the server can't read the project folder, or when you typed your own **Capability Token** into the settings |
| `UNREAL_MCP_URL` | unset | A fixed `/mcp` endpoint overrides project discovery. Leave unset to use the project's endpoint file, with port `3000` as the fallback when there is no usable file |
| `UNREAL_MCP_PROXY_CACHE` | per-port file in the user's cache directory | Override the file used to cache the tool listing, capabilities and server instructions |
| `UNREAL_MCP_ALLOW_REMOTE_TOKEN` | unset | From 0.6.1-beta-a: `1` sends the token to an endpoint on another machine, over plain HTTP |
| `LOG_LEVEL` | `info` | `debug`, `info`, `warn` or `error`; logs go to stderr |

---

## Security

- **Loopback by default.** Both listeners, the native HTTP server and the WebSocket bridge (which starts only with **Always Listen**), bind `127.0.0.1`. The native HTTP server never binds off-loopback: it has no TLS, so a remote client comes in through an SSH tunnel or a TLS proxy. The WebSocket bridge binds a LAN address only with **Allow Non Loopback**, **Require Capability Token** and **Enable Tls** all on. Remote access for cloud AI apps is off until you switch it on.
- **Capability token, on by default.** The plugin generates a random 32-byte token per project at `<Project>/Saved/MCP/capability-token` and compares it in constant time on both routes. A token typed into **Capability Token** overrides the file. To rotate a generated token, close the editor, delete the file and reopen the project. Replace a manually set token in settings instead. Scoped tokens hold a caller to some scopes, folders and projects.
- **Consent.** `describe` shows what the action and its parameters require. A grant is single-use. For `run_script`, list the steps that need consent in `destructive`; one elevated grant covers that list.
- **Receipt ledger.** Every `execute` through the gateway that reaches the editor, and every one the policy refuses, is kept in a tamper-evident log under `Saved/EngineWire/Ledger` that holds no parameter values. A failed append does not fail the call, so a call can go unrecorded when the log cannot be written.
- **Guard rails.** Asset paths are limited to `/Game`, `/Engine`, `/Script`, `/Temp`, `/Niagara` and the content mounts the editor reports; console commands that chain or quit the editor are blocked; file paths are checked for traversal, and for symbolic-link components wherever the shared project-file resolver takes them; automation cannot change the plugin's own settings.
- **TLS** for the WebSocket listener, and **rate limits** on both routes.

Local file paths are checked for traversal and symbolic-link components when accepted and again immediately before media open or render start. The trusted boundary is the editor's operating-system user: a process that can change that user's project files is already able to alter editor inputs, and is outside the threat model of a remote client.

More: [Security](https://github.com/ChiR24/Unreal_mcp/wiki/Security). Report vulnerabilities privately through [GitHub security advisories](https://github.com/ChiR24/Unreal_mcp/security/advisories/new).

---

## Troubleshooting

| Symptom | Fix |
|---------|-----|
| *"Plugin 'EngineWire' failed to load"* on the very first open | Close the editor and open the project again. It loads once the first build has finished. |
| *"Engine modules cannot be compiled at runtime"* | Build the Editor target once in your IDE, then reopen the project |
| Status bar reads **`MCP off`** | The native HTTP server is off (Fab's 0.6.0 build ships that way): tick **Enable Native MCP Server** and restart the editor |
| **401** from the native server | The `X-MCP-Capability-Token` header is missing or wrong. Copy `Saved/MCP/capability-token` again, without a trailing newline. |
| stdio server answers `NOT_CONNECTED` or `TOKEN_REFUSED` | `NOT_CONNECTED`: keep the editor open with the plugin loaded and the native server on. `TOKEN_REFUSED` (before 0.6.1-beta-c, `NOT_CONNECTED` ending in `initialize answered HTTP 401`): the editor refused the token the server sent; point `UE_PROJECT_PATH` at the open project |
| Build errors after an update | Close the editor, delete the plugin's `Binaries/` and `Intermediate/` folders, regenerate project files and rebuild |

More cases: [Troubleshooting](https://github.com/ChiR24/Unreal_mcp/wiki/Troubleshooting).

### Python execution crash recovery

`execute_python` writes temporary files to `<Project>/Saved/Temp/MCP_Python/` for each run:

- `mcp_exec_<executionId>.py`: the generated wrapper script
- `code_<executionId>.py`: the submitted code (inline `code` parameter only)
- `output_<executionId>.txt`, `error_<executionId>.txt`, `status_<executionId>.txt`: the captured streams

They are removed after a normal run. If the editor dies during a run (for example an engine assertion in native code called from Python), they stay behind. To find the script that was running, look in the editor log for the line written **before** execution starts:

```text
LogEngineWireSubsystem: execute_python begin: executionId=<guid> requestId=<id> origin=WebSocket mode=ExecuteFile scope=Private codeSha256=<sha256> codePath=<path> wrapperPath=<path>
```

`executionId` matches the leftover file names, and `codeSha256` identifies the code without logging it. Delete the leftovers from `Saved/Temp/MCP_Python/` once you're done.

---

## Fab Technical Information

Tools & Plugins
---------------------
- **Features:** Editor automation bridge for Model Context Protocol clients. Includes a native MCP Streamable HTTP server (the optional Node.js stdio server is a proxy in front of it), a WebSocket listener, a single gateway tool with search, describe, execute and configure, asset/actor/editor/level automation, Blueprint and graph authoring, Niagara/material/audio/AI/PCG/Sequencer helpers, project and system controls, and security settings for loopback binding, capability tokens, consent, TLS and rate limits.
- **Code Modules (21, all Editor):** `EngineWireGroom` and `EngineWirePlanarCut` (optional adapters for HairStrands and PlanarCut; PlanarCut is Beta in UE 5.8); `EngineWire` (the core: native MCP server, gateway, security, most editor actions); `EngineWireFab` (Fab asset-store adapter, optional); `EngineWireValidation` (Blueprint lint rules as a Data Validation validator, loaded only where DataValidation is on); the domain packs `EngineWireWorld`, `EngineWireGameplayAI`, `EngineWirePhysics`, `EngineWireCinematics`, `EngineWireCharacter`, `EngineWireRendering`, `EngineWireOnline`, `EngineWireInfra` (loaded in every project; an action whose engine plugin is off is refused) and `EngineWirePCG`, `EngineWireOnlineSessions` (loaded only where PCG or the Online Subsystem is on); `EngineWireModularRig`, `EngineWireFullBodyIK` (rig solvers, loaded only where Control Rig or IK Rig is on); `EngineWireASP` and `EngineWireSpatial` (answer set solving and the spatial core) over `EngineWireClingo` and `EngineWireManifold` (clingo 5.8.3 and Manifold 3.5.5, built from source). The bridge plugins (`EngineWire<Name>`, off by default) ship beside it in the release archives.
- **Number of Blueprints:** 0.
- **Network Replicated:** No. This is an editor-only automation and MCP transport plugin; it does not add gameplay replication.
- **Supported Development Platforms:** Windows: Yes. Mac: Yes. Linux: Yes.
- **Supported Target Build Platforms:** Editor-only plugin for Win64, Mac, and Linux editor targets. It is not intended to be included in packaged game runtime builds.
- **Documentation Link:** https://github.com/ChiR24/Unreal_mcp/tree/main/plugins/EngineWire#readme
- **Example Project:** Not included. The plugin can be enabled in any Unreal Engine C++ project; see the documentation link for setup steps.
- **Important/Additional Notes:** Requires Unreal Engine 5.0-5.9. Required engine plugins are `PythonScriptPlugin`, `EditorScriptingUtilities`, `Niagara`, `GameplayAbilities`, `SmartObjects`, `Metasound`, `MovieRenderPipeline`, `MoviePipelineMaskRenderPass`, and `Takes`. Other integration references are enabled but marked optional so compatible installed engine plugins can support their matching features without becoming hard distribution dependencies. These integrations include `LevelSequenceEditor`, `NiagaraEditor`, `BehaviorTreeEditor`, `EnvironmentQueryEditor`, `ControlRig`, `RigVM`, `IKRig`, `ChaosVehiclesPlugin`, `AnimationData`, `ProceduralMeshComponent`, `Interchange`, `InterchangeOpenUSD`, `DataValidation`, `EnhancedInput`, `GeometryScripting`, `GeometryProcessing`, `MeshModelingToolset`, `ChaosCloth`, `StateTree`, `GameplayStateTree`, `OnlineSubsystem`, `OnlineSubsystemUtils`, `Synthesis`, `PCG`, `ElectraPlayer`, `VPxDecoderElectra`, `OpusDecoderElectra`, `Fab`, and `Bridge`. All of them are asked for in the editor alone: a packaged game that uses one (gameplay abilities, smart objects, vehicles, Geometry Script, video played by Electra) has it turned on in its own project. The native MCP server does not require Node.js. The optional stdio route uses the separately distributed `unreal-engine-mcp-server` Node.js package.

---

## Documentation

- **Wiki:** [github.com/ChiR24/Unreal_mcp/wiki](https://github.com/ChiR24/Unreal_mcp/wiki)
- **Repository README:** [github.com/ChiR24/Unreal_mcp](https://github.com/ChiR24/Unreal_mcp#readme)
- **Action Reference:** [docs/action-reference.generated.md](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/action-reference.generated.md)
- **Plugin changelog:** [CHANGELOG.md](CHANGELOG.md)

---

## Support

- **Issues**: [GitHub Issues](https://github.com/ChiR24/Unreal_mcp/issues)
- **Discussions**: [GitHub Discussions](https://github.com/ChiR24/Unreal_mcp/discussions)
- **Roadmap**: [Project Board](https://github.com/users/ChiR24/projects/3)

---

## License

MIT License - See [LICENSE](LICENSE) for details.

The EngineWireClingo module builds clingo 5.8.3 (Potassco, MIT) from its sources in `Source/EngineWireClingo/ThirdParty/clingo`, and the EngineWireManifold module builds Manifold v3.5.5 (Apache-2.0) from its sources in `Source/EngineWireManifold/ThirdParty/manifold`, each with its license files and the changes made to it listed in its README.

---

## Contributing

Contributions are welcome! Please:
- Include reproduction steps for bugs
- Keep PRs focused and small
- Follow existing code style
