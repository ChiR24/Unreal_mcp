#include "Core/Security/McpReplyScope.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpReplyJudge.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Async/Async.h"

namespace McpReplyScope
{
const TCHAR* const Placeholder = TEXT("[outside this caller's paths]");

namespace
{
constexpr int32 MaxKeptRequests = 256;
constexpr int32 MaxNamedPerRequest = 512;
constexpr int32 MaxSaidPerRequest = 1024;
constexpr int32 MaxNamedDepth = 32;

// What each open request named, as its caller wrote it, oldest first (game thread only).
TMap<FString, TSet<FString>> GNamed;
TArray<FString> GOrder;

// The packages Text names as the request's handlers read it: each rooted path in it, and each relative piece rooted the
// way a handler roots one (Props/Crate under /Game, Engine/X at its mount), which roots none outside the caller's
// paths: a relative name typed as a search is no key to a listing of what matches it.
void AddNamed(const FString& Text, TSet<FString>& Named, TSet<FString>& Said)
{
	// The words it said as well (an actor's label, whole and word by word), which its reply may say back as it names its
	// packages: a reply that echoes them says nothing of whether another team's level holds such a label.
	for (int32 Start = 0, Index = 0; Index <= Text.Len() && Said.Num() < MaxSaidPerRequest; ++Index)
	{
		if (Index == Text.Len() || !(FChar::IsAlnum(Text[Index]) || Text[Index] == TEXT('_')))
		{
			Said.Add(Text.Mid(Start, Index - Start));
			Start = Index + 1;
		}
	}
	const FString Whole = Text.TrimStartAndEnd();
	if (Said.Num() < MaxSaidPerRequest && !Whole.StartsWith(TEXT("/")))
	{
		Said.Add(Whole);
	}
	const FString Value = McpContentReference::UnwrapExportText(Text);
	for (const FString& Rooted : McpContentReference::EmbeddedRootedPaths(Value))
	{
		const FString Package = McpReplyJudge::PackageOf(Rooted);
		if (!Package.IsEmpty() && Named.Num() < MaxNamedPerRequest)
		{
			Named.Add(Package);
		}
	}
	for (const FString& Piece : McpContentReference::ListPieces(Value))
	{
		const FString Package = McpContentReference::IsPathShaped(Piece) && Piece.Contains(TEXT("/")) && !Piece.StartsWith(TEXT("/"))
			? McpReplyJudge::PackageOf(McpRootedContentPath(Piece)) : FString();
		if (!Package.IsEmpty() && Named.Num() < MaxNamedPerRequest)
		{
			Named.Add(Package);
		}
	}
}

void AddNamed(const TSharedPtr<FJsonValue>& Value, TSet<FString>& Named, TSet<FString>& Said, int32 Depth)
{
	if (!Value.IsValid() || Depth > MaxNamedDepth)
	{
		return;
	}
	if (Value->Type == EJson::String)
	{
		AddNamed(Value->AsString(), Named, Said);
	}
	else if (Value->Type == EJson::Array)
	{
		for (const TSharedPtr<FJsonValue>& Each : Value->AsArray())
		{
			AddNamed(Each, Named, Said, Depth + 1);
		}
	}
	else if (Value->Type == EJson::Object && Value->AsObject().IsValid())
	{
		for (const auto& Field : Value->AsObject()->Values)
		{
			AddNamed(FString(*Field.Key), Named, Said);
			AddNamed(Field.Value, Named, Said, Depth + 1);
		}
	}
}
} // namespace

void Remember(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
	if (RequestId.IsEmpty() || !Payload.IsValid())
	{
		return;
	}
	TSet<FString> Named, Said;
	AddNamed(MakeShared<FJsonValueObject>(Payload), Named, Said, 0);
	Said.Remove(FString());
	Named.Append(Said); // words never begin with '/', packages always do
	if (GOrder.Num() >= MaxKeptRequests && !GNamed.Contains(RequestId))
	{
		GNamed.Remove(GOrder[0]);
		GOrder.RemoveAt(0);
	}
	GOrder.Remove(RequestId);
	GOrder.Add(RequestId);
	GNamed.Add(RequestId, MoveTemp(Named));
}

void Forget(const FString& RequestId)
{
	if (GNamed.Remove(RequestId) > 0)
	{
		GOrder.Remove(RequestId);
	}
}

TOptional<FMcpCapabilityPrincipal> HeldCaller(const FString& RequestId)
{
	FMcpCapabilityPrincipal Caller;
	if (McpPrequeueGate::FindRequestPrincipal(RequestId, Caller) && Caller.IsPathRestricted())
	{
		return Caller;
	}
	return {};
}

bool MovedToGameThread(const FString& RequestId, TFunction<void()> Send)
{
	if (IsInGameThread() || !HeldCaller(RequestId))
	{
		return false;
	}
	AsyncTask(ENamedThreads::GameThread, MoveTemp(Send));
	return true;
}

FHeldReply::FHeldReply(const FString& InRequestId)
	: RequestId(InRequestId)
	, Held(HeldCaller(InRequestId))
{
	if (Held)
	{
		AsCaller.Emplace(&Held.GetValue());
	}
}

FHeldReply::~FHeldReply()
{
	if (Held)
	{
		Forget(RequestId);
	}
}

const FMcpCapabilityPrincipal* FHeldReply::Caller() const
{
	return MCP_OPTIONAL_PTR(Held);
}

bool Confine(const FMcpCapabilityPrincipal& Principal, const FString& RequestId, FString& Message,
             TSharedPtr<FJsonObject>& Result)
{
	const TSet<FString>* Kept = GNamed.Find(RequestId);
	const TSet<FString> Named = Kept ? *Kept : TSet<FString>();
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
	McpReplyJudge::FJudge Judge(Principal, Named);
	uint8 Reach = McpReplyJudge::ReachNone;
	int32 InMessage = 0;
	Message = Judge.Text(Message, Reach, InMessage);
	const McpReplyJudge::FOut Out = Judge.Object(Result, 0);
	if (Out.Replaced + Out.Omitted == 0)
	{
		return InMessage > 0;
	}
	// Rebuilt above wherever it lost anything, so the warning goes on the reply's own copy. It gives no number: how many
	// entries went would say how much other content there is.
	Result = Out.Object;
	McpHandlerUtils::AppendWarning(Result, FString::Printf(
		TEXT("This reply was held to the paths this caller may use: entries naming other content were left out (a count "
			 "beside them set to what is left, or withheld), and paths naming it replaced with %s."), Placeholder));
	return true;
}
} // namespace McpReplyScope
