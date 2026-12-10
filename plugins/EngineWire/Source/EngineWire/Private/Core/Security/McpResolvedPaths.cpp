#include "Core/Security/McpResolvedPaths.h"

#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"

namespace McpResolvedPaths
{
namespace
{
// A redirector to a redirector is followed this many hops; the editor keeps chains short, a cycle never ends.
constexpr int32 MaxRedirectHops = 8;

struct FWalk
{
	int32 Budget = McpMaxPayloadScanNodes;
	TSet<FString> Seen;
	FString Refusal;
};

IAssetRegistry& Registry()
{
	return FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
}

// The package an object path, package path or folder names, with no trailing separator: "" when the engine would not
// take it as a package name under a mounted root.
FString PackageOf(const FString& RootedPath)
{
	FString Package = FPackageName::ObjectPathToPackageName(RootedPath);
	while (Package.Len() > 1 && Package.EndsWith(TEXT("/")))
	{
		Package.LeftChopInline(1);
	}
	return FPackageName::IsValidLongPackageName(Package, true) ? Package : FString();
}

bool PackageExists(const FString& Package)
{
	return FindPackage(nullptr, *Package) != nullptr || FPackageName::DoesPackageExist(Package);
}

bool FolderExists(const FString& Folder)
{
	FString Directory;
	return Registry().PathExists(Folder) ||
		(FPackageName::TryConvertLongPackageNameToFilename(Folder + TEXT("/"), Directory) && IFileManager::Get().DirectoryExists(*Directory));
}

// Where a redirector at Package points (its package), or "" when no redirector is there. The registry keeps the
// destination as the DestinationObject tag (export text); a redirector made in this session is read from memory.
FString RedirectTarget(const FString& Package)
{
	TArray<FAssetData> Assets;
	Registry().GetAssetsByPackageName(FName(*Package), Assets, false);
	for (const FAssetData& Asset : Assets)
	{
		FString Destination;
		if (Asset.IsRedirector() && Asset.GetTagValue(FName(TEXT("DestinationObject")), Destination) && Destination != TEXT("None"))
		{
			return FPackageName::ObjectPathToPackageName(McpContentReference::UnwrapExportText(Destination));
		}
	}
	const FString ObjectPath = Package + TEXT(".") + FPackageName::GetShortName(Package);
	const UObjectRedirector* Loaded = FindObject<UObjectRedirector>(nullptr, *ObjectPath);
	return Loaded && Loaded->DestinationObject ? Loaded->DestinationObject->GetOutermost()->GetName() : FString();
}

// Why Value, naming content at Package, is refused, or "". A redirector there is followed, and each package on the way
// must be inside the prefixes too; where it points is not said, since that is content the caller may not see.
FString CheckPackage(const FString& Value, const FString& Key, const FString& Package)
{
	const FString Under = Key.IsEmpty() ? FString() : FString::Printf(TEXT(" (under \"%s\")"), *Key);
	if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
	{
		return FString::Printf(TEXT("'%s'%s names %s, outside the paths this caller may use."), *Value, *Under, *Package);
	}
	FString Hop = Package;
	for (int32 Index = 0; Index < MaxRedirectHops; ++Index)
	{
		Hop = RedirectTarget(Hop);
		if (Hop.IsEmpty())
		{
			return FString();
		}
		if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Hop))
		{
			return FString::Printf(TEXT("'%s'%s is a redirector to content outside the paths this caller may use."), *Value, *Under);
		}
	}
	// A chain still redirecting after the last hop checked (a long chain or a loop) leads somewhere unchecked.
	return RedirectTarget(Hop).IsEmpty()
		? FString()
		: FString::Printf(TEXT("'%s'%s is a redirector chain longer than %d hops."), *Value, *Under, MaxRedirectHops);
}

// A file path inside a mounted content folder (an absolute one, or one relative to the project: Content/TeamB/X.uasset)
// is that folder's package, whether the file exists yet or not.
FString CheckFile(const FString& Value, const FString& Key)
{
	const FString Full = FPaths::IsRelative(Value) ? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Value) : Value;
	FString Package;
	if (!FPackageName::TryConvertFilenameToLongPackageName(FPaths::ChangeExtension(Full, FString()), Package))
	{
		return FString();
	}
	const FString Valid = PackageOf(Package);
	return Valid.IsEmpty() ? FString() : CheckPackage(Value, Key, Valid);
}

// One piece of a value with no whitespace, written without a leading separator and holding one. A bare name is left
// to the resolvers that read one (path rooting, a class or Blueprint by name, an asset load), since only the handler
// knows whether "Cube" is a reference or the name of something new.
FString CheckRelative(const FString& Piece, const FString& Key)
{
	FString Value = Piece;
	McpNormalizeSlashes(Value);
	int32 Slash = INDEX_NONE;
	if (!Value.FindChar(TEXT('/'), Slash) || Slash == 0)
	{
		return FString();
	}
	const FString First = Value.Left(Slash);
	if (First.Equals(TEXT("Content"), ESearchCase::IgnoreCase) || First.Equals(TEXT("Plugins"), ESearchCase::IgnoreCase))
	{
		const FString File = CheckFile(Value, Key);
		if (!File.IsEmpty())
		{
			return File;
		}
	}
	// Rooted at a mount by its first segment (Game/TeamB/X, Engine/X): a content path whatever exists there. Rooted
	// under /Game: content when something is at that path, so a label or a MIME type ("image/png") is never refused.
	const FString Rooted = McpRootedContentPath(Value);
	const FString Package = PackageOf(Rooted);
	if (Package.IsEmpty())
	{
		return FString();
	}
	const bool bAtMount = Rooted.Equals(TEXT("/") + Value);
	return bAtMount || PackageExists(Package) || FolderExists(Package) ? CheckPackage(Piece, Key, Package) : FString();
}

FString CheckString(const FString& Text, const FString& Key)
{
	const FString Value = McpContentReference::UnwrapExportText(Text);
	// Every absolute path in it: the value itself, a type spec's, a list's, a command's.
	for (const FString& Embedded : McpContentReference::EmbeddedRootedPaths(Value))
	{
		const FString Canonical = McpCanonicalizeContentPath(Embedded, false);
		const FString Package = Canonical.IsEmpty() ? FString() : PackageOf(Canonical);
		// A path under no mounted root may be a file on disk inside a content folder.
		const FString Why = Package.IsEmpty() ? CheckFile(Embedded, Key) : CheckPackage(Embedded, Key, Package);
		if (!Why.IsEmpty())
		{
			return Why;
		}
	}
	for (const FString& Piece : McpContentReference::ListPieces(Value))
	{
		if (!McpContentReference::IsPathShaped(Piece) || McpIsUnrealRootedCandidate(Piece))
		{
			continue; // free text, or a content path read above
		}
		// A file path on disk (absolute, or relative to the project: Content/TeamB/X.uasset) is its folder's package;
		// a relative content path is rooted as handlers root it.
		const bool bRelativeContent = FPaths::IsRelative(Piece) && !Piece.StartsWith(TEXT("/")) && !Piece.StartsWith(TEXT("\\"));
		const FString Why = bRelativeContent ? CheckRelative(Piece, Key) : CheckFile(Piece, Key);
		if (!Why.IsEmpty())
		{
			return Why;
		}
	}
	return FString();
}

void WalkValue(const TSharedPtr<FJsonValue>& Value, const FString& Key, int32 Depth, FWalk& Walk);

void WalkObject(const TSharedPtr<FJsonObject>& Object, int32 Depth, FWalk& Walk)
{
	if (!Object.IsValid())
	{
		return;
	}
	for (const auto& Pair : Object->Values)
	{
		if (!Walk.Refusal.IsEmpty())
		{
			return;
		}
		const FString Key(*Pair.Key);
		if (!Walk.Seen.Contains(Key))
		{
			Walk.Seen.Add(Key);
			Walk.Refusal = CheckString(Key, FString());
		}
		WalkValue(Pair.Value, Key, Depth + 1, Walk);
	}
}

void WalkValue(const TSharedPtr<FJsonValue>& Value, const FString& Key, int32 Depth, FWalk& Walk)
{
	if (!Value.IsValid() || !Walk.Refusal.IsEmpty())
	{
		return;
	}
	if (Depth > McpMaxPayloadScanDepth || --Walk.Budget < 0)
	{
		// As at the pre-queue gate: a walk that stopped early proves nothing about what it never reached.
		Walk.Refusal = TEXT("This payload is too large or too deeply nested for path confinement to verify completely, so it was refused. Send fewer values or flatten it.");
		return;
	}
	if (Value->Type == EJson::String)
	{
		const FString Text = Value->AsString();
		if (!Walk.Seen.Contains(Text))
		{
			Walk.Seen.Add(Text);
			Walk.Refusal = CheckString(Text, Key);
		}
	}
	else if (Value->Type == EJson::Object)
	{
		WalkObject(Value->AsObject(), Depth, Walk);
	}
	else if (Value->Type == EJson::Array)
	{
		for (const TSharedPtr<FJsonValue>& Element : Value->AsArray())
		{
			WalkValue(Element, Key, Depth + 1, Walk);
		}
	}
}
} // namespace

FString Refusal(const TSharedPtr<FJsonObject>& Payload)
{
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted() || !Payload.IsValid())
	{
		return FString();
	}
	FWalk Walk;
	WalkObject(Payload, 0, Walk);
	return Walk.Refusal;
}

const TCHAR* RefusalCode()
{
	return McpAuthorizationCodes::PathNotPermitted;
}
} // namespace McpResolvedPaths
