<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/readme/remote-access-dark.avif">
    <img src="../Public/readme/remote-access.webp" alt="The word CLOUD, made of cloud, with ChatGPT and claude.ai in it. Its wire goes down a hole in the page, through a tunnel that carries scrambled bytes it cannot read, and comes up at your computer. There, door 3000 is local only and door 3001 is the one you opened. A ticket lies beside it: one-time link, one app, 10 minutes." width="100%">
  </picture>
</p>

# Remote access: ChatGPT, claude.ai and other cloud AI apps

ChatGPT and claude.ai run in the cloud, so they cannot reach `127.0.0.1:3000`. Remote access gives the editor a public
https address and an OAuth sign-in, so one of these apps can drive your editor from anywhere, and nobody else can. It is
off by default.

That address, and so every one-time link, runs over [OpenTunnel](https://opentunnel.xyz), a free open-source tunnel
([source](https://github.com/anomalyco/opentunnel), MIT). The plugin has its own client for it, so there is nothing to
install and no account to make. To use another tunnel, give its address as the **Public URL**.

**On this page:** [How it works](#how-it-works) · [Set it up](#set-it-up) · [If an app does not connect](#if-an-app-does-not-connect) ·
[What a remote app can and cannot do](#what-a-remote-app-can-and-cannot-do) · [How it is secured](#how-it-is-secured) ·
[Settings](#settings)

## How it works

Follow the wire in the picture:

| On the way | What it does |
| --- | --- |
| **The app** (ChatGPT, Codex, Claude) | asks over https |
| **The tunnel** (OpenTunnel) | carries bytes it cannot read |
| **Door 3001**, the Remote Access Port on your computer | asks whether this app is signed in |
| **Your open project** | does only what you allowed |

Door 3000 beside it stays what it was: for programs on your own machine.

You let an app in with a **one-time link**:

1. You choose what the app may do, and the editor makes a link: its public address and a random code. The link stands for
   exactly what you chose and works for 10 minutes. The editor itself keeps only a hash of the code.
2. You paste the link into the app as its server address, and the app starts its sign-in with it.
3. The first app to do so is approved at once, and the link is used up. Anyone who tries it later gets a page that asks
   for your approval instead.
4. The app now holds a sign-in of its own and no longer needs the link. It renews that by itself, and stays signed in for
   30 days after its last use (**Sign-In Days**) or until you sign it out.

From then on each call the app makes comes through the tunnel to your editor, which checks it against what you allowed and
runs it in the open project. So the editor has to be open, and each project has an address and sign-ins of its own.

## Set it up

### 1. In the editor: make a link

1. Open your project and click the **MCP** item in the status bar, or **Tools > Connect AI Apps**. Project Settings opens at
   Plugins, **EngineWire**, which starts with the two ways in. Apps on the web come in through the card **In the cloud**.

   <img src="../Public/remote-access/editor-page.png" alt="Project Settings, Plugins, EngineWire: a first line that says EngineWire is on, and below it two cards, On this computer and In the cloud. The second has a switch, the choice Only look, Make changes or Also delete, and the button Switch on and make a one-time link" width="760">

2. Choose what the next app may do (**Only look**, **Make changes** or **Also delete**) and, if you like, type the one folder
   it may touch, such as `/Game/Levels`.
3. Click **Switch on and make a one-time link** (**Make a one-time link** once remote access is on). Within a few seconds
   the editor has its address and the link shows, with the minutes it has left. Click **Copy**.

   <img src="../Public/remote-access/editor-link.png" alt="The card with a one-time link, the buttons Copy and Cancel, the minutes left and a sentence that says what the link allows" width="760">

   The text below the link says what it allows: a choice you change afterwards counts for the next link, not for this
   one. Give the link to nobody else: whoever uses it first is let in.

### 2. In the app: paste the link

You have 10 minutes. Whatever the app, it needs the same two things from you: the **server address**, which is the link, and
the **sign-in method**, which is OAuth.

#### ChatGPT and Codex

1. On [chatgpt.com/plugins](https://chatgpt.com/plugins), click **Add** (a **+** in some accounts), then **Add custom MCP
   server**.

   <img src="../Public/remote-access/chatgpt-add.png" alt="ChatGPT's Plugins page with the Add menu open and Add custom MCP server chosen" width="620">

2. Fill in the form and click **Create as a plugin**:

   | Field | What goes in |
   | --- | --- |
   | **Name** | `EngineWire`, or any name you will know it by |
   | **Connection** | Keep **Server URL** and paste the link. The **Tunnel** tab is OpenAI's own tunnel, not the one your editor uses |
   | **Authentication** | **OAuth**; leave the advanced settings as they are |
   | **I understand and want to continue** | Tick it |

   <img src="../Public/remote-access/chatgpt-form.png" alt="ChatGPT's Add custom MCP server form: name EngineWire, the one-time link as Server URL, OAuth as authentication, the risk box ticked" width="400">

3. The sign-in window opens and closes by itself. Install the plugin that was made, start a **new** conversation, type `@`,
   pick the plugin and ask for editor work.

An installed plugin can be used in Codex as well ([OpenAI on plugins](https://learn.chatgpt.com/docs/plugins)). Which
plans may add a custom MCP server is OpenAI's rule
([Connecting custom MCP servers in ChatGPT](https://help.openai.com/en/articles/12584461-connecting-custom-mcp-servers-in-chatgpt)).
Use this form: a plugin that ChatGPT writes when asked in a chat is files in its own sandbox and never reaches the editor.

#### Claude

Custom connectors work in claude.ai, Claude Desktop and the mobile app, and all of them connect from the cloud.

1. Open **Customize**, **Connectors**, click **+ Add**, then **Add custom connector**.
2. Paste the link as the server URL and click **Continue**. Leave the sign-in method on **OAuth**, with Claude's own OAuth
   client, then click **Add** and **Connect**. The sign-in window opens and closes by itself.
3. In a chat, click **+**, **Connectors**, turn it on and ask for editor work.

Anthropic's own page:
[Get started with custom connectors using remote MCP](https://support.claude.com/en/articles/11175166-get-started-with-custom-connectors-using-remote-mcp).
Claude Code runs on your machine and needs none of this. Claude Desktop can do without it too, with the stdio server from
the [README](../README.md#2-connect-your-client) in place of a connector.

#### Any other cloud agent

An app that can add a **remote MCP server** (Streamable HTTP) and sign in with **OAuth** works the same way: paste the link
where it asks for the server's address. An agent that takes only an API key can use a scoped token as its Bearer key, with
the plain address, `https://<your address>/mcp` (**Accept Scoped Tokens**;
[how to make one](security-and-receipts.md#scoped-tokens-and-quota)).

### 3. Check that it worked

The card names the app that connected and lists it, and the status bar's **MCP** item reads **remote on**. As a first
request, try *"List the actors in the current level."*

<img src="../Public/remote-access/editor-connected.png" alt="The card after ChatGPT signed in: ChatGPT is connected, and it is listed with what it may do, when it was last used and a Sign out button" width="760">

Each further app needs a link of its own. **Sign out** beside an app ends what it has open within a second: its sessions,
notification streams and calls (one still waiting to start never runs), and a call of its own kept running as a task is
cancelled. Its next request is refused.

Remote access stays on when the editor restarts, until you switch **Allow Remote Clients** off in the panel. Switching it
off, or the way an app came in (**Allow OAuth Sign-In**, **Accept Scoped Tokens**), ends the same for every app it lets in
no more. That takes effect within a second: switched on again before then, it ends nothing, since the last setting counts.

## If an app does not connect

| You see | Do this |
| --- | --- |
| A sign-in page instead of a connection | The link was used already or is older than its 10 minutes: make a new one. Or approve the page itself, with **Approve** on the editor notification that shows the same code as the page, or, through the built-in tunnel, with the capability token from `Saved/MCP/capability-token`. |
| The app cannot reach the server | The editor must be open on that project, and the panel must say that remote access is on. While the tunnel connects or fails, the panel says so, with the reason. |
| The panel says remote access was not switched on on this machine | The project came with **Allow Remote Clients** on, from a teammate or another computer. Click **Switch on and make a one-time link** to let apps into this one. |
| It is connected, but the chat does not use it | ChatGPT: start a new conversation and pick the plugin with `@`. Claude: **+**, **Connectors**, turn it on. |
| `SCOPE_NOT_GRANTED` or `PATH_NOT_PERMITTED` | It asked for more than its link allowed. Sign it out and connect it again with a new link that allows more. |
| `REMOTE_NOT_PERMITTED` | It asked for something no remote app may do: [see below](#what-a-remote-app-can-and-cannot-do). |
| `READ_ONLY_TOOL` | It sent a change to `unreal_look`. The reply holds the same call for `unreal`. |

The notification an app without a working link brings up in the editor:

<img src="../Public/remote-access/editor-approve.png" alt="Editor notification: ChatGPT wants to use this editor: look. Code NSE-3HV: approve only if your browser shows the same code, with Approve and Deny" width="352">

The sign-in page ticks the scopes the app asked for except `destructive`, which you tick yourself to give it. It does not
name the project, since anyone who can reach the address can open it. It asks for the capability token only through the
built-in tunnel, where the connection is decrypted in the editor: behind a **Public URL** your tunnel or proxy decrypts it
and would see the token, so there you use the notification or a connect link.

The editor shows at most 3 such notifications a minute, and one a minute for each app, since anyone who can reach the
address can ask for one. Past that, or in an editor without a window, the sign-in page says so, and you ask again, use
the token, or make a connect link.

The Output Log (category `LogMcpRemoteAccess`) has one line for each request from the internet, whether the editor
answers it itself (sign-in, metadata, a refusal) or serves it at `/mcp`, and one for each finished sign-in. A line says
what came in, for `/mcp` the call by name, the app it came as, and the status it was answered with, such as
`Remote access: POST /mcp tools/call unreal execute manage_level.get_summary by ChatGPT (oauth:...) from the internet,
answered 200 in 4 ms; its result follows as request ...`; the result's own line, `tools/call completed: <request>`, comes
when the call is done. Those lines show how far an app got; none at all means the app never reached the editor. A link's
code, query strings, tokens, session ids, a search's words and a call's parameters are never logged.

## What a remote app can and cannot do

**What you chose, and no more.** It gets the scopes and folder you chose: `read`, `write` and `destructive`, never
`admin`. A call outside them is refused (`SCOPE_NOT_GRANTED`, `PATH_NOT_PERMITTED`).

**Nothing that runs code of its own on your computer.** Whatever its scopes, it is refused these (`REMOTE_NOT_PERMITTED`),
since each makes the editor run or compile code with your rights:

| Refused | What it covers |
| --- | --- |
| Python | `execute_python` |
| C++ classes | `create_cpp_class`, `edit_cpp_class` and `remove_cpp_class` |
| Builds and packages | `run_ubt` and `package_project`: UnrealBuildTool and the Automation Tool compile the project's C++ and compile and run its C# build rules, `.Build.cs` and `.Target.cs` |
| Console commands that compile or load native code | `LiveCoding` and its `LiveCoding.*` commands and variables, `Module` |
| Blueprint calls that run code of its choosing | Python's `Execute Python Command`, its advanced form, `Execute Python Script` and its node, `Force Enable Python At Runtime`; `Execute Console Command` and the Console Variables Editor's calls that run commands or set variables by name; `Set From String` of a Level Sequence's console variable section; `Launch URL` and `Launch External Url`; and `Execute Tool` of the AI assistant toolsets |
| Python's own settings | Startup scripts, script folders and remote execution, in `set_project_setting` and `set_preferences`. Neither sets a `LiveCoding` or `Module` console variable for a remote app either, as `console_command` does not |

Blueprints and materials it edits still compile in the editor, as they do for any client.

<details>
<summary><b>Why Blueprint calls are on that list, and where it holds</b></summary>

Such a call runs whenever the Blueprint runs (a construction script as soon as its actor is placed), so a remote app
cannot place, retarget or wire one. That holds in every graph edit: adding a node, a node written from code or a graph
patch, a node pointed at another function, and a value or wire given to such a call's inputs. A local caller needs what
`execute_python` needs: no folder limit (`PATH_NOT_PERMITTED`) and the `destructive` scope (`SCOPE_NOT_GRANTED`).

</details>

**No say over who else comes in.** It cannot make links, list or sign out apps, or change settings: those need `admin`,
which only your own token holds.

**Two tools with different limits.**

| Tool | Runs | Marked |
| --- | --- | --- |
| `unreal` | everything you allowed | as changing the editor |
| `unreal_look` | search and describe the catalog; execute only capabilities whose effect is `read` | `readOnlyHint` |

`readOnlyHint` helps the client decide when to ask for confirmation. It does not replace the editor's scope, path and consent checks.
`unreal_look` refuses `configure` and attempts to execute `write` or `destructive` actions with `READ_ONLY_TOOL`.
A `read` classification does not guarantee the view stays still: some reads move the editor camera or change viewport settings.
Parameters can also require additional scopes. Local clients see only `unreal`.

**Never more than half the room.** Remote apps hold at most half of the editor's sessions (8 of 16), notification streams
(8 of 16) and pending tool calls (8 of 16, calls still running as tasks included), so they never lock out the clients on
this machine.

<details>
<summary><b>Who makes room when the session share is full</b></summary>

A new remote session ends the least recently used session without a call running of the app holding the most sessions, when
it holds at least two more than the new session's app, else one of that app's own, else any remote session left idle two
minutes with no call or stream open. The app whose session ended gets HTTP 404 and starts a new session, as MCP says. The
share splits evenly between apps: none can push another below its own count while that one is in use.

</details>

## How it is secured

### The address

The built-in tunnel client is [OpenTunnel's protocol](https://github.com/anomalyco/opentunnel/blob/dev/docs/protocol.md)
written into the plugin (nothing to install). The public name is a random 26-character label under the tunnel's own
certificate, so it appears in no certificate transparency log. TLS ends inside the editor: the tunnel service relays
ciphertext only.

The tunnel's key, token and name are kept in `Saved/MCP/tunnel/<server>/` (each file created readable by your account only,
on Windows too) and survive restarts, so the address stays the same. For a new address, delete that folder while the editor
is closed; connected apps then sign in again.

The tunnel service renews the certificate. One that expires before a renewal arrives is never served: the editor withdraws
the public address and the tunnel shows as failed until a newer certificate comes.

### One machine at a time

The saved **Allow Remote Clients** setting lives in the project's `Config/DefaultGame.ini`, which source control shares. It lets apps in
only on a machine where it was switched on in the editor. That is recorded in `Saved/MCP/remote-access-switch.txt`, which
source control leaves out; if that file cannot be written, the editor says that the switch holds for that run only. A
teammate's checkout of a project that has it on stays closed, with no tunnel, until they switch it on in
**Tools > Connect AI Apps** themselves.

Setting `ENGINEWIRE_REMOTE_URL` to a URL when launching the editor allows access for that run only. Untick **Allow Remote Clients For This Run** to end that allowance. The saved setting is independent.

An editor where remote access was used before, on a machine with no such record yet, counts as switched on: apps signed in
or registered there, or the built-in tunnel ran (all kept in `Saved/MCP`). Otherwise, with Allow Remote Clients on, the
Output Log says at start that it is not switched on on this machine. Scoped tokens alone leave no such sign, so an editor
used only with them is switched on again in **Tools > Connect AI Apps**.

### Two doors

| Door | Who it is for | What it turns away |
| --- | --- | --- |
| **3001**, the Remote Access Port (loopback) | Everything that arrives there is treated as the internet; the tunnel forwards nowhere else. An MCP request (`/mcp`, or the `/connect/<code>` address an app paired through) needs a Bearer token: an OAuth access token, or a scoped token as an API key | the capability token, and a request naming another host (`421`) |
| **3000**, the local port | programs on this machine | a token-free request that a proxy forwarded or that names another host (DNS rebinding), and any request that names the public address |

What OAuth needs before an app holds a token answers without one: the metadata under `/.well-known/`, the sign-in routes
under `/oauth/` (registration, authorization with its approval page, token, revocation) and the home page `/`.

### OAuth 2.1

- **Discovery.** Protected resource metadata (RFC 9728) and authorization server metadata (RFC 8414, with RFC 9207 `iss`).
- **Tokens.** PKCE S256 only, and tokens bound to the address they were issued for (RFC 8707: a token request naming another
  address is answered `invalid_target` and the sign-in stays).
- **Renewal.** Refresh tokens are rotated, and any refresh token a sign-in rotated out, however many renewals ago, ends the
  whole sign-in when presented again (RFC 9700: each refresh token names its sign-in and is signed with that sign-in's own
  key, so no list of old tokens is kept).
- **Who an app is.** Apps identify themselves with a client metadata document (ChatGPT, claude.ai; `private_key_jwt` signed
  with the keys the document publishes is checked), or register themselves (Dynamic Client Registration; the page then says
  the name is not verified). The editor takes at most 20 registrations a minute and keeps 64 such apps, giving up the oldest
  that is neither signed in nor signing in, and refuses a new one while all 64 are. An app that registered with a secret
  sends it the way it registered, HTTP Basic unless it named `client_secret_post`.
- **When an app's document cannot be fetched**, the last one fetched within six hours stands in, but no key it names or that
  was fetched before verifies a signature while the current ones cannot be had (an app may have taken a leaked key out). Then
  the app is answered 503 `temporarily_unavailable` and keeps its sign-in; what the fetch ran into goes only to the Output
  Log.
- **Secrets.** Every secret the server hands out is saved only as its SHA-256.

### Links

One-time, 10 minutes by default (1 to 60), at most 4 open at once. A link is used up only by a sign-in it approves: one
refused on the way (asking only for what the link does not allow) leaves it for the next try. While a link is on screen, a
client that may see the editor's windows (`read_editor_ui`, a window screenshot) can read it too.

### Sign-ins in progress

10 minutes each. Anyone who can reach the address can start one for any app, so they share a limited room:

- **An app** holds at most 4 (a fifth replaces its oldest).
- **Apps not signed in now** share room for 32, and an app's only sign-in nobody acted on yet is never ended to make room for
  another app's: past that, a new app is answered `temporarily_unavailable` for a few minutes. Only a sign-in nobody acted on
  yet makes room: one you were asked about in the editor stays until it ends.
- **Apps already signed in** have room of their own, and a sign-in through a connect link always has room.
- **Sign-ins that are over** (declined, or handed to the app): the last 32 are kept, so declining many fills nothing.

## Settings

Project Settings, Plugins, **EngineWire**: the switch is on the card **In the cloud**, the rest under **Advanced**, **Remote
Access**. They are yours alone: no settings action reads or writes them, and `simulate_input` refuses a click or a key press
on that page and on the notifications that ask you to approve an app or a consent window. Those under **Advanced** can be
set while remote access is off, so your own **Public URL** is in place before anything opens.

| Setting | Default | What it does |
| --- | --- | --- |
| Allow Remote Clients | off | The switch on the card **In the cloud**. It counts only on a machine where it was switched on ([above](#one-machine-at-a-time)). Switching it off ends every connect link not used yet |
| Allow Remote Clients For This Run | off | Shown only while on. `ENGINEWIRE_REMOTE_URL` set to your tunnel's https address alone (`https://host`, without the `/mcp` path apps connect to) turns it on when the editor starts, with that address. It is never saved: the next start without the variable follows Allow Remote Clients. Unticking it ends only this run's allowance (remote access stays on while Allow Remote Clients is on); setting Allow Remote Clients takes over for the rest of the run |
| Use Built-In Tunnel | on | Used while Public URL is empty |
| Tunnel Server | `https://opentunnel.xyz` | The free hosted OpenTunnel server, or your own (https only) |
| Public URL | empty | Your own tunnel's https address (Cloudflare Tunnel, ngrok, the OpenTunnel CLI) forwarding to the Remote Access Port |
| Remote Access Port | 3001 | Loopback only; never point a tunnel at the native MCP port |
| Allow OAuth Sign-In | on | ChatGPT needs it |
| Allow Self-Registered Apps | on | Dynamic Client Registration. Off, an app that registered itself can neither sign in nor renew (it stops within Access Token Minutes; Sign out ends it at once) |
| Accept Scoped Tokens | on | A scoped token as `Authorization: Bearer` (claude.ai's API key option, API agents) |
| Access Token Minutes | 60 | How long an access token works before the app renews it |
| Sign-In Days | 30 | Counted from each use |

## Owner tools

Through `manage_tools`. They need `admin`, so only the capability token on this machine runs them:

| Action | What it does |
| --- | --- |
| `get_remote_access` | State, address, tunnel, whether the Remote Access Port is listening, apps |
| `create_connect_link` | A one-time link with the scopes, folders and minutes you name; needs an elevated consent grant |
| `list_remote_apps` | The apps that are signed in |
| `revoke_remote_app` | Signs out one app by id, or every app and every open link |
