#include "Foundation/McpCapabilityAuthorization.h"

#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"

// Payload path collection for the pre-queue gate.
//
// Split out of McpCapabilityAuthorization.cpp so both files stay under the
// plugin's 250 pure-line ceiling; `CollectPayloadPaths` remains declared in
// McpCapabilityAuthorization.h and is the same namespace, so no caller changes.
//
// The rule this file exists to enforce: CANONICALIZE, THEN CHECK. Comparing a
// raw payload string against a literal `/Game/` prefix is what let `/Content/...`,
// `\Content\...` and bare-relative aliases walk past path confinement and get
// rooted afterwards by the handler.
//
// The scan is BOUNDED and therefore fallible. Every early return caused by a
// bound sets `bTruncated`, because a scan that stopped early proves nothing
// about the values it never reached; the gate turns that into a refusal rather
// than admitting a request on an incomplete answer.

namespace McpCapabilityAuthorization
{
namespace
{
// Bounds for the payload path scan (McpCapabilityAuthorization.h).
constexpr int32 MaxScanDepth = McpMaxPayloadScanDepth;
constexpr int32 MaxScanNodes = McpMaxPayloadScanNodes;

struct FScanState
{
	FMcpPayloadPathScan* Out = nullptr;
	int32 NodeBudget = MaxScanNodes;
	// Set when the principal is path-restricted. Only then does the scan widen to
	// bare-relative values and to path-shaped values with no trustworthy
	// canonical form, so an unrestricted principal keeps its previous behaviour.
	bool bStrict = false;
	TSet<FString> Seen;
	// The payload's top-level key the scan is under (FMcpPayloadPathScan::TargetKeys), and those already listed there.
	FString TopKey;
	TSet<FString> SeenKeys;
};

void AddPath(const FString& Path, FScanState& State, bool bTarget = true)
{
	// A set beside each ordered list: AddUnique searched the whole list per value, quadratic in a large payload.
	bool bSeen = false;
	State.Seen.Add(Path, &bSeen);
	if (!bSeen)
	{
		State.Out->Paths.Add(Path);
	}
	State.Out->Targets += bTarget ? 1 : 0;
	if (bTarget && !State.TopKey.IsEmpty())
	{
		bool bKeySeen = false;
		State.SeenKeys.Add(State.TopKey, &bKeySeen);
		if (!bKeySeen)
		{
			State.Out->TargetKeys.Add(State.TopKey);
		}
	}
}

void CollectString(const FString& Text, const FString& Key, FScanState& State)
{
	// Export text (StaticMesh'/Game/X/A.A') names the path inside its quotes, as the engine reads it.
	const FString Trimmed = McpContentReference::UnwrapExportText(Text);
	const bool bAssumeGameRoot = State.bStrict && IsPathParameterKey(Key);
	// A RELATIVE value under a path parameter is rooted by the handler against the engine's mounted roots
	// (McpRootedContentPath: Game/TeamB/X is /Game/TeamB/X, Engine/X is /Engine/X), which this socket-thread stage
	// may not read, and a bare name may be looked up anywhere in the registry. So for a restricted principal it is
	// carried raw and containment refuses it, rather than checking a path the handler might not use. A relative
	// value under any other key is read on the game thread, where the roots are known (McpResolvedPaths).
	if (bAssumeGameRoot && !Trimmed.IsEmpty() && !Trimmed.StartsWith(TEXT("/")) && !Trimmed.StartsWith(TEXT("\\")))
	{
		AddPath(Trimmed, State);
		return;
	}
	const FString Canonical = McpCanonicalizeContentPath(Trimmed, false);
	if (!Canonical.IsEmpty())
	{
		// Checked whole either way, but a list ("/Game/TeamA/X, /Game/TeamA/Y") is no one path a handler targets.
		AddPath(Canonical, State, McpContentReference::IsOnePath(Canonical));
	}
	// Paths written inside the value: a type spec (Object:/Game/X/BP_A), a list, a command, code or prose. A handler
	// that parses the value reaches them, so each is held to the prefixes like a whole value, whatever the key. Here
	// only under the engine's fixed roots: "/2" in prose is no path, and whether a plugin's root is mounted is read on
	// the game thread, where McpResolvedPaths reads the rest.
	// A value that is a path as a whole may still hold another after it ("/Game/TeamA/X, /Game/TeamB/Y" starts inside
	// the prefix), so its pieces are read too.
	for (const FString& Embedded : McpContentReference::EmbeddedRootedPaths(Trimmed))
	{
		const FString EmbeddedCanonical = McpCanonicalizeContentPath(Embedded, false);
		if (McpContentReference::IsUnderFixedRoot(EmbeddedCanonical))
		{
			AddPath(EmbeddedCanonical, State, false);
		}
	}
	if (!Canonical.IsEmpty() || !State.bStrict)
	{
		return;
	}
	// Canonicalization refused this value (traversal or colon) but the executor
	// could still root it. Carry the raw string so containment refuses it,
	// instead of dropping it and admitting the request by default.
	// A value already absolute under a non-UE root (an OS import source) never
	// becomes a content path, so it stays outside confinement.
	if (McpIsUnrealRootedCandidate(Trimmed))
	{
		AddPath(Trimmed, State);
	}
}

void ScanValue(
	const TSharedPtr<FJsonValue>& Value, const FString& Key, int32 Depth, FScanState& State);

void ScanObject(const TSharedPtr<FJsonObject>& Object, int32 Depth, FScanState& State)
{
	if (!Object.IsValid())
	{
		return;
	}
	if (Depth > MaxScanDepth)
	{
		State.Out->bTruncated = true;
		return;
	}
	for (const auto& Pair : Object->Values)
	{
		if (State.NodeBudget <= 0)
		{
			State.Out->bTruncated = true;
			return;
		}
		if (Depth == 0)
		{
			State.TopKey = FString(*Pair.Key);
		}
		// A key can name content too (a map from one asset to another): it is read as a value is, under no key.
		CollectString(FString(*Pair.Key), FString(), State);
		ScanValue(Pair.Value, FString(*Pair.Key), Depth + 1, State);
	}
}

void ScanValue(
	const TSharedPtr<FJsonValue>& Value, const FString& Key, int32 Depth, FScanState& State)
{
	if (!Value.IsValid())
	{
		return;
	}
	if (Depth > MaxScanDepth || State.NodeBudget <= 0)
	{
		State.Out->bTruncated = true;
		return;
	}
	--State.NodeBudget;

	if (Value->Type == EJson::String)
	{
		CollectString(Value->AsString(), Key, State);
		return;
	}
	if (Value->Type == EJson::Object)
	{
		ScanObject(Value->AsObject(), Depth, State);
		return;
	}
	if (Value->Type == EJson::Array)
	{
		// Array elements inherit the array's key, so `paths: ["Secret"]` is
		// rooted exactly like the scalar `path: "Secret"` would be.
		for (const TSharedPtr<FJsonValue>& Element : Value->AsArray())
		{
			ScanValue(Element, Key, Depth + 1, State);
		}
	}
}
} // namespace

// Keys whose value a handler roots at `/Game` even with no separator, so
// `packagePath: "Secret"` becomes `/Game/Secret`. Value shape alone would miss
// those; a key allowlist alone would miss an unusual key. The gate does both.
//
// DELIBERATELY ABSENT: `propertyPath`, `objectPath`, `pathStartsWith` and
// `classPath` address a reflection member, a filter or a class — they are not
// content-write targets, and rooting them at /Game would deny ordinary traffic.
bool IsPathParameterKey(const FString& Key)
{
	static const TCHAR* const PathKeys[] = {
		TEXT("path"), TEXT("paths"), TEXT("folder"), TEXT("folderpath"), TEXT("packagepath"),
		TEXT("packagename"), TEXT("assetpath"), TEXT("assetpaths"), TEXT("assetfolder"),
		TEXT("sourcepath"), TEXT("sourceassetpath"), TEXT("sourcefolder"), TEXT("sourcedirectory"),
		TEXT("destinationpath"), TEXT("destinationassetpath"), TEXT("destinationfolder"),
		TEXT("destinationdirectory"), TEXT("destpath"), TEXT("destfolder"),
		TEXT("targetpath"), TEXT("targetfolder"), TEXT("targetdirectory"),
		TEXT("savepath"), TEXT("savedirectory"), TEXT("directory"), TEXT("directorypath"),
		TEXT("parentpath"), TEXT("contentpath"), TEXT("contentfolder"),
		TEXT("outputpath"), TEXT("outputfolder"), TEXT("outputdirectory"), TEXT("exportpath"),
		TEXT("importpath"), TEXT("basepath"), TEXT("rootpath"), TEXT("newpath"), TEXT("oldpath"),
		TEXT("frompath"), TEXT("topath"),
		TEXT("blueprintpath"), TEXT("blueprintassetpath"), TEXT("widgetpath"),
		TEXT("levelpath"), TEXT("levelassetpath"), TEXT("sublevelpath"), TEXT("worldpath"),
		TEXT("mappath"), TEXT("hlodlayerpath"), TEXT("datalayerassetpath"),
		TEXT("materialpath"), TEXT("meshpath"), TEXT("staticmeshpath"), TEXT("skeletalmeshpath"),
		TEXT("skeletonpath"), TEXT("physicsassetpath"), TEXT("animationpath"), TEXT("animpath"),
		TEXT("texturepath"), TEXT("rendertargetpath"), TEXT("sequencepath"), TEXT("audiopath"),
		TEXT("soundpath"), TEXT("niagarapath"), TEXT("curvepath"), TEXT("datatablepath"),
		TEXT("structpath"), TEXT("enumpath"),
		// Content under a name the suffix rule below reads as something else: a folder of wheel Blueprints, a SoundClass
		// asset, a Mass entity config asset.
		TEXT("wheelclasspath"), TEXT("soundclasspath"), TEXT("parentconfigpath")
	};
	const FString Lower = Key.ToLower();
	for (const TCHAR* const Candidate : PathKeys)
	{
		if (Lower.Equals(Candidate))
		{
			return true;
		}
	}
	// Every other key named for a path or folder names content as well (newStructPath, mappingContextPath,
	// sourcePaths, behaviorTreePath): a relative value there was rooted by its handler and never checked. Keys for
	// a reflection member, a class, an actor or component, or a file on disk stay out.
	static const TCHAR* const NotContent[] = {
		TEXT("propertypath"), TEXT("objectpath"), TEXT("objectpaths"), TEXT("classpath"), TEXT("componentpath"),
		TEXT("actorpath"), TEXT("trackpath"), TEXT("categorypath"), TEXT("filepath"), TEXT("filepaths"),
		TEXT("configpath"), TEXT("cpppath"), TEXT("headerpath"), TEXT("logpath"), TEXT("projectpath"),
		TEXT("buildpath"), TEXT("indexpath"), TEXT("heightmappath"), TEXT("imagepath"), TEXT("screenshotpath"),
		TEXT("snapshotpath"), TEXT("reportpath"), TEXT("subpath"), TEXT("externalpath"), TEXT("subfolder")
	};
	if (!Lower.EndsWith(TEXT("path")) && !Lower.EndsWith(TEXT("paths")) && !Lower.EndsWith(TEXT("folder")))
	{
		return false;
	}
	for (const TCHAR* const Suffix : NotContent)
	{
		if (Lower.EndsWith(Suffix))
		{
			return false;
		}
	}
	return true;
}

FMcpPayloadPathScan CollectPayloadPaths(const TSharedPtr<FJsonObject>& Payload, bool bStrict)
{
	FMcpPayloadPathScan Scan;
	FScanState State;
	State.Out = &Scan;
	State.bStrict = bStrict;
	ScanObject(Payload, 0, State);
	return Scan;
}
} // namespace McpCapabilityAuthorization
