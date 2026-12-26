<!-- The first two sources are for Safari alone. It paints a moving AVIF with transparency on black, and it is the only
     browser that accepts a video type here, so it takes the still pictures they name. -->
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="video/mp4" srcset="Public/readme/hero-dark.webp">
    <source type="video/mp4" srcset="Public/readme/hero.webp">
    <source media="(prefers-color-scheme: dark) and (prefers-reduced-motion: no-preference)" type="image/avif" srcset="Public/readme/hero-dark-film.avif">
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/hero-dark.avif">
    <source media="(prefers-reduced-motion: no-preference)" type="image/avif" srcset="Public/readme/hero-film.avif">
    <img src="Public/readme/hero.webp" alt="Wire your AI into Unreal Engine. The words stand on the page like buildings. A red wire plugs into each letter of UNREAL, and each one holds a world: a lagoon, a city, a race track, running lava, snowy mountains, a jungle." width="100%">
  </picture>
</p>

# EngineWire

**Say what you want. Your AI builds it inside your running Unreal Editor.**

EngineWire is a free, open-source Unreal Engine [MCP](https://modelcontextprotocol.io) server and editor plugin. It gives Claude, ChatGPT, Cursor, VS Code or any other MCP client one tool, and through it the whole editor: levels, Blueprints, materials, animation, sound, cameras, tests and builds. Unreal Engine 5.0 to 5.9, on Windows, macOS and Linux.

<p>
  <a href="#quick-start"><img src="Public/readme/key-start.svg" alt="Get started" height="46"></a>
  <a href="https://www.fab.com/listings/9407137f-14b3-44a8-af0e-e9c6a9c9f6fc"><img src="Public/readme/key-fab.svg" alt="Get it on Fab" height="46"></a>
  <a href="https://chir24.itch.io/nario-rider"><img src="Public/readme/key-game.svg" alt="Play a game it made" height="46"></a>
  <a href="https://enginewire.dev"><img src="Public/readme/key-site.svg" alt="The website, enginewire.dev" height="46"></a>
  <a href="https://github.com/ChiR24/Unreal_mcp/wiki"><img src="Public/readme/key-wiki.svg" alt="The wiki" height="46"></a>
</p>

[日本語](https://enginewire.dev/ja) · [中文](https://enginewire.dev/zh) · [한국어](https://enginewire.dev/ko) · [Español](https://enginewire.dev/es) · [Português](https://enginewire.dev/pt) · [Français](https://enginewire.dev/fr) · [Deutsch](https://enginewire.dev/de) · [Русский](https://enginewire.dev/ru) · [Italiano](https://enginewire.dev/it) · [हिन्दी](https://enginewire.dev/hi)

> [!NOTE]
> **This page follows `dev`.** It includes [unreleased changes](CHANGELOG.md) since the [0.6.1-beta-d pre-release](https://github.com/ChiR24/Unreal_mcp/releases/tag/v0.6.1-beta-d). The stable release is [0.6.0](https://github.com/ChiR24/Unreal_mcp/releases/latest): 453 capabilities, Unreal 5.0 to 5.8. [What's new](https://enginewire.dev/whats-new) says what the beta brings, and whether to wait. Coming from 0.5? [Upgrading](https://github.com/ChiR24/Unreal_mcp/wiki/Upgrading) says what changes.

<br>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/say-dark.avif">
    <img src="Public/readme/say.webp" alt="A request standing on the page: Grow a forest by the sea. Snow on the peaks. Now light a fire. The word FOREST is overgrown with trees, SEA is water, PEAKS are mountains and FIRE burns. Under each is the call an AI makes for it: compile_biome, create_water_body, compile_terrain, compile_fire_spread." width="100%">
  </picture>
</p>

## Say it. It stands.

You talk to your AI as you always do. It turns the words that name something into calls, and the calls into things in your level. `compile_biome` grows the forest from rules: what may stand on which slope, how close. `compile_terrain` pulls the ground up into the peaks you named. `compile_fire_spread` burns across the ground as a real fire would, and says when it reaches each place.

You never have to learn those names. Your AI finds them by searching, in plain words.

<br>

<a id="quick-start"></a>
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/wire-yours-dark.avif">
    <img src="Public/readme/wire-yours.webp" alt="The words WIRE YOURS, every letter a small world. The O is a socket, and a red plug named Claude Code is in it. Beside it lie more plugs, named Cursor, VS Code, Claude Desktop, ChatGPT and Any other." width="100%">
  </picture>
</p>

## Wire yours

Three steps, about ten minutes.

### 1. Add the plugin

Get [EngineWire on Fab](https://www.fab.com/listings/9407137f-14b3-44a8-af0e-e9c6a9c9f6fc), then install it from the Epic Games Launcher: **Unreal Engine › Library › Fab Library › EngineWire › Install to Engine**. There is nothing to compile, so Blueprint-only projects work too. Open your project, enable **EngineWire** in **Edit › Plugins** and restart the editor.

The status bar now reads **`MCP :3000 (0)`**: the plugin is listening, and nobody is connected yet. If it reads **`MCP off`**, as Fab's 0.6.0 build does at first, tick **Enable Native MCP Server** in **Edit › Project Settings › Plugins › EngineWire** and restart once more.

<details>
<summary><b>From a GitHub release instead</b> (the betas are here first)</summary>

<br>

Your project needs C++ code, so that Unreal can build the plugin. Take `EngineWire-plugin-<version>.zip` from the [releases](https://github.com/ChiR24/Unreal_mcp/releases) and copy the folders in it into your project:

```text
MyGame/Plugins/EngineWire/
MyGame/Plugins/EngineWireDMX/      and the other EngineWire* folders
```

**Upgrading from separate Groom or PlanarCut bridges?** If the new `EngineWire/Source/` contains `EngineWireGroom` or `EngineWirePlanarCut`, close the editor, back up your `.uproject` and remove those old bridge entries from its `Plugins` list. Move the corresponding old sibling plugin folders outside Unreal's plugin directories. Keep Unreal's own `HairStrands` and `PlanarCut` plugins.

Open the project and say yes to the rebuild. `EngineWire` alone is enough to start. The folders beside it are [bridges](https://github.com/ChiR24/Unreal_mcp/wiki/Installation#bridge-plugins) to one engine plugin each, and they stay off until you need them.

A clone of this repository, prebuilt binaries for a team, and builds that fail: [Installation](https://github.com/ChiR24/Unreal_mcp/wiki/Installation).

</details>

<details>
<summary><b>Watch it being set up</b></summary>

<br>

https://github.com/user-attachments/assets/d8b86ebc-4364-48c9-9781-de854bf3ef7d

</details>

<a id="2-connect-your-client"></a>

### 2. Connect your AI

The plugin made a token for your project: `<YourProject>/Saved/MCP/capability-token`. Treat it like a password. For Claude Code, run this once in your project folder:

```bash
claude mcp add -t http unreal-engine http://127.0.0.1:3000/mcp -H "X-MCP-Capability-Token: <token>"
```

Versions after 0.6.1 fill in the port and the token for you: **Tools › Connect AI Apps**, then **Copy for Claude Code**, or **Copy for Cursor and others** for the entry below.

Other local clients use the same address and header, or start a stdio proxy that reads the project token:

| Your client | Do this |
| --- | --- |
| **Cursor**, now Grok Build | Put the entry below in `.cursor/mcp.json` |
| **VS Code**, Devin Desktop (once Windsurf) and others that speak HTTP | The same address and header, [in their own words](https://github.com/ChiR24/Unreal_mcp/wiki/Connecting-Clients) |
| **Claude Desktop**, and clients that only start programs | The Node.js entry below keeps the client connected and opens a new editor session after a restart |
| **ChatGPT**, **claude.ai** | In the editor, **Tools › Connect AI Apps**. See [From anywhere](#from-anywhere) |

<details>
<summary><b>The entry for Cursor</b> (straight into the editor, no Node.js)</summary>

<br>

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

</details>

<details>
<summary><b>The entry for Claude Desktop</b> (Node.js 20.19 or later)</summary>

<br>

```json
{
  "mcpServers": {
    "unreal-engine": {
      "command": "npx",
      "args": ["-y", "unreal-engine-mcp-server"],
      "env": { "UE_PROJECT_PATH": "C:/Path/To/YourProject" }
    }
  }
}
```

The proxy reads the project token. From 0.6.1-beta-c it also discovers the port in `Saved/MCP/endpoint.json`. Older proxies default to port `3000`; set `UNREAL_MCP_URL` to the full address including `/mcp` to override it. While the editor is closed, tool calls answer `NOT_CONNECTED`. The proxy reconnects when the editor is back. On Windows, a client that cannot start `npx` needs `"command": "cmd"` and `"args": ["/c", "npx", "-y", "unreal-engine-mcp-server"]`.

For **Claude Desktop**, add the entry above to `claude_desktop_config.json` yourself. `init claude` targets **Claude Code** instead. See the [client guide](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/gateway-client-guide.md#stdio-proxy-nodejs) for `init` and its file locations.

</details>

When it connects, the number in the status bar goes up.

### 3. Ask

With the editor open, try one of these:

> List the actors in the current level.

> Spawn a point light 300 units above the origin.

> Take a screenshot of the viewport.

There are [more to copy](https://enginewire.dev/unreal-mcp-prompts), and a [tutorial](https://enginewire.dev/unreal-mcp-tutorial) that builds a small game with you. At the end you play it.

Nothing happens? `npx unreal-engine-mcp-server@beta doctor` checks the token, the editor and the versions, and [Troubleshooting](https://github.com/ChiR24/Unreal_mcp/wiki/Troubleshooting) goes by symptom.

<br>

## Made with it

<p align="center">
  <a href="https://enginewire.dev/slow-time"><picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/slow-time-dark.avif">
    <img src="Public/readme/slow-time.webp" alt="Watch Slow Time. An open-air cinema standing on the page, its audience looking up at the short film: a man bends back under a bullet that leaves ripples in the air." width="100%">
  </picture></a>
</p>

**[Slow Time](https://enginewire.dev/slow-time)** is a 52-second short, rendered in Unreal Engine 5.8. An AI agent built it shot by shot through EngineWire: the rooftop, the animation, the effects, twelve cameras and the render. A person directed it in plain words.

<p align="center">
  <a href="https://chir24.itch.io/nario-rider"><picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/nario-rider-dark.avif">
    <img src="Public/readme/nario-rider.webp" alt="Play NARIO RIDER, free. Three screens stand on the page before a cheering crowd: a night harbour with a crowned drone, the hero on an orange mount in a sunny meadow, and a server hall where a red Error 500 with eyes blocks the way." width="100%">
  </picture></a>
</p>

**[NARIO RIDER](https://chir24.itch.io/nario-rider)** is a game you can play right now, free, on Windows. THE FOUNDER rides a robot mount called BYTE through the AI gold rush: four stages so far, with bosses, cutscenes and an ending. An AI made it inside Unreal through EngineWire, under a person's direction in words: the game logic, the levels, the materials, the models of the two heroes and the story. The music, many of the sounds and many of the props come from asset packs on Fab.

<br>

<a id="the-unreal-tool"></a>
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/one-tool-dark.avif">
    <img src="Public/readme/one-tool.webp" alt="Three words joined by the red wire. SEARCH is set in the catalog's fine print, with a magnifying glass on the name spawn. DESCRIBE is an architect's plan, a parameter under each letter: classPath, actorName, meshPath, location, rotation, scale, folder, tags. EXECUTE stands as a building with a light above it, named KeyLight." width="100%">
  </picture>
</p>

## One tool

Local clients see one tool, `unreal`. Instead of loading hundreds of descriptions, your AI asks for the one it needs. Remote access also lists `unreal_look` for actions classified as `read`.

Send these as three separate calls to `unreal`. The last one adds a light to the level.

```json
{ "operation": "search", "query": "spawn actor" }
```

```json
{ "operation": "describe", "capability": "control_actor.spawn" }
```

```json
{
  "operation": "execute",
  "capability": "control_actor.spawn",
  "params": {
    "classPath": "/Script/Engine.PointLight",
    "actorName": "KeyLight",
    "location": [0, 0, 300]
  }
}
```

| | It gets back |
| --- | --- |
| **`search`** | The capabilities that fit, best first, each with the next call ready to send |
| **`describe`** | The action's parameters, examples and any required grant, or an index for a large family |
| **`execute`** | A result or task, with changes, warnings and undo information when available |

A fourth, `configure`, handles server management, including switching groups of capabilities on and off.

**Ask for a check.** A call can state what should be true afterwards, such as `"Lamp on Table"` or `"/Game/BP_Door compiles"`. Read the verdict and any warnings. Placement checks can flag a sunken actor, an unexpected default material or a duplicate in the same spot. A successful call by itself doesn't prove the result is right.

**It does not guess.** A parameter the contract does not list is refused, with the names that are allowed. A local model can be held to the contract as it writes: `describe` returns it as a grammar on request.

Real requests and replies: [Using the Gateway](https://github.com/ChiR24/Unreal_mcp/wiki/Using-the-Gateway).

<br>

<a id="security"></a>
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/eight-gates-dark.avif">
    <img src="Public/readme/eight-gates.webp" alt="A walled road that spells the word yes. A call drives along it through eight gates, 1 Loopback, 2 Token, 3 Contract, 4 Scope, 5 Consent in red, 6 Paths, 7 Commands, 8 Quota, to your editor at the end." width="100%">
  </picture>
</p>

## Eight gates first

The plugin checks local `/mcp` calls before they reach the editor. The stdio proxy uses that same endpoint.

| | Gate | What it checks |
| :-: | --- | --- |
| 1 | **Loopback** | Native `/mcp` listens only on this machine. Remote access uses a separate port and tunnel |
| 2 | **Token** | The generated project token is 64 characters long, compared in constant time and never logged |
| 3 | **Contract** | Only the parameters a capability declares |
| 4 | **Scope** | Write does not include read. Admin covers all scopes |
| 5 | **Consent** | The action and its parameters determine whether consent is needed. `describe` supplies a single-use grant. Clients that support consent forms can ask you directly |
| 6 | **Paths** | Content paths use mounted roots. Project files stay in the project. Scoped tokens can restrict access to specific folders |
| 7 | **Commands** | Console commands that chain, or that quit the editor, are blocked |
| 8 | **Quota** | A scoped token can be given a limit on requests and calls per minute |

The whole model is in [Security and receipts](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/security-and-receipts.md). Found a hole? Please [report it privately](https://github.com/ChiR24/Unreal_mcp/security/advisories/new).

<br>

<a id="remote-access"></a>
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/remote-access-dark.avif">
    <img src="Public/readme/remote-access.webp" alt="The word CLOUD, made of cloud, with ChatGPT and claude.ai in it. Its wire goes down a hole in the page, through a tunnel that carries scrambled bytes it cannot read, and comes up at your computer. There, door 3000 is local only and door 3001 is the one you opened. A ticket lies beside it: one-time link, one app, 10 minutes." width="100%">
  </picture>
</p>

## From anywhere

ChatGPT and claude.ai run in the cloud and cannot reach your machine. You can let one in:

1. In the editor, open **Tools › Connect AI Apps** and choose what the app may do: look, make changes, delete things. Name one folder if it should stay there.
2. Click for a one-time link, and paste it into the app as its server address within 10 minutes.
3. Start a new chat and ask for editor work.

The app comes in by a door of its own, which is shut until you open it. A teammate who gets your project finds it shut on their own computer. The built-in tunnel carries only encrypted bytes. The app never gets your token, and it can never run Python, C++ or a build. [Every step, with pictures](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/remote-access.md).

<br>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/receipts-dark.avif">
    <img src="Public/readme/receipts.webp" alt="A tree whose leaves are paper receipts, a few of them red. One has fallen and can be read: control_actor.spawn, ok, changes KeyLight, undoable, 3 of 3 expectations hold, ledger entry 1042, and the root of the tree." width="100%">
  </picture>
</p>

## Every call leaves a receipt

A result says what the call changed, what it left wrong and whether undo takes it back. The editor also writes a receipt of its own for every `execute` that reaches it, and for every one its policy refuses.

Those receipts are the leaves of a hash tree. Keep the root that came with any result, and nobody can quietly change, drop or reorder an earlier receipt: the tree would no longer grow from that root. They hold no parameter values. `verify_ledger` checks them all, `prove_ledger` proves one.

[How the ledger works](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/security-and-receipts.md#the-receipt-ledger)

<br>

<a id="what-it-does"></a>
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/city-dark.avif">
    <img src="Public/readme/city.webp" alt="A town with a tower for each capability and a floor for each action behind it, in 23 quarters. The largest are animation and physics, landscape and light, project and builds, assets, and Blueprints and UI. Some roofs are red, most of them in the assets quarter." width="100%">
  </picture>
</p>

## Everything you can ask for

A tower for each capability in v0.6.1-beta-d, a floor for each action behind it. A red roof needs a grant first.

| Ask for | And your AI can |
| --- | --- |
| **Places** | Raise terrain, plant biomes, lay rivers and roads, fill city blocks and rooms from your own kit, set the light and the weather |
| **Things** | Spawn one actor or hundreds in a call, model meshes, write materials and textures, bring in assets from Fab |
| **Logic** | Build Blueprints and whole event graphs in one batch, lay out UI, set up input, networking and the Gameplay Ability System |
| **Life** | Rig, retarget and animate characters, run Behavior Trees and State Trees, plan crowds, squads and stealth |
| **Pictures and sound** | Cut sequences, place cameras, render with Movie Render Queue, compose MetaSounds, shape Niagara effects |
| **Proof** | Play the game with real key presses, film it, read the logs, profile it, prove that a level can be finished |
| **Work side by side** | Let several agents share one editor, each with its own leases and rollback |

Layouts, budgets and puzzles are solved by engines inside the plugin rather than guessed: a Datalog engine, an answer set solver, OR-Tools CP-SAT and a spatial core.

[Browse them all](https://enginewire.dev/capabilities) · [The full list](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/action-reference.generated.md)

<br>

<a id="documentation"></a>

## Go deeper

| To | Read |
| --- | --- |
| Set it up and use it | The [wiki](https://github.com/ChiR24/Unreal_mcp/wiki): [Quick Start](https://github.com/ChiR24/Unreal_mcp/wiki/Quick-Start), [Installation](https://github.com/ChiR24/Unreal_mcp/wiki/Installation), [Connecting Clients](https://github.com/ChiR24/Unreal_mcp/wiki/Connecting-Clients), [Configuration](https://github.com/ChiR24/Unreal_mcp/wiki/Configuration), [FAQ](https://github.com/ChiR24/Unreal_mcp/wiki/FAQ) |
| Write a client for it | [Gateway client guide](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/gateway-client-guide.md), [Protocol](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/protocol.md), [Resources, prompts and progress](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/mcp-primitives.md) |
| Trust it | [Security and receipts](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/security-and-receipts.md), [Remote access](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/remote-access.md), [What is measured](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/performance-and-evidence.md) |
| Add to it | [Extending the plugin](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/editor-plugin-extension.md), [Testing](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/testing-guide.md), [Unreal API notes](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/Engine-API-Reference.md) |
| See where it is going | [Roadmap](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/Roadmap.md), [project board](https://github.com/users/ChiR24/projects/3), [changelog](https://github.com/ChiR24/Unreal_mcp/blob/dev/CHANGELOG.md) |

All the pages of this repository, one picture each, are in [docs](https://github.com/ChiR24/Unreal_mcp/tree/dev/docs).

<a id="development"></a>

## Build it with us

The plugin does all the work, in C++, inside the editor. The npm package is a small relay in front of it. What a capability takes and returns is written once, in a record under `src/tools/catalog/capabilities/records/`, and everything else is generated from that.

```bash
npm install          # also generates the registry
npm test             # no Unreal needed
npm run lint
```

[CONTRIBUTING.md](https://github.com/ChiR24/Unreal_mcp/blob/dev/CONTRIBUTING.md) has the rules, which are few: small pull requests, a [Conventional Commits](https://www.conventionalcommits.org/) title, and the steps to reproduce a bug. Questions and things you made go to [Discussions](https://github.com/ChiR24/Unreal_mcp/discussions), bugs to [Issues](https://github.com/ChiR24/Unreal_mcp/issues/new/choose).

<br>

<p align="center">
  <a href="#quick-start"><picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="Public/readme/your-turn-dark.avif">
    <img src="Public/readme/your-turn.webp" alt="Now say something. A crowd spells it with umbrellas, and the red wire ends in a loose plug beside them. It is your turn." width="100%">
  </picture></a>
</p>

<p align="center">
  <a href="https://github.com/ChiR24/Unreal_mcp/blob/dev/LICENSE">MIT</a> ·
  <a href="https://www.npmjs.com/package/unreal-engine-mcp-server">npm</a> ·
  <a href="https://registry.modelcontextprotocol.io/">MCP Registry</a><br>
  <sub>Unreal and Unreal Engine are trademarks or registered trademarks of Epic Games, Inc. EngineWire is not affiliated with Epic Games.</sub>
</p>
