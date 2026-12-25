#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"

#include "Core/Compatibility/McpPackageCompat.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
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
} // namespace

bool UnloadUnused(TArrayView<UPackage* const> Packages)
{
	// What had the flag that keeps an asset loaded, to be given back to what stays; an actor in a file of its own has none.
	TArray<TPair<TWeakObjectPtr<UObject>, bool>> Standing;
	for (UPackage* const Package : Packages)
	{
		if (!Package || Package == GetTransientPackage() || Package->IsDirty() || !HasFile(*Package))
		{
			continue;
		}
		TArray<UObject*> Objects; // a list of its own: what listens to an unloaded Blueprint may touch the engine's
		GetObjectsWithPackage(Package, Objects);
		if (Objects.ContainsByPredicate([](UObject* Object)
			{
				const IInterface_AsyncCompilation* const Built = Cast<IInterface_AsyncCompilation>(Object);
				return Built && Built->IsCompiling();
			}))
		{
			continue;
		}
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
		if (!CanHaveFile(**It) || It->IsFullyLoaded()) // not what is left of one that was unloaded
		{
			Before.Add(It->GetFName());
		}
	}
}

FMcpLoadedToRead::~FMcpLoadedToRead()
{
	TArray<UPackage*> Loaded;
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		if (Before.Contains(It->GetFName()) || It->HasAnyPackageFlags(PKG_CompiledIn) || !HasFile(**It))
		{
			continue;
		}
		bool bClass = false, bLevel = false;
		ForEachObjectWithPackage(*It, [&bClass, &bLevel](UObject* Object)
		{
			bClass |= Object->IsA<UClass>();
			bLevel |= Object->IsA<UWorld>();
			return !bLevel;
		});
		if (bLevel || !bClass)
		{
			if (It->IsDirty())
			{
				It->SetDirtyFlag(false); // brought up to date as it loaded, by no edit of anybody's
			}
			Loaded.Add(*It);
		}
	}
	UnloadUnused(Loaded);
}
} // namespace McpHandlerUtils
