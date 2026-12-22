# Remote access: ChatGPT, claude.ai and other cloud AI apps

ChatGPT and claude.ai run in the cloud, so they cannot reach `127.0.0.1:3000`. Remote access gives the editor a public
https address and an OAuth sign-in, so one of these apps can drive your editor from anywhere, and nobody else can. It is
off by default.

That address, and so every one-time link, runs over [OpenTunnel](https://opentunnel.xyz), a free open-source tunnel
([source](https://github.com/anomalyco/opentunnel), MIT). The plugin has its own client for it, so there is nothing to
install and no account to make. To use another tunnel, give its address as the **Public URL**.

## Connect an app

1. In the editor, click the **MCP** item in the status bar. It opens Project Settings, Plugins, **EngineWire**, which
   starts with **Connect AI apps**. The same controls are on the **EngineWire Remote Access** page and in
   **Tools > Connect AI Apps**.
2. Choose what the next app may do (look; make changes; delete things) and, optionally, the one folder it may touch.
   Click **Switch on and make a one-time link** (**Make a one-time link** once remote access is on). Within a few seconds
   the editor has its address (`https://<random>.<id>.opentunnel.xyz/mcp`) and the link shows, with the minutes it has
   left: click **Copy**. It goes away once an app has used it. The text below the link says what it allows: a box you
   tick or clear afterwards counts for the next link, not for this one.
3. Paste the link into the app within 10 minutes:
   - **ChatGPT** (web): Plugins, **+**, **Add custom MCP server**. Paste the link as the **Server URL**, choose **OAuth**
     as the authentication, confirm, then **Create as a plugin** and install it. Use this form: a plugin that ChatGPT
     writes when asked in a chat is files in its own sandbox and never reaches the editor. Which plans may add a custom
     MCP server is ChatGPT's rule ([Connecting custom MCP servers in ChatGPT](https://help.openai.com/en/articles/12584461-connecting-custom-mcp-servers-in-chatgpt)).
   - **claude.ai**: Customize, Connectors, **Add custom connector**. Paste the link as the server URL, keep the sign-in
     on (Claude's published identity), then **Add** and **Connect**.

   The app's sign-in window opens and closes by itself: the link approves the first app that uses it, and then works for
   no one else. The app keeps that address; it renews its own tokens and stays signed in for 30 days after its last use
   (**Sign-In Days**).
4. In a chat, turn the connector on (ChatGPT: the plugin; claude.ai: **+**, Connectors) and ask for editor work.

**Connect AI apps** lists every connected app with a **Sign out** button. A signed-out app is refused on its next request.

Remote access stays on when the editor restarts, until you switch **Allow Remote Clients** off there. While it is on, the
status bar's **MCP** item reads **remote on**.

The Output Log (category `LogMcpRemoteAccess`) has one line for each request from the internet, whether the editor
answers it itself (sign-in, metadata, a refusal) or serves it at `/mcp`, and one for each finished sign-in. A line says
what came in, for `/mcp` the call by name, the app it came as, and the status it was answered with, such as
`Remote access: POST /mcp tools/call unreal execute manage_level.get_summary by ChatGPT (oauth:...) from the internet,
answered 200 in 4 ms; its result follows as request ...`; the result's own line, `tools/call completed: <request>`, comes
when the call is done. Those lines show how far an app got; none at all means the app never reached the editor. A link's
code, query strings, tokens, session ids, a search's words and a call's parameters are never logged.

An app that reaches the editor's plain address (`.../mcp`) without a link gets a sign-in page instead. You approve it
there with the capability token from `Saved/MCP/capability-token`, or with **Approve** on the editor notification that
shows the same code as the page. So does an app that comes back with a link that was already used or has expired: the
page says so, and a new link avoids the approval.

## What a remote app can and cannot do

- It gets the scopes and folder you chose: `read`, `write` and `destructive`, never `admin`. A call outside them is
  refused (`SCOPE_NOT_GRANTED`, `PATH_NOT_PERMITTED`).
- Whatever its scopes, it is refused these, since each makes the editor run or compile code on your computer with your
  rights (`REMOTE_NOT_PERMITTED`): `execute_python`; `create_cpp_class`, `edit_cpp_class` and `remove_cpp_class`;
  `run_ubt` and `package_project` (UnrealBuildTool and the Automation Tool compile the project's C++ and compile and
  run its C# build rules, `.Build.cs` and `.Target.cs`); and the console commands that compile or load native code
  (`LiveCoding` and its `LiveCoding.*` commands and variables, `Module`). Blueprints and materials it edits still
  compile in the editor, as they do for any client.
- For the same reason it cannot place, retarget or wire a Blueprint call that runs code of its choosing whenever the
  Blueprint runs (a construction script as soon as its actor is placed): Python's `Execute Python Command`, its
  advanced form, `Execute Python Script` and its node, `Force Enable Python At Runtime`; `Execute Console Command` and
  the Console Variables Editor's calls that run commands or set variables by name; `Launch URL` and `Launch External
  Url`; and `Execute Tool` of the AI assistant toolsets (`REMOTE_NOT_PERMITTED`). That holds in every graph edit: adding a node, a node written from code or a
  graph patch, a node pointed at another function, and a value or wire given to such a call's inputs. A local caller
  needs what `execute_python` needs: no folder limit (`PATH_NOT_PERMITTED`) and the `destructive` scope
  (`SCOPE_NOT_GRANTED`).
- Python's own settings (startup scripts, script folders, remote execution) are held to the same rule in
  `set_project_setting` and `set_preferences`, and neither sets a `LiveCoding` or `Module` console variable for a remote
  app, as `console_command` does not.
- It cannot make links, list or sign out apps, or change settings: those need `admin`, which only your own token holds.
- It is listed two tools: `unreal` (marked as changing the editor) and `unreal_look` (marked `readOnlyHint`; search,
  describe, and execute of capabilities whose effect is `read`). ChatGPT uses `readOnlyHint` to classify a tool: by
  default it asks you to confirm a call of `unreal` and runs `unreal_look` calls without asking. That confirmation is
  ChatGPT's, not the editor's, and it can be skipped: an approval you let ChatGPT remember for the conversation, or an
  app or workspace policy that allows the tool, lets later changes run without a prompt. The scopes and folder above
  are what the editor itself enforces. A change sent to `unreal_look` is refused with `READ_ONLY_TOOL` and the same call
  to send to `unreal`. Clients on this machine keep the one `unreal` tool.
- Remote apps hold at most half of the editor's sessions (8 of 16) and notification streams (8 of 16). At that share,
  a new remote session ends the least recently used remote one without a call running (that app gets HTTP 404 and starts
  a new session, as MCP says), so remote apps never lock out the clients on this machine.

## How it is secured

- **The address**: the built-in tunnel client is [OpenTunnel's protocol](https://github.com/anomalyco/opentunnel/blob/dev/docs/protocol.md)
  written into the plugin (nothing to install). The public name is a random 26-character label under the tunnel's own
  certificate, so it appears in no certificate transparency log. TLS ends inside the editor: the tunnel service relays
  ciphertext only. The tunnel's key, token and name are kept in `Saved/MCP/tunnel/<server>/` (each file created readable
  by your account only, on Windows too) and survive restarts.
- **Two doors**: the tunnel forwards only to the **Remote Access Port** (3001, loopback). Everything that arrives there is
  treated as the internet: an MCP request (`/mcp`, or the `/connect/<code>` address an app paired through) needs a
  Bearer token (an OAuth access token, or a scoped token as an API key), the capability token is refused there, and a
  request naming another host is refused (421). What OAuth needs before an app holds a token answers without one: the
  metadata under `/.well-known/`, the sign-in routes under `/oauth/` (registration, authorization with its approval
  page, token, revocation) and the home page `/`. The local port (3000) refuses
  a token-free request that a proxy forwarded or that names another host (DNS rebinding), and any request that names the
  public address.
- **OAuth 2.1**: protected resource metadata (RFC 9728), authorization server metadata (RFC 8414, with RFC 9207 `iss`),
  PKCE S256 only, tokens bound to the address they were issued for (RFC 8707), refresh tokens rotated, and any refresh
  token a sign-in rotated out, however many renewals ago, ends the whole sign-in when presented again (RFC 9700: each
  refresh token names its sign-in and is signed with that sign-in's own key, so no list of old tokens is kept). Apps
  identify themselves with a client metadata document (ChatGPT, claude.ai; `private_key_jwt` signed with the keys the
  document publishes is checked), or register themselves (Dynamic Client Registration; the page then says the name is
  not verified; the editor keeps 64 such apps and refuses a new one while all 64 are signed in; an app that registered
  with a secret sends it the way it registered, HTTP Basic unless it named `client_secret_post`). Every secret the
  server hands out is saved only as its SHA-256.
- **Links**: one-time, 10 minutes by default (1 to 60), at most 4 open at once. While a link is on screen, a client that
  may see the editor's windows (`read_editor_ui`, a window screenshot) can read it too.

## Settings

Project Settings, Plugins, **EngineWire Remote Access** (yours alone: no settings action reads or writes them, and
`simulate_input` refuses a click or a key press on them, on **Connect AI apps** and on the notifications that ask you to
approve an app or a consent window).

| Setting | Default | |
| --- | --- | --- |
| Allow Remote Clients | off | The switch in **Connect AI apps**, first on this page. Switching it off ends every connect link not used yet |
| Allow Remote Clients For This Run | off | Shown only while on. `ENGINEWIRE_REMOTE_URL` set to your tunnel's https address alone (`https://host`, without the `/mcp` path apps connect to) turns it on when the editor starts, with that address. It is never saved: the next start without the variable follows Allow Remote Clients. Unticking it ends only this run's allowance (remote access stays on while Allow Remote Clients is on); setting Allow Remote Clients, here or in **Connect AI apps**, takes over for the rest of the run |
| Use Built-In Tunnel | on | Used while Public URL is empty |
| Tunnel Server | `https://opentunnel.xyz` | The free hosted OpenTunnel server, or your own (https only) |
| Public URL | empty | Your own tunnel's https address (Cloudflare Tunnel, ngrok, the OpenTunnel CLI) forwarding to the Remote Access Port |
| Remote Access Port | 3001 | Loopback only; never point a tunnel at the native MCP port |
| Allow OAuth Sign-In | on | ChatGPT needs it |
| Allow Self-Registered Apps | on | Dynamic Client Registration. Off, an app that registered itself can neither sign in nor renew (it stops within Access Token Minutes; Sign out ends it at once) |
| Accept Scoped Tokens | on | A scoped token as `Authorization: Bearer` (claude.ai's API key option, API agents) |
| Access Token Minutes | 60 | |
| Sign-In Days | 30 | Counted from each use |

## Owner tools

Through `manage_tools` (needs `admin`, so only the capability token on this machine): `get_remote_access` (state,
address, tunnel, whether the Remote Access Port is listening, apps), `create_connect_link` (scopes, folders, minutes; needs an elevated consent grant),
`list_remote_apps`, `revoke_remote_app` (one app by id, or every app and every open link).
