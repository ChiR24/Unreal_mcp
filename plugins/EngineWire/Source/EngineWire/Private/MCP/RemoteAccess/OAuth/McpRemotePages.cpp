// The sign-in pages. Plain HTML under a policy that runs no script: the approval page is a form, the waiting page
// reloads itself with a meta refresh. Every value from a request or a client document is escaped.
#include "MCP/RemoteAccess/OAuth/McpRemoteEndpoints.h"

#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"

namespace
{
const TCHAR* const PageStyle = TEXT(R"CSS(
body{margin:0;background:#101317;color:#e7eaee;font:15px/1.5 system-ui,-apple-system,Segoe UI,sans-serif}
main{max-width:560px;margin:40px auto;padding:28px;background:#181c22;border:1px solid #2a3038;border-radius:12px}
.brand{margin:0 0 8px;color:#7fb2ff;font-weight:600;letter-spacing:.04em}
h1{font-size:21px;margin:0 0 16px}
dl{display:grid;grid-template-columns:110px 1fr;gap:6px 12px;margin:0 0 18px}
dt{color:#8b95a3}dd{margin:0;word-break:break-all}
.code{font:600 22px ui-monospace,Menlo,Consolas,monospace;letter-spacing:.12em;color:#ffd479}
.warn{background:#3a2c12;border:1px solid #6b5220;padding:8px 12px;border-radius:8px}
.error{background:#3d1717;border:1px solid #7a2a2a;padding:8px 12px;border-radius:8px}
.muted{color:#8b95a3;font-size:13px}
fieldset{border:1px solid #2a3038;border-radius:8px;margin:0 0 16px;padding:10px 14px}
label{display:block;margin:6px 0}
input[type=text],input[type=password]{box-sizing:border-box;width:100%;margin-top:4px;padding:8px;border-radius:6px;
border:1px solid #39414c;background:#0f1215;color:#e7eaee}
button{padding:9px 16px;border-radius:8px;border:1px solid #39414c;background:#232932;color:#e7eaee;font-size:15px;cursor:pointer}
button.primary{background:#2f6fd6;border-color:#2f6fd6}
button.deny{margin-top:14px;background:transparent}
details{margin:14px 0 0}summary{cursor:pointer;color:#b9c3cf}
)CSS");

FString Esc(const FString& Text)
{
	return McpRemoteHttp::HtmlEscape(Text);
}

FString Page(const FString& Title, const FString& Body, const FString& Head = FString())
{
	return FString(TEXT("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"))
		+ TEXT("<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">") + Head
		+ TEXT("<title>") + Esc(Title) + TEXT("</title><style>") + PageStyle + TEXT("</style></head><body><main>")
		+ TEXT("<p class=\"brand\">EngineWire</p>") + Body + TEXT("</main></body></html>");
}

FString HostOf(const FString& Url)
{
	const FString Origin = McpRemoteHttp::OriginOf(Url);
	const int32 At = Origin.Find(TEXT("://"));
	return At == INDEX_NONE ? Url : Origin.Mid(At + 3);
}

FString ScopeBox(const FMcpRemotePending& Pending, const TCHAR* Scope, const TCHAR* Text)
{
	return FString::Printf(TEXT("<label><input type=\"checkbox\" name=\"scope_%s\"%s> %s</label>"), Scope,
		Pending.Choice.Scopes.Contains(Scope) ? TEXT(" checked") : TEXT(""), Text);
}
}

namespace McpRemotePages
{
FString Consent(const FMcpRemotePending& Pending, bool bSelfRegistered, const FString& Error)
{
	FString Body = FString::Printf(TEXT("<h1>Connect <b>%s</b> to this Unreal editor?</h1>"), *Esc(Pending.ClientName));
	if (Pending.bSpentLink)
	{
		Body += TEXT("<p class=\"warn\">The connect link this app came with was already used or has expired, so the ")
			TEXT("editor's owner approves it here. Or make a new link (Tools &gt; Connect AI Apps) and add the app with it.</p>");
	}
	if (bSelfRegistered)
	{
		Body += TEXT("<p class=\"warn\">This app registered itself: the name above is its own claim, not verified.</p>");
	}
	if (McpRemoteHttp::IsLoopbackRedirect(Pending.RedirectUri))
	{
		Body += TEXT("<p class=\"warn\">It returns to a program on this computer, not to a cloud service.</p>");
	}
	// No project name: anyone who reaches the address can open this page, and a project's name may be a secret.
	Body += FString::Printf(TEXT("<dl><dt>App</dt><dd>%s</dd><dt>Returns to</dt><dd>%s</dd><dt>Code</dt>")
		TEXT("<dd class=\"code\">%s</dd></dl>"), *Esc(HostOf(Pending.ClientId)), *Esc(HostOf(Pending.RedirectUri)), *Esc(Pending.PairCode));
	if (!Error.IsEmpty())
	{
		Body += TEXT("<p class=\"error\">") + Esc(Error) + TEXT("</p>");
	}
	Body += TEXT("<form method=\"post\" action=\"/oauth/decide\"><input type=\"hidden\" name=\"id\" value=\"") + Esc(Pending.Id)
		+ TEXT("\"><fieldset><legend>It may</legend>")
		+ ScopeBox(Pending, TEXT("read"), TEXT("<b>Read</b>: look at levels, assets, settings and logs"))
		+ ScopeBox(Pending, TEXT("write"), TEXT("<b>Write</b>: create and change things"))
		+ ScopeBox(Pending, TEXT("destructive"), Pending.bAskedDestructive && !Pending.Choice.Scopes.Contains(TEXT("destructive"))
			? TEXT("<b>Destructive</b>: delete and overwrite <span class=\"muted\">(the app asked for this: tick it to allow)</span>")
			: TEXT("<b>Destructive</b>: delete and overwrite"))
		+ TEXT("<label>Only in these folders (comma-separated; empty for the whole project)<input type=\"text\" ")
		+ TEXT("name=\"paths\" placeholder=\"/Game/MyLevel, /Game/Props\" value=\"")
		+ Esc(FString::Join(Pending.Choice.Paths, TEXT(", "))) + TEXT("\"></label></fieldset>")
		+ TEXT("<button class=\"primary\" name=\"action\" value=\"editor\">Approve in the editor</button>")
		+ FString::Printf(TEXT("<p class=\"muted\">The editor then shows code <b>%s</b> with Approve and Deny. Approve only if ")
			TEXT("the codes match.</p>"), *Esc(Pending.PairCode))
		+ (McpRemoteEndpoints::TakesOwnerToken() ? FString(TEXT("<details><summary>Or approve here with this project's capability ")
			TEXT("token</summary><label>Capability token (Saved/MCP/capability-token)<input type=\"password\" name=\"owner_token\" ")
			TEXT("autocomplete=\"off\"></label><button name=\"action\" value=\"token\">Approve with the token</button></details>"))
			: FString(TEXT("<p class=\"muted\">This address is decrypted outside the editor, so the capability token is not asked ")
			TEXT("for here. Without the editor's window, make a connect link (Tools &gt; Connect AI Apps) and add the app with it.</p>")))
		+ TEXT("<button class=\"deny\" name=\"action\" value=\"deny\">Deny</button></form>");
	return Page(TEXT("Connect ") + Pending.ClientName + TEXT(" to Unreal"), Body);
}

FString Waiting(const FMcpRemotePending& Pending)
{
	const FString Refresh = FString::Printf(TEXT("<meta http-equiv=\"refresh\" content=\"2;url=/oauth/wait?id=%s\">"),
		*Esc(McpRemoteHttp::UrlEncode(Pending.Id)));
	const FString Body = FString::Printf(TEXT("<h1>Approve in the Unreal editor</h1><p>The editor shows a notification for ")
		TEXT("<b>%s</b> with this code:</p><p class=\"code\">%s</p><p class=\"muted\">Approve there if the codes match. This ")
		TEXT("page goes on by itself.</p>"), *Esc(Pending.ClientName), *Esc(Pending.PairCode));
	return Page(TEXT("Waiting for the editor"), Body, Refresh);
}

FString Message(const FString& Title, const FString& Text)
{
	return Page(Title, TEXT("<h1>") + Esc(Title) + TEXT("</h1><p>") + Esc(Text) + TEXT("</p>"));
}

FString Home(const FMcpRemoteConfig& Config)
{
	const FString Body = FString::Printf(TEXT("<h1>Unreal Editor</h1><p>This address is an Unreal editor that AI apps ")
		TEXT("can use through EngineWire.</p><p>To connect ChatGPT or Claude, open <b>Tools &gt; Connect AI Apps</b> in the ")
		TEXT("editor and paste the link it gives into the app's custom connector.</p><p class=\"muted\">MCP ")
		TEXT("endpoint: %s/mcp (sign-in required)</p>"), *Esc(Config.Origin));
	return Page(TEXT("EngineWire"), Body);
}

void ShowToBrowser(const FParsedHttpRequest& Request, FMcpRemoteReply& Reply)
{
	// A person who opens a link or the MCP address in a browser gets a page that says what it is for. Apps ask for no
	// HTML and keep the JSON answer; the page keeps its status and WWW-Authenticate challenge too.
	if (Request.Method != TEXT("GET") || !Request.Accept.Contains(TEXT("text/html")))
	{
		return;
	}
	const FString Body = McpRemoteConfig::FindConnectCode(Request.Path) != INDEX_NONE
		? Message(TEXT("This is a connect link, not a web page"), TEXT("Paste it into the AI app as its server address. ")
			TEXT("ChatGPT, on the web: Plugins, Add, Add custom MCP server, with OAuth. claude.ai: Customize, Connectors, Add ")
			TEXT("custom connector. Opening it here does not use it up."))
		: Home(McpRemoteConfig::Get());
	FMcpRemoteReply Browser = McpRemoteHttp::Html(Reply.Status, Body);
	Browser.Headers.Append(Reply.Headers);
	Reply = MoveTemp(Browser);
}
}
