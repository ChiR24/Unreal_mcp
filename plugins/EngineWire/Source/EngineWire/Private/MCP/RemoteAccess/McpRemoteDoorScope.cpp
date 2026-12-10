// The door scope of each request on the native transport: whether it came through the remote door, the endpoint its token
// must be bound to, and the one Output Log line every remote request ends with.

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"

namespace
{
// The door scope of the request this thread handles: a pointer to a stack object, so the thread-local stays trivial.
thread_local McpRemoteDoor::FScope* GDoorScope = nullptr;

McpRemoteDoor::FScope* RemoteScope()
{
	return GDoorScope && GDoorScope->bRemote ? GDoorScope : nullptr;
}

// What the internet sent goes into the log as one line of plain characters, never longer than Max.
FString Printable(const FString& Text, int32 Max)
{
	FString Out = Text.Left(Max);
	for (int32 Index = 0; Index < Out.Len(); ++Index)
	{
		Out[Index] = Out[Index] < 32 || Out[Index] == 127 ? TEXT('?') : Out[Index];
	}
	return Out;
}

// A connect link's code is a secret until it is spent: the path keeps only where it was, found by the rule routing
// reads it by (any letter case), so no spelling that reaches the connect route logs its code. A query never gets here
// (the request's Path is what comes before its '?').
FString LoggedPath(const FString& Path)
{
	const int32 Code = McpRemoteConfig::FindConnectCode(Path);
	return Code == INDEX_NONE ? Printable(Path, 256) : Printable(Path.Left(Code), 256) + TEXT("...");
}

// An app signed in with OAuth by the name it gave, beside its sign-in; a scoped token by its profile.
FString CallerName(const FString& Identity)
{
	if (Identity.StartsWith(TEXT("oauth:")))
	{
		for (const FMcpRemoteGrant& Grant : McpRemoteStore::ListGrants())
		{
			if (Identity.Equals(TEXT("oauth:") + Grant.Id, ESearchCase::CaseSensitive) && !Grant.ClientName.IsEmpty())
			{
				return FString::Printf(TEXT("%s (%s)"), *Printable(Grant.ClientName, 64), *Identity);
			}
		}
	}
	return Identity;
}
}

namespace McpRemoteDoor
{
FScope::FScope(bool bInRemote)
	: bRemote(bInRemote)
	, Previous(GDoorScope)
{
	GDoorScope = this;
}

FScope::~FScope()
{
	GDoorScope = Previous;
	if (!bRemote)
	{
		return;
	}
	if (Request.IsEmpty())
	{
		// An idle connection a browser opens ahead of need ends here too: it is no request.
		UE_LOG(LogMcpRemoteAccess, Verbose, TEXT("Remote access: a connection from the internet sent no complete request"));
		return;
	}
	const FString Who = Caller.IsEmpty() ? FString() : TEXT(" by ") + CallerName(Caller);
	const FString Answer = Status ? FString::Printf(TEXT("answered %d"), Status) : FString(TEXT("closed unanswered"));
	const FString Then = Streamed.IsEmpty() ? FString() : TEXT("; its result follows as request ") + Streamed;
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: %s%s%s from the internet, %s in %.0f ms%s"), *Request, *Call, *Who,
		*Answer, (FPlatformTime::Seconds() - StartedAt) * 1000.0, *Then);
}

bool IsRemoteRequest()
{
	return RemoteScope() != nullptr;
}

void SetResource(const FString& Resource)
{
	if (GDoorScope)
	{
		GDoorScope->Resource = Resource;
	}
}

FString CurrentResource()
{
	return RemoteScope() ? GDoorScope->Resource : FString();
}

void NoteRequest(const FParsedHttpRequest& Request)
{
	if (FScope* Scope = RemoteScope())
	{
		Scope->Request = Printable(Request.Method, 16) + TEXT(" ") + LoggedPath(Request.Path);
		Scope->StartedAt = FPlatformTime::Seconds();
	}
}

void NoteCall(const FString& Method, const TSharedPtr<FJsonObject>& Params)
{
	FScope* Scope = RemoteScope();
	if (!Scope)
	{
		return;
	}
	// Names only: never a value that carries the app's content (a search's words, a call's params).
	FString Tool, Operation, Capability, Group, Action;
	const TSharedPtr<FJsonObject>* Arguments = nullptr;
	if (Method == TEXT("tools/call") && Params.IsValid() && Params->TryGetStringField(TEXT("name"), Tool)
		&& Params->TryGetObjectField(TEXT("arguments"), Arguments) && Arguments && Arguments->IsValid())
	{
		(*Arguments)->TryGetStringField(TEXT("operation"), Operation);
		(*Arguments)->TryGetStringField(TEXT("capability"), Capability);
		(*Arguments)->TryGetStringField(TEXT("tool"), Group);
		(*Arguments)->TryGetStringField(TEXT("action"), Action);
	}
	const FString Named = !Capability.IsEmpty() || Group.IsEmpty() ? Capability
		: Action.IsEmpty() ? Group : Group + TEXT(".") + Action;
	FString Call;
	for (const FString& Part : { Method, Tool, Operation, Named })
	{
		Call += Part.IsEmpty() ? FString() : TEXT(" ") + Printable(Part, 96);
	}
	Scope->Call = Call;
}

void NoteCaller(const FMcpCapabilityPrincipal& Principal)
{
	FScope* Scope = RemoteScope();
	if (Scope && Principal.bAuthenticated)
	{
		Scope->Caller = Printable(Principal.Identity, 96);
	}
}

void NoteStatus(int32 Status)
{
	FScope* Scope = RemoteScope();
	if (Scope && Scope->Status == 0)
	{
		Scope->Status = Status;
	}
}

void NoteStreamed(const FString& RequestId)
{
	if (FScope* Scope = RemoteScope())
	{
		Scope->Streamed = RequestId;
	}
}
}
