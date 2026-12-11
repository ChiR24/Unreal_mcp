#include "Core/Security/McpResolvedPaths.h"

#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"
#include "Foundation/BridgeHelpers/Security/McpRedirectChain.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Misc/PackageName.h"
#include "Misc/Paths.h"

namespace McpResolvedPaths
{
namespace
{
struct FWalk
{
	int32 Budget = McpMaxPayloadScanNodes;
	TSet<FString> Seen;
	FString Refusal;
};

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

// Why Value, naming content at Package, is refused, or "". Permits judges Package itself. A redirector there is
// followed, and each package on the way must be inside the prefixes; where it points is not said, since that is content
// the caller may not see.
FString CheckPackageWith(const FString& Value, const FString& Key, const FString& Package, bool (*Permits)(const FString&))
{
	const FString Under = Key.IsEmpty() ? FString() : FString::Printf(TEXT(" (under \"%s\")"), *Key);
	if (!Permits(Package))
	{
		return FString::Printf(TEXT("'%s'%s names %s, outside the paths this caller may use."), *Value, *Under, *Package);
	}
	switch (McpRedirectChain::Follow(Package, [](const FString& Hop) { return McpCapabilityPrincipal::ActiveRequestPermitsPath(Hop); }))
	{
	case McpRedirectChain::EVerdict::LeavesPaths:
		return FString::Printf(TEXT("'%s'%s is a redirector to content outside the paths this caller may use."), *Value, *Under);
	case McpRedirectChain::EVerdict::TooLong:
		return FString::Printf(TEXT("'%s'%s is a redirector chain longer than %d hops."), *Value, *Under, McpRedirectChain::MaxHops);
	case McpRedirectChain::EVerdict::Unread:
		return FString::Printf(TEXT("'%s'%s names a package the editor could not read yet, so where it leads is unknown; try again once the editor has finished loading its assets."), *Value, *Under);
	default:
		return FString();
	}
}

// A full path or a file on disk, which a handler may write: inside the prefixes.
FString CheckPackage(const FString& Value, const FString& Key, const FString& Package)
{
	return CheckPackageWith(Value, Key, Package, &McpCapabilityPrincipal::ActiveRequestPermitsPath);
}

// A relative content path, which a handler roots as a reference (McpRootedContentPath): inside the prefixes, or the
// engine's own content and classes. Anything a handler then writes is held where it is saved.
FString CheckReference(const FString& Value, const FString& Key, const FString& Package)
{
	return CheckPackageWith(Value, Key, Package, &McpCapabilityPrincipal::ActiveRequestPermitsReference);
}

// A file path inside a mounted content folder (an absolute one, or one relative to the project: Content/TeamB/X.uasset)
// is that folder's package, whether the file exists yet or not. A file whose name makes no package name (a source file
// with a space or a second dot in its name) is judged by the nearest content folder it sits in.
FString CheckFile(const FString& Value, const FString& Key)
{
	FString Full = FPaths::IsRelative(Value) ? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Value) : Value;
	FPaths::NormalizeFilename(Full);
	FPaths::CollapseRelativeDirectories(Full);
	FString Package;
	const FString Valid = FPackageName::TryConvertFilenameToLongPackageName(FPaths::ChangeExtension(Full, FString()), Package)
		? PackageOf(Package) : FString();
	if (!Valid.IsEmpty())
	{
		return CheckPackage(Value, Key, Valid);
	}
	for (FString Folder = FPaths::GetPath(Full); !Folder.IsEmpty() && Folder != TEXT("/"); Folder = FPaths::GetPath(Folder))
	{
		FString Path;
		if (FPackageName::TryConvertFilenameToLongPackageName(Folder + TEXT("/"), Path) && FPackageName::IsValidPath(Path))
		{
			Path.RemoveFromEnd(TEXT("/"));
			const FString Under = Key.IsEmpty() ? FString() : FString::Printf(TEXT(" (under \"%s\")"), *Key);
			return McpCapabilityPrincipal::ActiveRequestPermitsPath(Path)
				? FString() : FString::Printf(TEXT("'%s'%s lies in %s, outside the paths this caller may use."), *Value, *Under, *Path);
		}
	}
	return FString();
}

// The whole of a value (or of one list entry) as a file path on disk: an absolute one, or one relative to the project's
// Content or Plugins folder. Spaces are kept, since a project folder or a source file's name may hold one.
FString CheckFilePath(const FString& Text, const FString& Key)
{
	FString Path = Text.TrimStartAndEnd();
	McpNormalizeSlashes(Path);
	if (Path.IsEmpty() || Path.Contains(TEXT("\n")) || McpIsUnrealRootedCandidate(Path))
	{
		return FString();
	}
	const bool bInProject = Path.StartsWith(TEXT("Content/"), ESearchCase::IgnoreCase) || Path.StartsWith(TEXT("Plugins/"), ESearchCase::IgnoreCase);
	return !FPaths::IsRelative(Path) || bInProject ? CheckFile(Path, Key) : FString();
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
	// Rooted at a mount by its first segment (Game/TeamB/X, Engine/X): a content path, whatever exists there, held as
	// handlers root it (inside the prefixes or the engine's own). Rooted under /Game it may as well be a label, a ratio
	// or a MIME type ("image/png"): one inside the caller's paths is followed through any redirector there; one outside
	// is held where a handler roots it as content (McpRootedContentPath, McpClassifyProjectPath), by the prefixes alone,
	// so no reply turns on what exists outside.
	const FString Rooted = McpRootedContentPathUnheld(Value);
	const FString Package = PackageOf(Rooted);
	if (Package.IsEmpty())
	{
		return FString();
	}
	const bool bAtMount = Rooted.Equals(TEXT("/") + Value);
	return bAtMount || McpCapabilityPrincipal::ActiveRequestPermitsPath(Package) ? CheckReference(Piece, Key, Package) : FString();
}

FString CheckString(const FString& Text, const FString& Key)
{
	const FString Value = McpContentReference::UnwrapExportText(Text);
	// The whole value as a file on disk first, before it is cut into pieces at its spaces and separators.
	const FString WholeFile = CheckFilePath(Value, Key);
	if (!WholeFile.IsEmpty())
	{
		return WholeFile;
	}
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
			// free text, a content path read above, or one entry of a list of files on disk, spaces and all
			const FString PieceFile = Piece == Value ? FString() : CheckFilePath(Piece, Key);
			if (!PieceFile.IsEmpty())
			{
				return PieceFile;
			}
			continue;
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
