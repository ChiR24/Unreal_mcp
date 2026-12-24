#include "Foundation/McpCapabilityPrincipal.h"

#include "Components/ActorComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/Authority/McpAuthorityTable.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpSecureTokenCompare.h"
#include "GameFramework/Actor.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

bool FMcpCapabilityPrincipal::IsScopeAuthorized(EMcpCapabilityScope Required) const
{
	return Scopes.Contains(EMcpCapabilityScope::Admin) || Scopes.Contains(Required);
}

namespace McpCapabilityPrincipal
{
FString ScopeToString(EMcpCapabilityScope Scope)
{
	switch (Scope)
	{
	case EMcpCapabilityScope::Read:
		return TEXT("read");
	case EMcpCapabilityScope::Write:
		return TEXT("write");
	case EMcpCapabilityScope::Destructive:
		return TEXT("destructive");
	case EMcpCapabilityScope::Admin:
		return TEXT("admin");
	}
	return TEXT("unknown");
}

namespace
{
// The running request's principal (game thread only; see ActiveRequestPrincipal).
const FMcpCapabilityPrincipal* GActiveRequestPrincipal = nullptr;
} // namespace

uint32 AuthorityRevision(const UEngineWireSettings& Settings)
{
	uint32 Revision = 0;
	FMcpAuthorityTable::Project().Read(Settings, Revision);
	return Revision;
}

uint32 StatAuthorityRevision(const UEngineWireSettings& Settings)
{
	return FMcpAuthorityTable::Project().StatRevision(Settings);
}

const FMcpCapabilityPrincipal* ActiveRequestPrincipal()
{
	return IsInGameThread() ? GActiveRequestPrincipal : nullptr;
}

FActiveRequestScope::FActiveRequestScope(const FMcpCapabilityPrincipal* Principal)
	: Previous(GActiveRequestPrincipal)
{
	check(IsInGameThread());
	GActiveRequestPrincipal = Principal;
}

FActiveRequestScope::~FActiveRequestScope()
{
	GActiveRequestPrincipal = Previous;
}

bool ActiveRequestPermitsPath(const FString& PackageName)
{
	const FMcpCapabilityPrincipal* Principal = ActiveRequestPrincipal();
	return !Principal || !Principal->IsPathRestricted() || PathWithinAny(Principal->AllowedPathPrefixes, PackageName);
}

bool PathWithinAny(const TArray<FString>& Prefixes, const FString& PackageName)
{
	return Prefixes.ContainsByPredicate([&PackageName](const FString& Prefix)
	{
		return McpCapabilityAuthorization::IsPathWithinPrefix(PackageName, Prefix);
	});
}

FString PrefixSetKey(const TArray<FString>& Prefixes)
{
	TArray<FString> Sorted = Prefixes;
	Sorted.Sort();
	return FString::Join(Sorted, TEXT("\n"));
}

FString PackageCountedFor(const UObject* Object)
{
	if (!Object)
	{
		return FString();
	}
	const UActorComponent* Component = Cast<UActorComponent>(Object);
	const AActor* Actor = Component ? Component->GetOwner() : Cast<AActor>(Object);
	const UObject* Packaged = Actor && Actor->GetLevel() ? static_cast<const UObject*>(Actor->GetLevel()) : Object;
	const UPackage* Package = Packaged->GetOutermost();
	// Play In Editor copies a map as UEDPIE_<n>_<Map> beside it; the copy is held to the map it was made from.
	const FString Name = Package->GetName();
	return Package->HasAnyPackageFlags(PKG_PlayInEditor) ? UWorld::RemovePIEPrefix(Name) : Name;
}

bool ActiveRequestPermitsObject(const UObject* Object)
{
	const FMcpCapabilityPrincipal* Principal = ActiveRequestPrincipal();
	return !Object || !Principal || !Principal->IsPathRestricted() || ActiveRequestPermitsPath(PackageCountedFor(Object));
}

bool ActiveRequestPermitsReference(const FString& PackageName)
{
	return ActiveRequestPermitsPath(PackageName) || PackageName.StartsWith(TEXT("/Script/")) ||
		McpSafeOperations::IsEngineContentPackage(PackageName);
}

bool ActiveRequestPermitsReferenceTo(const UObject* Object)
{
	return !Object || ActiveRequestPermitsReference(Object->GetOutermost()->GetName());
}

bool ActiveRequestIsPathRestricted()
{
	const FMcpCapabilityPrincipal* Principal = ActiveRequestPrincipal();
	return Principal && Principal->IsPathRestricted();
}

TArray<FString> ActiveRequestPathPrefixes()
{
	const FMcpCapabilityPrincipal* Principal = ActiveRequestPrincipal();
	return Principal ? Principal->AllowedPathPrefixes : TArray<FString>();
}

bool ActiveRequestIsRemote()
{
	const FMcpCapabilityPrincipal* Principal = ActiveRequestPrincipal();
	return Principal && Principal->bRemote;
}

bool ActiveRequestHoldsScope(EMcpCapabilityScope Scope)
{
	const FMcpCapabilityPrincipal* Principal = ActiveRequestPrincipal();
	return !Principal || Principal->IsScopeAuthorized(Scope);
}

FMcpCapabilityPrincipal Resolve(
	const FMcpPrincipalResolveRequest& Request,
	const UEngineWireSettings& Settings)
{
	uint32 Revision = 0;
	const FMcpTokenCandidates TableRef = FMcpAuthorityTable::Project().Read(Settings, Revision);
	const TArray<FMcpTokenCandidate>& Candidates = *TableRef;

	// Constant-time scan: compare the presented token against EVERY candidate with
	// no early break, so comparison time never reveals which (or how much of a)
	// token matched. Candidate tokens are non-empty, so an empty presented token
	// matches nothing.
	int32 MatchIndex = INDEX_NONE;
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		if (McpConstantTimeTokenEquals(Request.PresentedToken, Candidates[Index].Token))
		{
			MatchIndex = Index;
		}
	}

	FMcpCapabilityPrincipal Principal;
	if (MatchIndex != INDEX_NONE)
	{
		Principal = Candidates[MatchIndex].Principal;
	}
	// No candidate matched. Loopback with no token presented and none required
	// binds admin (preserves the loopback default); every other case is unauthenticated.
	else if (!Request.bRequireToken && Request.bIsLoopback && Request.PresentedToken.IsEmpty())
	{
		Principal.Identity = TEXT("loopback");
		Principal.Scopes = { EMcpCapabilityScope::Admin };
		Principal.bAuthenticated = true;
	}
	Principal.AuthorityRevision = Revision;
	return Principal;
}
} // namespace McpCapabilityPrincipal
