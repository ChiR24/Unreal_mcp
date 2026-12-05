// Copyright (c) 2025 EngineWire Contributors

#include "Common/McpActorStore.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"

namespace McpActorStore
{
UBlueprint* ActorBlueprint(const FString& Path, const TCHAR* What, FString& Error)
{
	const FString PackageName = Path.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(Path) : Path;
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		Error = FString::Printf(TEXT("%s is no valid asset path (/Game/...)."), *Path);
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
	UPackage* Package = CreatePackage(*PackageName);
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

AActor* Place(UWorld* World, UClass* Class, FName Tag, const FString& Label)
{
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->ActorHasTag(Tag) && It->GetActorLabel() == Label)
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
