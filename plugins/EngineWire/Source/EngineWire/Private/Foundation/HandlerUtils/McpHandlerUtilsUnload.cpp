#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/ActorComponent.h"
#include "Core/Compatibility/McpPackageCompat.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/Interface_AsyncCompilation.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace McpHandlerUtils
{
namespace
{
// The editor keeps packages of its own in memory under names no file can have. Asked for the file of one, as IsFullyLoaded asks
// too, the engine logs an error.
bool CanHaveFile(const UPackage& Package)
{
	return FPackageName::IsValidLongPackageName(Package.GetName(), true);
}

bool HasFile(const UPackage& Package)
{
	return CanHaveFile(Package) && FPackageName::DoesPackageExist(Package.GetName());
}

// An asset whose build is not done cannot go. A component says so of itself while the mesh it draws is built: that holds no level.
TArray<UObject*> BuildingIn(const UPackage& Package)
{
	TArray<UObject*> Building;
	ForEachObjectWithPackage(&Package, [&Building](UObject* Object)
	{
		const IInterface_AsyncCompilation* const Built = Object->IsA<UActorComponent>() ? nullptr : Cast<IInterface_AsyncCompilation>(Object);
		if (Built && Built->IsCompiling())
		{
			Building.Add(Object);
		}
		return true;
	});
	return Building;
}
} // namespace

bool UnloadUnused(TArrayView<UPackage* const> Packages)
{
	// What had the flag that keeps an asset loaded, to be given back to what stays; an actor in a file of its own has none.
	TArray<TPair<TWeakObjectPtr<UObject>, bool>> Standing;
	for (UPackage* const Package : Packages)
	{
		if (!Package || Package == GetTransientPackage() || Package->IsDirty() || !HasFile(*Package) || BuildingIn(*Package).Num() > 0)
		{
			continue;
		}
		TArray<UObject*> Objects; // a list of its own: what listens to an unloaded Blueprint may touch the engine's
		GetObjectsWithPackage(Package, Objects);
		for (UObject* const Object : Objects)
		{
			if (UBlueprint* const Blueprint = Cast<UBlueprint>(Object))
			{
				Blueprint->ClearEditorReferences();
			}
			else if (UWorld* const World = Cast<UWorld>(Object); World && World->bIsWorldInitialized)
			{
				World->CleanupWorld(); // a level gets a physics scene as it loads, which holds it
			}
			const bool bFlag = Object->HasAnyFlags(RF_Standalone);
			if (bFlag || Object->IsA<AActor>())
			{
				Object->ClearFlags(RF_Standalone);
				Standing.Emplace(Object, bFlag);
			}
		}
		McpCompat::MarkAsUnloaded(*Package, 0); // else what is read from it next is looked for in what is left of it
	}
	if (Standing.Num() == 0)
	{
		return false;
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	bool bStays = false;
	for (const TPair<TWeakObjectPtr<UObject>, bool>& Each : Standing)
	{
		if (UObject* const Object = Each.Key.Get())
		{
			Object->SetFlags(Each.Value ? RF_Standalone : RF_NoFlags);
			Object->GetPackage()->MarkAsFullyLoaded();
			bStays = true;
		}
	}
	return bStays;
}

FMcpLoadedToRead::FMcpLoadedToRead()
{
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		if (It->IsDirty() || !CanHaveFile(**It) || It->IsFullyLoaded()) // unloaded shells can be reused, never dirty ones
		{
			Before.Add(It->GetFName());
		}
	}
}

UPackage* FMcpLoadedToRead::Load(const FString& PackageName)
{
	UPackage* const Package = LoadPackage(nullptr, *PackageName, LOAD_NoWarn | LOAD_Quiet);
	if (Package) Roots.Add(Package->GetFName());
	return Package;
}

FMcpLoadedToRead::~FMcpLoadedToRead()
{
	// Concurrent loads are not ours. Follow only hard references from the files actually read, stopping at
	// packages already resident on entry. Missing registry data means keeping a package, never guessing.
	TArray<UPackage*> Loaded;
	for (int32 At = 0; At < Roots.Num(); ++At)
	{
		const FName Name = Roots[At];
		if (Before.Contains(Name)) continue;
		Before.Add(Name);
		UPackage* const Package = FindPackage(nullptr, *Name.ToString());
		if (!Package || Package->IsDirty() || Package->HasAnyPackageFlags(PKG_CompiledIn) || !HasFile(*Package)) continue;
		TArray<FName> Dependencies;
		IAssetRegistry::GetChecked().GetDependencies(Name, Dependencies, UE::AssetRegistry::EDependencyCategory::Package,
		                                             UE::AssetRegistry::EDependencyQuery::Hard);
		Roots.Append(Dependencies);
		bool bClass = false, bLevel = false;
		ForEachObjectWithPackage(Package, [&bClass, &bLevel](UObject* Object)
		{
			bClass |= Object->IsA<UClass>();
			bLevel |= Object->IsA<UWorld>();
			return !bLevel;
		});
		if (bLevel || !bClass)
		{
			Loaded.Add(Package);
		}
	}
	// What came with a level may still be built: a second is spent on having that done, and what is not done by then stays.
	const double Until = FPlatformTime::Seconds() + 1.0;
	for (int32 Index = 0; Index < Loaded.Num() && FPlatformTime::Seconds() < Until; ++Index)
	{
		if (const TArray<UObject*> Building = BuildingIn(*Loaded[Index]); Building.Num() > 0)
		{
			MCP_FINISH_COMPILATION_FOR_OBJECTS(FAssetCompilingManager::Get(), Building);
		}
	}
	UnloadUnused(Loaded);
}
} // namespace McpHandlerUtils
