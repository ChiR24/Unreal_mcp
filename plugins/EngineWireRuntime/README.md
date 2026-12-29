# EngineWire Runtime

Reads of a running game, and key presses in it, for an MCP client, in Development and Test builds. It is a separate plugin from EngineWire (which is editor only), has one module (built into the editor and into Development and Test games, never into Shipping), and does nothing until the game is started with `-EngineWireRuntime`.

## Use

1. Copy `EngineWireRuntime` into the project's `Plugins/` folder and enable it (it is off by default). Each release carries it as `EngineWireRuntime-plugin-<version>.zip`, apart from the editor plugins; a clone has it at `plugins/EngineWireRuntime/`.
2. Start the game (a Development or Test build, or `UnrealEditor.exe <project> -game`; a Test build needs an engine built from source, the one from Epic's launcher has none) with `-EngineWireRuntime`; `-EngineWireRuntimePort=N` picks the port (3100 by default).
3. Point the client at `http://127.0.0.1:<port>/mcp` with the header `X-MCP-Capability-Token`: the token in `Saved/MCP/capability-token`. For `UnrealEditor.exe <project> -game` that is the project's `Saved` folder, where the editor plugin keeps its token too. A packaged game has a `Saved` folder of its own (`<archive>/Windows/<Project>/Saved`) and writes a token there at its first start. The game's log names the file; a Test build writes no log.

This is a separate loopback HTTP server, not the editor gateway. Send JSON-RPC by `POST` to `/mcp`. It supports `initialize`, `ping`, `tools/list` and `tools/call`. The advertised tool is `unreal`, with `operation: "execute"` and one of these capabilities. It does not offer the editor's `search`, `describe` or `configure` operations.

| Capability | Params | Answers |
|---|---|---|
| `runtime.list_actors` | `classFilter?` (substring of the class name), `limit?` (default 200, clamped to 1–1000) | `world`, matching `actors` and `totalCount` before the limit. Each row has `label`, `name`, `class` and `location`. Outside the editor, `label` is the object name |
| `runtime.get_transform` | `actorName` | `actorName`, `location`, `rotation` (pitch, yaw, roll), `scale` and `velocity`. Use a `name` from `list_actors` |
| `runtime.frame_cost` | none | `frameMs`, `gameThreadMs`, `renderThreadMs`, `gpuMs`, `averageFps` |
| `runtime.screenshot` | none | `path` and `note`. The PNG is requested for the next drawn frame, not confirmed written |
| `runtime.press_key` | `key` (e.g. `SpaceBar`), `holdSeconds?` (default 0.1, clamped to 0–10) | `key`, `handled` and `holdSeconds`. Tries the viewport, then the first player controller. Release is scheduled; the reply does not wait. Check the game state for the effect |

## Security

- It listens on 127.0.0.1 only, through its own loop: the engine's HTTP server takes its bind address from the engine config, where `any` binds every interface.
- The server loads the token at startup and checks it on each valid `POST /mcp`. A missing or incorrect token gives HTTP 401. Restart the runtime after rotating the token file.
- The runtime can create the token file and request screenshots. A key press can trigger the game's own behavior, including saving progress. Treat the token as permission to interact with the game, not as read-only access.
