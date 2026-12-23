// Copyright (c) 2025 EngineWire Contributors

#include "Common/McpActorStore.h"

#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "EngineUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"

namespace McpActorStore
{
bool MayCarry(const FString& Path, const TCHAR* What, FString& PackageName, FString& Error)
{
	PackageName = Path.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(Path) : Path;
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		Error = FString::Printf(TEXT("%s is no valid asset path (/Game/...)."), *Path);
		return false;
	}
	// The Blueprint is changed and saved: never engine content, and inside a path-restricted caller's prefixes.
	if (McpSafeOperations::IsEngineContentPackage(PackageName) || !McpCapabilityPrincipal::ActiveRequestPermitsPath(PackageName))
	{
		Error = FString::Printf(TEXT("%s is engine content or outside the caller's allowed paths, so it does not carry %s; name a /Game path you may write."), *Path, What);
		return false;
	}
	return true;
}

UBlueprint* ActorBlueprint(const FString& Path, const TCHAR* What, FString& Error)
{
	FString PackageName;
	if (!MayCarry(Path, What, PackageName, Error))
	{
		return nullptr;
	}
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
	const FString ObjectPath = PackageName + TEXT(".") + AssetName;
	UObject* Existing = FindObject<UObject>(nullptr, *ObjectPath);
	if (!Existing && FPackageName::DoesPackageExist(PackageName))
	{
		Existing = LoadObject<UObject>(nullptr, *ObjectPath);
	}
	if (Existing)
	{
		UBlueprint* Blueprint = Cast<UBlueprint>(Existing);
		if (!Blueprint || !Blueprint->ParentClass || !Blueprint->ParentClass->IsChildOf(AActor::StaticClass()) || !Blueprint->SimpleConstructionScript)
		{
			Error = FString::Printf(TEXT("%s is no Actor Blueprint, so it cannot carry %s."), *Path, What);
			return nullptr;
		}
		return Blueprint;
	}
	FString Code;
	UPackage* Package = McpCreatePackageForNewAsset(PackageName, Error, Code);
	if (!Package)
	{
		return nullptr;
	}
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, FName(*AssetName), BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	if (!Blueprint)
	{
		Error = FString::Printf(TEXT("Could not create a Blueprint at %s."), *Path);
		return nullptr;
	}
	FAssetRegistryModule::AssetCreated(Blueprint);
	Package->MarkPackageDirty();
	return Blueprint;
}

UBlueprint* FindBlueprint(const FString& Path)
{
	const FString PackageName = Path.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(Path) : Path;
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		return nullptr;
	}
	const FString ObjectPath = PackageName + TEXT(".") + FPackageName::GetLongPackageAssetName(PackageName);
	UObject* Existing = FindObject<UObject>(nullptr, *ObjectPath);
	return Cast<UBlueprint>(Existing ? Existing : FPackageName::DoesPackageExist(PackageName) ? LoadObject<UObject>(nullptr, *ObjectPath) : nullptr);
}

AActor* Place(UWorld* World, UClass* Class, FName Tag, const FString& Label)
{
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		// Another level's actor a restricted caller may not change is not taken as this one.
		if (It->ActorHasTag(Tag) && It->GetActorLabel() == Label && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			if (It->GetClass() == Class)
			{
				return *It;
			}
			World->EditorDestroyActor(*It, true);
			break;
		}
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transactional; // the caller's undo step takes it back
	AActor* Placed = World->SpawnActor<AActor>(Class, FTransform::Identity, Params);
	if (Placed)
	{
		Placed->SetActorLabel(Label);
		Placed->Tags.AddUnique(Tag);
	}
	return Placed;
}

bool Number(const UObject* Object, const TCHAR* Name, double& Out)
{
	const FNumericProperty* Property = Object ? FindFProperty<FNumericProperty>(Object->GetClass(), Name) : nullptr;
	if (!Property)
	{
		return false;
	}
	const void* Value = Property->ContainerPtrToValuePtr<void>(Object);
	Out = Property->IsFloatingPoint() ? Property->GetFloatingPointPropertyValue(Value) : static_cast<double>(Property->GetSignedIntPropertyValue(Value));
	return true;
}

bool SetNumber(UObject* Object, const TCHAR* Name, double Value)
{
	const FNumericProperty* Property = Object ? FindFProperty<FNumericProperty>(Object->GetClass(), Name) : nullptr;
	if (!Property)
	{
		return false;
	}
	void* At = Property->ContainerPtrToValuePtr<void>(Object);
	if (Property->IsFloatingPoint())
	{
		Property->SetFloatingPointPropertyValue(At, Value);
	}
	else
	{
		Property->SetIntPropertyValue(At, static_cast<int64>(FMath::RoundToDouble(Value)));
	}
	return true;
}

bool SetObject(UObject* Object, const TCHAR* Name, UObject* Value)
{
	const FObjectPropertyBase* Property = Object ? FindFProperty<FObjectPropertyBase>(Object->GetClass(), Name) : nullptr;
	if (!Property || (Value && !Value->IsA(Property->PropertyClass)))
	{
		return false;
	}
	Property->SetObjectPropertyValue_InContainer(Object, Value);
	return true;
}
} // namespace McpActorStore
