#include "Domains/Log/McpLogReaders.h"

#include "Algo/Reverse.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpReplyJudge.h"
#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Log/McpLogWords.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace McpLogReaders
{
const TCHAR* const NamesUnread = TEXT("?");

FString OwnerOf(const FMcpCapabilityPrincipal& Principal)
{
	const FString Owner = McpCapabilityPrincipal::CallOwner(Principal);
	return Principal.IsPathRestricted() ? Owner + TEXT("\n") + FString::Join(Principal.AllowedPathPrefixes, TEXT("\n")) : Owner;
}

FString CallerNow()
{
	const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
	return Active ? OwnerOf(*Active) : FString();
}

bool Owns(const FMcpCapabilityPrincipal& Viewer, const FString& Caller)
{
	return !Viewer.IsPathRestricted() || (!Caller.IsEmpty() && Caller == OwnerOf(Viewer));
}

FString NamedNow(const FString& Line)
{
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return FString();
	}
	if (UE::IsSavingPackage() || IsGarbageCollecting())
	{
		return NamesUnread; // a find by name is not allowed now
	}
#if MCP_HAS_FIND_ALL_OBJECTS_FAST
	TSet<FString> Packages;
	TArray<UObject*> Found;
	TArray<FString> Outside;
	McpLogWords::ForEachName(Line, [&Packages, &Found, &Outside](FName Word)
	{
		if (McpLogWords::Supplied(Word))
		{
			return;
		}
		Found.Reset();
		Outside.Reset();
		StaticFindAllObjectsFast(Found, UObject::StaticClass(), Word);
		for (const UObject* Object : Found)
		{
			// An actor and a component count as their level's map, anything else as its outermost package.
			const FString Package = McpCapabilityPrincipal::PackageCountedFor(Object);
			if (McpCapabilityPrincipal::ActiveRequestPermitsReference(Package))
			{
				return;
			}
			Outside.Add(Package);
		}
		Packages.Append(Outside);
	});
	return FString::Join(Packages.Array(), TEXT(" "));
#else
	return Line.IsEmpty() ? FString() : FString(NamesUnread);
#endif
}

TArray<FString> NamedEach(const FString& Text)
{
	if (UE::IsSavingPackage() || IsGarbageCollecting())
	{
		return {FString(NamesUnread)}; // a find by name is not allowed now
	}
#if MCP_HAS_FIND_ALL_OBJECTS_FAST
	TArray<FString> Named;
	TArray<UObject*> Found;
	McpLogWords::ForEachName(Text, [&Named, &Found](FName Word)
	{
		Found.Reset();
		StaticFindAllObjectsFast(Found, UObject::StaticClass(), Word);
		TSet<FString> Packages;
		for (const UObject* Object : Found)
		{
			Packages.Add(McpCapabilityPrincipal::PackageCountedFor(Object));
		}
		if (Packages.Num() > 0)
		{
			Named.AddUnique(FString::Join(Packages.Array(), TEXT(" ")));
		}
	});
	return Named;
#else
	return Text.IsEmpty() ? TArray<FString>() : TArray<FString>{FString(NamesUnread)};
#endif
}

FString ActiveNamedOf(const TArray<FString>& Named)
{
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return FString();
	}
	TArray<FString> Outside;
	for (const FString& Word : Named)
	{
		if (Word == NamesUnread)
		{
			return NamesUnread;
		}
		TArray<FString> Packages;
		Word.ParseIntoArray(Packages, TEXT(" "));
		// A word one of whose objects lies within its reach told it nothing of another team's, as NamedNow passes it over.
		if (!Packages.ContainsByPredicate([](const FString& Package) { return McpCapabilityPrincipal::ActiveRequestPermitsReference(Package); }))
		{
			Outside.Append(Packages);
		}
	}
	return FString::Join(Outside, TEXT(" "));
}

bool MayShow(const FMcpCapabilityPrincipal& Viewer, const FString& Shown, const FString& Named)
{
	if (!Viewer.IsPathRestricted())
	{
		return true;
	}
	if (Named == NamesUnread)
	{
		return false;
	}
	// The judge reads the permits of the request being served, so it is served as the viewer (a subscriber is judged
	// from the log's own task, where no request is).
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Viewer);
	const TSet<FString> NamedByRequest; // none: a log line is no request's echo
	McpReplyJudge::FJudge Judge(Viewer, NamedByRequest);
	uint8 Reach = McpReplyJudge::ReachNone;
	int32 Replaced = 0;
	Judge.Text(Shown, Reach, Replaced);
	Judge.Text(Named, Reach, Replaced);
	return (Reach & McpReplyJudge::ReachOutside) == 0;
}

bool MayRead(const FMcpCapabilityPrincipal& Viewer, const FString& Caller, const FString& Shown, const FString& Named)
{
	return Owns(Viewer, Caller) && MayShow(Viewer, Shown, Named);
}

bool ActiveOwns(const FString& Caller)
{
	const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
	return !Active || Owns(*Active, Caller);
}

bool ActiveMayShow(const FString& Shown, const FString& Named)
{
	const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
	return !Active || MayShow(*Active, Shown, Named);
}

FString ActiveShownText(const FString& Text)
{
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return Text;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines, false);
	Lines.RemoveAll([](const FString& Line)
	{
		return !ActiveMayShow(EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(Line), NamedNow(Line));
	});
	return FString::Join(Lines, TEXT("\n"));
}

FReadAs::FReadAs(const FString& RequestId)
	: bKnown(McpPrequeueGate::FindRequestPrincipal(RequestId, Caller))
	, Scope(bKnown ? &Caller : McpCapabilityPrincipal::ActiveRequestPrincipal())
{
}

TArray<FString> SplitAlternatives(const FString& Contains)
{
	// "LoadMap|Bringing World" is how a grep user spells "either". Read as one literal it matched nothing and answered
	// "Read 0 of 0" with no hint why.
	TArray<FString> Parts;
	Contains.ParseIntoArray(Parts, TEXT("|"), /*InCullEmpty=*/true);
	TArray<FString> Out; // each once: a filter repeating one word searched every line for it each time
	for (FString& Each : Parts)
	{
		Out.AddUnique(Parts.Num() > 1 ? Each.TrimStartAndEnd() : Each);
	}
	return Out;
}

bool ContainsAny(const FString& Text, const TArray<FString>& Alternatives)
{
	for (const FString& Each : Alternatives)
	{
		if (Text.Contains(Each, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

TArray<FString> ShowMatches(const TArray<FString>& Candidates, const TArray<FString>& Callers, const TArray<FString>& Named,
                            const TArray<FString>& Alternatives, int32 MaxLines, int32& OutMatched)
{
	const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
	const bool bHeld = Active && Active->IsPathRestricted();
	TArray<FString> Out;
	OutMatched = 0;
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		if (bHeld && !Owns(*Active, Callers.IsValidIndex(Index) ? Callers[Index] : FString()))
		{
			continue;
		}
		// A held caller's line is judged as shown, so it is shown whatever the cap; anyone else's only while it counts.
		const FString Shown = bHeld || Alternatives.Num() > 0 || Out.Num() < MaxLines
			? EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(FMcpLogHistory::KeepDiagnosticFileName(Candidates[Index]))
			: FString();
		const bool bMatch = (Alternatives.Num() == 0 || ContainsAny(Shown, Alternatives)) &&
			(!bHeld || MayShow(*Active, Shown, Named.IsValidIndex(Index) ? Named[Index] : FString()));
		OutMatched += bMatch ? 1 : 0;
		if (bMatch && Out.Num() < MaxLines)
		{
			Out.Add(Shown);
		}
	}
	Algo::Reverse(Out);
	return Out;
}

bool RefuseWholeEditorRecord(const FString& What, FString& OutWhy)
{
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return false;
	}
	OutWhy = FString::Printf(TEXT("%s the whole editor, every caller's work and every path's: none of it lies under this "
		"caller's paths. Nothing was done."), *What);
	return true;
}
} // namespace McpLogReaders
