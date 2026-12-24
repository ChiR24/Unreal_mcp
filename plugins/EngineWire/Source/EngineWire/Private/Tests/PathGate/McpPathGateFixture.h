#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/Guid.h"
#include "Misc/RedirectCollector.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"

// Two teams' folders under a /Game folder of their own, with content made in memory (never saved) and a principal for
// each team held to its folder. The content is public and not transient, so the asset registry lists it as it lists
// saved assets; everything made is marked garbage, never dirty, when the fixture ends.
struct FMcpPathGateFixture
{
	FMcpPathGateFixture()
	{
		Root = FString::Printf(TEXT("/Game/McpPathGate_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		TeamA = Root + TEXT("/TeamA");
		TeamB = Root + TEXT("/TeamB");
		A.Identity = TEXT("scoped:teama");
		A.Scopes = {EMcpCapabilityScope::Read, EMcpCapabilityScope::Write, EMcpCapabilityScope::Destructive};
		A.AllowedPathPrefixes = {TeamA};
		B = A;
		B.Identity = TEXT("scoped:teamb");
		B.AllowedPathPrefixes = {TeamB};
	}

	~FMcpPathGateFixture()
	{
		for (UObject* Object : Made)
		{
			// The registry drops a deleted redirector's redirection, and on some engines fails an ensure for one it never
			// registered: those read every redirector once, when their first scan ends, and none made after.
			if (!Object->IsA<UObjectRedirector>() || IsRedirectionRegistered(*Object))
			{
				FAssetRegistryModule::AssetDeleted(Object);
			}
			if (UBlueprint* Blueprint = Cast<UBlueprint>(Object))
			{
				McpLetGoBlueprint(Blueprint);
				continue;
			}
			Object->ClearFlags(RF_Public | RF_Standalone);
			Object->MarkAsGarbage();
		}
		for (UPackage* Package : Packages)
		{
			Package->SetDirtyFlag(false);
			Package->MarkAsGarbage();
		}
	}

	// A new object of class T named Name in its own package under Folder (made with no caller active).
	template <typename T>
	T* Make(const FString& Folder, const FString& Name)
	{
		UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
		Packages.Add(Package);
		T* Object = NewObject<T>(Package, *Name, RF_Public | RF_Standalone);
		Keep(Object);
		return Object;
	}

	// Listed in the asset registry as a factory's new asset is (a search by path or name finds it), and cleaned up.
	void Keep(UObject* Object)
	{
		FAssetRegistryModule::AssetCreated(Object);
		Made.Add(Object);
	}

	// Whether the engine's redirect collector holds Redirector's redirection.
	static bool IsRedirectionRegistered(const UObject& Redirector)
	{
#if MCP_HAS_REDIRECT_COLLECTOR_SOFT_PATHS
		return GRedirectCollector.GetAssetPathRedirection(FSoftObjectPath(&Redirector)).IsValid();
#else
		return GRedirectCollector.GetAssetPathRedirection(FName(*Redirector.GetPathName())) != NAME_None;
#endif
	}

	// The package path of what Make made, as a caller names it.
	static FString PathOf(const UObject* Object) { return Object->GetOutermost()->GetName(); }

	// Folder relative to /Game ("McpPathGate_<id>/TeamB"), as a relative value names it.
	static FString Relative(const FString& Folder) { return Folder.RightChop(6); }

	FString Root;
	FString TeamA;
	FString TeamB;
	FMcpCapabilityPrincipal A;
	FMcpCapabilityPrincipal B;
	TArray<UPackage*> Packages;
	TArray<UObject*> Made;
};
// Level's persistent level streamed into Open as the engine streams a sublevel in (UWorld::AddToWorld): among Open's
// levels and in its level collection, owned by Open, its components registered there, so Open's actor iterators, its
// overlaps and its actors' worlds find what it holds. McpPathGateStreamOut gives it back to its own world.
inline void McpPathGateStreamIn(UWorld& Open, UWorld& Level)
{
	ULevel* Loaded = Level.PersistentLevel;
	Loaded->ClearLevelComponents();
	if (FLevelCollection* Own = Loaded->GetCachedLevelCollection())
	{
		Own->RemoveLevel(Loaded);
	}
	Open.FindOrAddCollectionByType(ELevelCollectionType::DynamicSourceLevels).AddLevel(Loaded);
	Loaded->OwningWorld = &Open;
	Open.AddLevel(Loaded);
	Loaded->UpdateLevelComponents(false);
}

inline void McpPathGateStreamOut(UWorld& Open, UWorld& Level)
{
	ULevel* Loaded = Level.PersistentLevel;
	Loaded->ClearLevelComponents();
	Open.RemoveLevel(Loaded);
	if (FLevelCollection* Now = Loaded->GetCachedLevelCollection())
	{
		Now->RemoveLevel(Loaded);
	}
	Level.FindOrAddCollectionByType(ELevelCollectionType::DynamicSourceLevels).AddLevel(Loaded);
	Loaded->OwningWorld = &Level;
	Loaded->UpdateLevelComponents(false);
}
#endif
