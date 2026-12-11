// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset preflight_submit (McpPreflight.h): the change read, the heads that differ read from the server, the
// facts handed to rule set submit.dl, and the conflicts, warnings and blast radius it derives reported.

#include "Preflight/McpPreflight.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpPreflight
{
namespace
{
using McpDatalog::FValue;

FValue PfSym(const FString& Text) { return FValue::Symbol(Text); }

McpDatalog::FFactSet PfFacts(const FRead& Read)
{
	McpDatalog::FFactSet Facts;
	auto Managed = [&Read](const FString& Package) {
		return Read.Roots.ContainsByPredicate([&Package](const FString& Root) { return Package.StartsWith(Root + TEXT("/")); });
	};
	TSet<FString> Judged;
	auto Manage = [&](const FString& Package) {
		if (Managed(Package) && !Judged.Contains(Package))
		{
			Judged.Add(Package);
			Facts.Add(TEXT("managed"), {PfSym(Package)});
		}
	};
	for (const FPackage& P : Read.Packages)
	{
		const FValue Name = PfSym(P.Package);
		Manage(P.Package);
		if (!P.Op.IsEmpty()) Facts.Add(TEXT("change"), {Name, PfSym(P.Op)});
		Facts.Add(TEXT("state"), {Name, PfSym(P.File.Class), PfSym(P.File.State.Who)});
		if (P.bOnServer) Facts.Add(TEXT("on_server"), {Name});
		if (P.bLocal) Facts.Add(TEXT("local"), {Name});
		if (P.bModified) Facts.Add(TEXT("modified"), {Name});
		if (P.bDiffers) Facts.Add(TEXT("differs"), {Name});
		if (P.bUnsaved) Facts.Add(TEXT("unsaved"), {Name});
		if (!P.Map.IsEmpty()) Facts.Add(TEXT("actor_of"), {Name, PfSym(P.Map)});
		if (P.bDiffers && !P.bHeadRead) Facts.Add(TEXT("head_unread"), {Name});
		for (const FString& Dep : P.Deps)
		{
			Facts.Add(TEXT("dep"), {Name, PfSym(Dep)});
			Manage(Dep);
		}
		for (const FString& Dep : P.HeadDeps)
		{
			Facts.Add(TEXT("head_dep"), {Name, PfSym(Dep)});
			Manage(Dep);
		}
	}
	return Facts;
}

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
		: Kind == TEXT("head_unread") ? TEXT("its head revision could not be read from the server: references from it are not judged")
		: Kind == TEXT("unreported") ? TEXT("the provider gave no state for it: whether it is held, changed or behind the server is not judged")
		: Kind == TEXT("affects_held") ? TEXT("in the blast radius, and held by another user")
																	 : TEXT("");
}

TArray<TSharedPtr<FJsonValue>> PfRows(const McpDatalog::FEngine& Rules, const TCHAR* Relation, const FRead& Read)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, Relation))
	{
		const TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("kind"), Row[0].Text);
		Item->SetStringField(TEXT("package"), Row[1].Text);
		if (!Row[2].Text.IsEmpty()) Item->SetStringField(TEXT("other"), Row[2].Text);
		if (!Row[3].Text.IsEmpty()) Item->SetStringField(TEXT("who"), Row[3].Text);
		Item->SetStringField(TEXT("detail"), PfDetail(Row[0].Text));
		if (const FPackage* P = Read.Packages.FindByPredicate([&Row](const FPackage& Each) { return Each.Package == Row[1].Text; }); P && !P->HeadWhy.IsEmpty() && Row[0].Text == TEXT("head_unread"))
		{
			Item->SetStringField(TEXT("why"), P->HeadWhy);
		}
		Out.Add(MakeShared<FJsonValueObject>(Item));
	}
	return Out;
}
} // namespace

bool HandlePreflightSubmit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	TArray<FString> Roots = McpGetStringListField(Payload, TEXT("paths"), TEXT("path"));
	for (FString& Root : Roots)
	{
		Root.TrimStartAndEndInline(), Root.RemoveFromEnd(TEXT("/"));
	}
	Roots = Roots.IsEmpty() ? TArray<FString>{TEXT("/Game")} : Roots;
	if (Roots.ContainsByPredicate([](const FString& Root) { return !FPackageName::IsValidLongPackageName(Root + TEXT("/X")); }))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("paths are content roots such as /Game or /Game/Maps."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	FRead Read;
	FString Why, Code;
	if (!ReadChange(Roots, McpGetStringListField(Payload, TEXT("packages"), TEXT("package")), Read, Why, Code))
	{
		Bridge.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	ReadHeads(Read);
	McpDatalog::FEngine Rules;
	if (!McpRuleSets::Run(TEXT("submit"), PfFacts(Read), Rules, Why))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The submit rules did not run: %s"), *Why), TEXT("RULES_FAILED"));
		return true;
	}
	const TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	const FString Verdict = McpRuleSets::Sorted(Rules, TEXT("verdict")).Num() > 0 ? McpRuleSets::Sorted(Rules, TEXT("verdict"))[0][0].Text : TEXT("clean");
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
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("blast")))
	{
		Blast.Add(MakeShared<FJsonValueString>(Row[0].Text));
	}
	Out->SetArrayField(TEXT("change"), Change);
	Out->SetArrayField(TEXT("conflicts"), PfRows(Rules, TEXT("conflict"), Read));
	Out->SetArrayField(TEXT("warnings"), PfRows(Rules, TEXT("warning"), Read));
	Out->SetNumberField(TEXT("blastRadiusCount"), Blast.Num());
	if (Blast.Num() > 200) Blast.SetNum(200);
	Out->SetArrayField(TEXT("blastRadius"), Blast);
	TArray<TSharedPtr<FJsonValue>> Unchanged;
	for (const FString& Each : Read.Unchanged) Unchanged.Add(MakeShared<FJsonValueString>(Each));
	if (!Unchanged.IsEmpty()) Out->SetArrayField(TEXT("unchanged"), Unchanged);
	Out->SetNumberField(TEXT("packagesJudged"), Read.Packages.Num());
	Out->SetNumberField(TEXT("headsDiffering"), HeadsDiffer);
	Out->SetNumberField(TEXT("headsRead"), HeadsRead);
	McpHandlerUtils::MarkNoAssetsChanged(Out);
	const int32 Conflicts = Out->GetArrayField(TEXT("conflicts")).Num();
	Bridge.SendAutomationResponse(Socket, RequestId, true,
		Change.IsEmpty() ? FString::Printf(TEXT("Nothing to submit under %s (%s)."), *FString::Join(Roots, TEXT(", ")), *Read.Provider)
			: FString::Printf(TEXT("%d files in the change, %s: %d conflicts, blast radius %d packages (%s)."), Change.Num(), *Verdict, Conflicts, Blast.Num() > 0 ? Out->GetIntegerField(TEXT("blastRadiusCount")) : 0, *Read.Provider),
		Out);
	return true;
}
} // namespace McpPreflight
