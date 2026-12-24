# Copilot instructions for Unreal MCP

## Architecture
- The Unreal Editor plugin in `plugins/EngineWire/` does all the work and serves MCP itself at `/mcp` (port 3000). `src/` holds the capability records every contract is generated from, and a stdio proxy (`src/proxy/native-proxy.ts`) that relays to `/mcp`.
- Local clients see `unreal`; remote access also lists its read-only twin `unreal_look`. Both use native capability lookup and strict validation before editor work enters the C++ queue for game-thread dispatch. There is no TypeScript gateway or per-action layer.
- Keep workspace-wide guidance here and rely on the closer `AGENTS.md` files for area-specific detail under `src/tools/`, `tests/`, and `plugins/EngineWire/`.

## Critical constraints
- Keep stdout JSON-only. Logs go through `src/utils/logging/logger.ts` to stderr; do not use `console.log` in runtime code.
- Preserve path normalization. Prefer `/Game/...` asset paths and do not add new code that depends on `/Content/...` input staying unnormalized.

## Unreal safety (every engine from 5.0)
- Do not use `UPackage::SavePackage()` in plugin code. Use the safe wrappers under `plugins/EngineWire/Source/EngineWire/Private/Safety/`.
- For Blueprint component templates, let SCS own nodes and templates: `CreateNode()`, then `AddNode()` for a root or the parent node's `AddChildNode()` for a child.
- Do not introduce new `ANY_PACKAGE` usage; use modern lookup patterns such as `nullptr` where required by newer UE versions.

## Build and test
- `npm install`: also generates the TypeScript registry (`npm run generate`), which is not tracked.
- `npm run dev`: run the proxy from TypeScript.
- `npm run build:core`: compile the TypeScript.
- `npm run automation:sync`: sync the Unreal plugin into a target project.
- `npm run test:unit` (or `npm test`): run Vitest unit tests without Unreal. No fake upstream, mock connection or in-memory server.
- The plugin's own native automation tests (`EngineWire.*`) need an engine: `npm run native:check -- -EngineRoots <root>`.

## Connection and runtime behavior
- The plugin listens on loopback by default: native MCP on `3000` (on by default). The WebSocket bridge (`8090`, `8091`) starts only with **Always Listen** on, and remote access for cloud AI apps only when switched on: in **Tools > Connect AI Apps** or its project setting, which counts only on a machine where it was switched on in the editor, or for one run by `ENGINEWIRE_REMOTE_URL` in the editor's environment.
- The proxy uses `UNREAL_MCP_URL` first, then `<UE_PROJECT_PATH>/Saved/MCP/endpoint.json`, then `http://127.0.0.1:3000/mcp` when there is no usable endpoint file. A valid file identifying a stopped editor blocks discovery rather than sending the token to a reused port. `MCP_AUTOMATION_CAPABILITY_TOKEN` takes precedence over the project token file. Offline, the proxy answers `initialize` and `ping`, lists cached tools or a placeholder, and returns `NOT_CONNECTED` for tool calls.

## Tooling conventions
- Tool contracts are the capability records under `src/tools/catalog/capabilities/records/`; the registry, the native shards and the action reference derive from them (the console policy header comes from its own rules file). Never hand-edit generated files.
- The native gateway projects handler output onto the record's schema and validates it. A `run_script` step gets the projection only; the WebSocket bridge does neither.
- Console commands are safety-filtered in the plugin by the policy generated from `src/utils/commands/console-command-policy-rules.ts`; do not add bypasses.

## Making changes
- New MCP action flow:
	1. Author a capability record under `src/tools/catalog/capabilities/records/<parent>/` (the eight gameplay parents under `records/gameplay/`, the three world parents as files under `records/world/`) declaring exactly the params the handler reads, then run `npm run generate`.
	2. Implement the Unreal side under `plugins/EngineWire/Source/EngineWire/Private/Domains/<Domain>/` and make sure its parent tool reaches it in `Core/Subsystem/...HandlerRegistration.cpp`.
	3. Add a native automation test beside the code (`<Name>Tests.cpp`, `EngineWire.<Domain>.<Feature>`).
- Keep TypeScript strict. Avoid `as any` in runtime code.
- Do not hand-bump versions: the `bump-version.yml` workflow rewrites every version file (`package.json`, `package-lock.json`, `server.json`, and each `plugins/EngineWire*/EngineWire*.uplugin`).

## Reference points
- Use `tests/AGENTS.md` for the unit tests and the search eval.
- Use `plugins/EngineWire/AGENTS.md` for plugin-side patterns and Unreal-specific caveats.
