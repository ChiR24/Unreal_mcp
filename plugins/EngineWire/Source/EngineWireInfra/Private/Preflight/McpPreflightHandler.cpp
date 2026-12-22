// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset preflight_submit (McpPreflight.h): the call read and checked, its work started (McpPreflightStart.cpp),
// and, once the heads are in, the facts handed to rule set submit.dl and the conflicts, warnings and blast radius it
// derives reported as the request's latent reply.

#include "Preflight/McpPreflight.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Misc/PackageName.h"

namespace McpPreflight
{
namespace
{
using McpDatalog::FValue;

// budgetSeconds: its default, and the most one call may ask for.
constexpr double PfDefaultBudget = 20.0;
constexpr double PfMaxBudget = 120.0;
// head_unread warnings listed (headsUnread counts them all).
constexpr int32 PfUnreadListed = 200;

const TCHAR* PfDetail(const FString& Kind)
{
	return Kind == TEXT("locked_by_other") ? TEXT("another user holds it: the submit fails or overwrites their work")
		: Kind == TEXT("not_at_head") ? TEXT("the server has a newer revision; a binary file cannot be merged, so submitting overwrites it")
		: Kind == TEXT("conflicted") ? TEXT("a merge or resolve is pending on it")
		: Kind == TEXT("other_branch") ? TEXT("checked out or changed on another branch")
		: Kind == TEXT("unsaved") ? TEXT("the editor holds changes not saved to the file: the submit would send it without them")
		: Kind == TEXT("map_left_out") ? TEXT("an actor's own file is submitted but its map, here only, is not: at head the actor is in no level")
		: Kind == TEXT("missing_dependency") ? TEXT("it refers to a package this copy has and the server does not, left out of the change")
		: Kind == TEXT("deleted_while_referenced") ? TEXT("the change deletes a package the head revision of this one, not in the change, still refers to")
		: Kind == TEXT("submits_reference_to_deleted") ? TEXT("submitted still referring to a package the change deletes")
		: Kind == TEXT("broken_reference") ? TEXT("submitted referring to a package that exists neither here nor on the server")
		: Kind == TEXT("fix_left_out") ? TEXT("its copy here no longer refers to the deleted package (a rename's fixup): it belongs in the change")
		: Kind == TEXT("edited_unlocked") ? TEXT("changed here without holding its lock: another user could take it meanwhile")
		: Kind == TEXT("orphaned_actor") ? TEXT("the change deletes the map, and this actor's own file stays on the server")
		: Kind == TEXT("head_unread") ? TEXT("its head revision was not read from the server (why says why): what it refers to at head is not judged")
		: Kind == TEXT("unreported") ? TEXT("the provider gave no state for it: whether it is held, changed or behind the server is not judged")
		: Kind == TEXT("affects_held") ? TEXT("in the blast radius, and held by another user")
																	 : TEXT("");
}

// What an unread head leaves unjudged (submit.dl): one outside the change, while the change deletes a package, can hide
// a conflict; one of the change's own files can only make a break the server already has look new; any other only
// leaves the blast radius short.
const TCHAR* PfUnreadDetail(const FPackage& P, bool bDeletes)
{
	return !P.Op.IsEmpty() ? TEXT("its head revision was not read from the server (why says why): a conflict on it may be a break the server's head already has, which would not block")
		: bDeletes ? TEXT("its head revision was not read from the server (why says why): whether it still refers to a package the change deletes is not judged, so the verdict is unchecked")
				   : TEXT("its head revision was not read from the server (why says why): the blast radius may miss it; the verdict does not depend on it");
}

TArray<TSharedPtr<FJsonValue>> PfRows(const McpDatalog::FEngine& Rules, const TCHAR* Relation, const FRead& Read)
{
	const bool bDeletes = Read.Packages.ContainsByPredicate([](const FPackage& P) { return P.Op == TEXT("delete"); });
	TMap<FString, const FPackage*> ByName;
	for (const FPackage& P : Read.Packages)
	{
		ByName.Add(P.Package, &P);
	}
	TArray<TSharedPtr<FJsonValue>> Out;
	int32 Unread = 0;
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, Relation))
	{
		const bool bUnread = Row[0].Text == TEXT("head_unread");
		if (bUnread && ++Unread > PfUnreadListed)
		{
			continue;
		}
		const TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("kind"), Row[0].Text);
		Item->SetStringField(TEXT("package"), Row[1].Text);
		if (!Row[2].Text.IsEmpty()) Item->SetStringField(TEXT("other"), Row[2].Text);
		if (!Row[3].Text.IsEmpty()) Item->SetStringField(TEXT("who"), Row[3].Text);
		const FPackage* const* P = ByName.Find(Row[1].Text);
		Item->SetStringField(TEXT("detail"), bUnread && P ? PfUnreadDetail(**P, bDeletes) : PfDetail(Row[0].Text));
		if (bUnread && P && !(*P)->HeadWhy.IsEmpty())
		{
			Item->SetStringField(TEXT("why"), (*P)->HeadWhy);
		}
		Out.Add(MakeShared<FJsonValueObject>(Item));
	}
	return Out;
}

// The reply, judged now: as the request's latent reply, so only what its caller may see is counted or named.
void PfAnswer(UEngineWireSubsystem& Self, FCall& Call)
{
	FRead& Read = Call.Read;
	KeepPermitted(Read, [](const FString& Path) { return McpCapabilityPrincipal::ActiveRequestPermitsPath(Path); });
	McpDatalog::FEngine Rules;
	FString Why;
	if (!McpRuleSets::Run(TEXT("submit"), Facts(Read), Rules, Why))
	{
		Self.SendAutomationError(Call.Socket, Call.RequestId, FString::Printf(TEXT("The submit rules did not run: %s"), *Why), TEXT("RULES_FAILED"));
		return;
	}
	const TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	const TArray<TArray<FValue>> Verdicts = McpRuleSets::Sorted(Rules, TEXT("verdict"));
	const FString Verdict = Verdicts.Num() > 0 ? Verdicts[0][0].Text : TEXT("clean");
	Out->SetStringField(TEXT("verdict"), Verdict);
	Out->SetStringField(TEXT("provider"), Read.Provider);
	TArray<TSharedPtr<FJsonValue>> Change, Blast;
	int32 HeadsRead = 0, HeadsDiffer = 0;
	for (const FPackage& P : Read.Packages)
	{
		HeadsDiffer += P.bDiffers ? 1 : 0, HeadsRead += P.bHeadRead ? 1 : 0;
		if (P.Op.IsEmpty())
		{
			continue;
		}
		const TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("package"), P.Package), Item->SetStringField(TEXT("op"), P.Op), Item->SetStringField(TEXT("class"), P.File.Class);
		Item->SetStringField(TEXT("file"), P.File.File);
		if (!P.Map.IsEmpty()) Item->SetStringField(TEXT("actorOf"), P.Map);
		Change.Add(MakeShared<FJsonValueObject>(Item));
	}
	int32 HeadsUnread = 0;
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("warning")))
	{
		HeadsUnread += Row[0].Text == TEXT("head_unread") ? 1 : 0;
	}
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("blast")))
	{
		Blast.Add(MakeShared<FJsonValueString>(Row[0].Text));
	}
	Out->SetArrayField(TEXT("change"), Change);
	Out->SetArrayField(TEXT("conflicts"), PfRows(Rules, TEXT("conflict"), Read));
	Out->SetArrayField(TEXT("warnings"), PfRows(Rules, TEXT("warning"), Read));
	const int32 BlastCount = Blast.Num();
	Out->SetNumberField(TEXT("blastRadiusCount"), BlastCount);
	if (Blast.Num() > 200) Blast.SetNum(200);
	Out->SetArrayField(TEXT("blastRadius"), Blast);
	TArray<TSharedPtr<FJsonValue>> Unchanged;
	for (const FString& Each : Read.Unchanged) Unchanged.Add(MakeShared<FJsonValueString>(Each));
	if (!Unchanged.IsEmpty()) Out->SetArrayField(TEXT("unchanged"), Unchanged);
	Out->SetNumberField(TEXT("packagesJudged"), Read.Packages.Num());
	Out->SetNumberField(TEXT("headsDiffering"), HeadsDiffer);
	Out->SetNumberField(TEXT("headsRead"), HeadsRead);
	Out->SetNumberField(TEXT("headsUnread"), HeadsUnread);
	Out->SetNumberField(TEXT("budgetSeconds"), Call.Budget);
	const double Spent = FPlatformTime::Seconds() - Call.Start;
	Out->SetNumberField(TEXT("secondsSpent"), FMath::RoundToDouble(Spent * 1000.0) / 1000.0);
	McpHandlerUtils::MarkNoAssetsChanged(Out);
	const int32 Conflicts = Out->GetArrayField(TEXT("conflicts")).Num();
	const FString Unread = HeadsUnread > 0 ? FString::Printf(TEXT(", %d head revisions unread (head_unread)"), HeadsUnread) : FString();
	Self.SendAutomationResponse(Call.Socket, Call.RequestId, true,
		Change.IsEmpty() ? FString::Printf(TEXT("Nothing to submit under %s (%s)."), *FString::Join(Read.Roots, TEXT(", ")), *Read.Provider)
			: FString::Printf(TEXT("%d files in the change, %s: %d conflicts, blast radius %d packages%s (%s, %.1f s)."), Change.Num(), *Verdict, Conflicts, BlastCount, *Unread, *Read.Provider, Spent),
		Out);
}

bool PfRefuse(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& Why, const FString& Code)
{
	Bridge.SendAutomationError(Socket, RequestId, Why, Code);
	return true;
}
} // namespace

void Answer(const TSharedRef<FCall>& Call)
{
	UEngineWireSubsystem* Self = Call->Bridge.Get();
	if (!Self || Call->bDone)
	{
		return;
	}
	Call->bDone = true;
	Self->RunLatentReply(Call->RequestId, TEXT("manage_asset preflight_submit"), [Self, Call]() { PfAnswer(*Self, *Call); });
}

bool HandlePreflightSubmit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	TArray<FString> Roots = McpGetStringListField(Payload, TEXT("paths"), TEXT("path"));
	const bool bRootsSent = !Roots.IsEmpty();
	// a caller held to paths judges its own content when it names no roots: those of its prefixes that are content paths
	Roots = bRootsSent ? Roots : McpCapabilityPrincipal::ActiveRequestPathPrefixes();
	for (FString& Root : Roots)
	{
		Root.TrimStartAndEndInline(), Root.RemoveFromEnd(TEXT("/"));
	}
	const auto NotContent = [](const FString& Root) { return !FPackageName::IsValidLongPackageName(Root + TEXT("/X")); };
	if (!bRootsSent)
	{
		Roots.RemoveAll(NotContent);
	}
	Roots = !Roots.IsEmpty() ? Roots : TArray<FString>{TEXT("/Game")};
	if (Roots.ContainsByPredicate(NotContent))
	{
		return PfRefuse(Bridge, RequestId, Socket, TEXT("paths are content roots such as /Game or /Game/Maps."), TEXT("INVALID_ARGUMENT"));
	}
	const double Budget = GetJsonNumberField(Payload, TEXT("budgetSeconds"), PfDefaultBudget);
	if (!FMath::IsFinite(Budget) || Budget < 0.0 || Budget > PfMaxBudget)
	{
		return PfRefuse(Bridge, RequestId, Socket, FString::Printf(TEXT("budgetSeconds is 0 to %g seconds."), PfMaxBudget), TEXT("INVALID_ARGUMENT"));
	}
	const TArray<FString> Named = McpGetStringListField(Payload, TEXT("packages"), TEXT("package"));
	for (const FString& Each : Named)
	{
		const FString Package = FPackageName::ObjectPathToPackageName(Each.TrimStartAndEnd());
		if (!UnderRoots(Package, Roots))
		{
			return PfRefuse(Bridge, RequestId, Socket, FString::Printf(TEXT("%s lies outside paths (%s): the change is judged under its roots, so name a root that holds it."),
				*Package, *FString::Join(Roots, TEXT(", "))), TEXT("INVALID_ARGUMENT"));
		}
	}
	ISourceControlModule& Module = ISourceControlModule::Get();
	if (!Module.IsEnabled() || !Module.GetProvider().IsAvailable())
	{
		return PfRefuse(Bridge, RequestId, Socket, TEXT("Source control is off or not connected: turn it on with manage_asset source_control (sourceControlOp enable) and a provider (Perforce, Subversion, Git)."),
			TEXT("SOURCE_CONTROL_DISABLED"));
	}
	const TSharedRef<FCall> Call = MakeShared<FCall>();
	Call->Bridge = &Bridge, Call->RequestId = RequestId, Call->Socket = Socket, Call->Named = Named;
	Call->Start = FPlatformTime::Seconds(), Call->Budget = Budget;
	Call->bRootsSent = bRootsSent, Call->Read.Roots = Roots, Call->Read.Provider = Module.GetProvider().GetName().ToString();
	Call->Dirs = RootFolders(Roots);
	// the states, the change and the heads come back later; the call answers as its latent reply
	Begin(Call);
	return true;
}
} // namespace McpPreflight
