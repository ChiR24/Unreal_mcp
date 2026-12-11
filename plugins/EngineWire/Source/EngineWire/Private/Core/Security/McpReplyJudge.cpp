#include "Core/Security/McpReplyJudge.h"

#include "Core/Security/McpReplyScope.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Engine/World.h"
#include "Misc/PackageName.h"

namespace McpReplyJudge
{
namespace
{
// Deeper than this a reply is not read: what lies there is left out, as content that could not be judged.
constexpr int32 MaxDepth = 64;

// The map a package answers to: a play-in-editor copy (UEDPIE_<n>_<Map>) its source map's; an actor or object kept in
// a file of its own beside a level (/<Mount>/__ExternalActors__/<map>/<X>/<YY>/<id>) that level's map, and a folder of
// such files the folder of the map it mirrors.
FString AnswersTo(const FString& Package)
{
	const FString Played = UWorld::RemovePIEPrefix(Package);
	for (const TCHAR* Mirror : {TEXT("/__ExternalActors__"), TEXT("/__ExternalObjects__")})
	{
		const int32 At = Played.Find(Mirror, ESearchCase::IgnoreCase);
		const int32 After = At + FCString::Strlen(Mirror);
		if (At <= 0 || (After < Played.Len() && Played[After] != TEXT('/')))
		{
			continue;
		}
		TArray<FString> Segments;
		Played.Mid(After).ParseIntoArray(Segments, TEXT("/"));
		Segments.SetNum(Segments.Num() > 3 ? Segments.Num() - 3 : Segments.Num());
		return Segments.IsEmpty() ? Played.Left(At) : Played.Left(At) + TEXT("/") + FString::Join(Segments, TEXT("/"));
	}
	return Played;
}

bool IsMounted(const FString& Package)
{
	int32 Slash = INDEX_NONE;
	const FString Root = Package.Mid(1).FindChar(TEXT('/'), Slash) ? Package.Left(Slash + 1) : Package;
	return McpContentReference::IsUnderFixedRoot(Package) || FPackageName::MountPointExists(Root + TEXT("/"));
}
} // namespace

FString PackageOf(const FString& Rooted)
{
	const FString Canonical = McpCanonicalizeContentPath(Rooted, false);
	FString Package = Canonical.IsEmpty() ? FString() : FPackageName::ObjectPathToPackageName(Canonical);
	while (Package.Len() > 1 && Package.EndsWith(TEXT("/")))
	{
		Package.LeftChopInline(1);
	}
	return Package;
}

FJudge::FJudge(const FMcpCapabilityPrincipal& InPrincipal, const TSet<FString>& InNamed)
	: Principal(InPrincipal)
	, Named(InNamed)
{
}

bool FJudge::IsAbovePrefix(const FString& Package) const
{
	return Principal.AllowedPathPrefixes.ContainsByPredicate([&Package](const FString& Prefix)
	{
		return McpCapabilityAuthorization::IsPathWithinPrefix(Prefix, Package);
	});
}

uint8 FJudge::Judge(const FString& Path)
{
	if (const uint8* Known = Verdicts.Find(Path))
	{
		return *Known;
	}
	const FString Package = PackageOf(Path);
	const FString Owner = Package.IsEmpty() ? FString() : AnswersTo(Package);
	const uint8 Reach = Owner.IsEmpty() ? ReachOutside
		: Named.Contains(Package) || Named.Contains(Owner) || !IsMounted(Owner) ? ReachNone
		: McpCapabilityPrincipal::ActiveRequestPermitsPath(Owner) ? ReachInside
		: McpCapabilityPrincipal::ActiveRequestPermitsReference(Owner) || IsAbovePrefix(Owner) ? ReachNone
		: ReachOutside;
	Verdicts.Add(Path, Reach);
	return Reach;
}

FString FJudge::Text(const FString& In, uint8& Reach, int32& Replaced)
{
	FString Out;
	int32 Copied = 0;
	for (const McpContentReference::FRootedSpan& Span : McpContentReference::RootedPathSpans(In))
	{
		const uint8 Each = Judge(Span.Path);
		Reach |= Each;
		if (Each & ReachOutside)
		{
			Out += In.Mid(Copied, Span.Start - Copied);
			Out += McpReplyScope::Placeholder;
			Copied = Span.Start + Span.Len;
			++Replaced;
		}
	}
	return Copied == 0 ? In : Out + In.Mid(Copied);
}

FOut FJudge::Value(const TSharedPtr<FJsonValue>& In, int32 Depth)
{
	FOut Out;
	Out.Value = In;
	if (!In.IsValid() || (In->Type != EJson::String && In->Type != EJson::Array && In->Type != EJson::Object))
	{
		return Out;
	}
	if (Depth >= MaxDepth)
	{
		Out.Value.Reset();
		Out.Reach = ReachOutside;
		return Out;
	}
	if (In->Type == EJson::String)
	{
		const FString Now = Text(In->AsString(), Out.Reach, Out.Replaced);
		Out.Value = Out.Replaced > 0 ? MakeShared<FJsonValueString>(Now) : In;
		return Out;
	}
	if (In->Type == EJson::Object)
	{
		Out = Object(In->AsObject(), Depth + 1);
		Out.Value = Out.Object == In->AsObject() ? In : MakeShared<FJsonValueObject>(Out.Object);
		return Out;
	}
	TArray<TSharedPtr<FJsonValue>> Kept;
	bool bChanged = false;
	for (const TSharedPtr<FJsonValue>& Each : In->AsArray())
	{
		const FOut Entry = Value(Each, Depth + 1);
		if (Entry.Reach & ReachOutside)
		{
			++Out.Omitted;
			bChanged = true;
			continue;
		}
		Out.Reach |= Entry.Reach;
		Out.Replaced += Entry.Replaced;
		Out.Omitted += Entry.Omitted;
		bChanged |= Entry.Value != Each;
		Kept.Add(Entry.Value);
	}
	Out.Value = bChanged ? MakeShared<FJsonValueArray>(Kept) : In;
	return Out;
}

FOut FJudge::Object(const TSharedPtr<FJsonObject>& In, int32 Depth)
{
	FOut Out;
	Out.Object = In;
	if (!In.IsValid())
	{
		return Out;
	}
	const TSharedPtr<FJsonObject> Rebuilt = MakeShared<FJsonObject>();
	bool bChanged = false;
	for (const auto& Field : In->Values)
	{
		const FString Key(*Field.Key);
		uint8 KeyReach = ReachNone;
		int32 KeyReplaced = 0;
		Text(Key, KeyReach, KeyReplaced);
		const FOut Entry = (KeyReach & ReachOutside) ? FOut() : Value(Field.Value, Depth);
		if ((KeyReach & ReachOutside) || (Field.Value.IsValid() && !Entry.Value.IsValid()))
		{
			++Out.Omitted;
			bChanged = true;
			continue;
		}
		Out.Reach |= KeyReach | Entry.Reach;
		Out.Replaced += Entry.Replaced;
		Out.Omitted += Entry.Omitted;
		bChanged |= Entry.Value != Field.Value;
		Rebuilt->SetField(Key, Entry.Value);
	}
	Out.Object = bChanged ? Rebuilt : In;
	return Out;
}
} // namespace McpReplyJudge
