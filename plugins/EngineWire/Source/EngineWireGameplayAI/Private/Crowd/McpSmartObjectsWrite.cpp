// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpSmartObjects.h"

#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperations.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/ActorComponent.h"
#include "Foundation/Reflection/McpReflectRead.h"
#include "GameFramework/Actor.h"
#include "GameplayTagsEditorModule.h"
#include "GameplayTagsManager.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"

namespace McpSmartObjects
{
bool TagNameValid(const FString& Name, FString& Error)
{
	FText Why;
	if (!UGameplayTagsManager::Get().IsValidGameplayTagString(Name, &Why))
	{
		Error = FString::Printf(TEXT("'%s' is no valid gameplay tag: %s"), *Name, *Why.ToString());
		return false;
	}
	return true;
}

FGameplayTag Tag(const FString& Name, FString& Error, TArray<FString>* Added)
{
	UGameplayTagsManager& Manager = UGameplayTagsManager::Get();
	FText Why;
	if (!Manager.IsValidGameplayTagString(Name, &Why))
	{
		Error = FString::Printf(TEXT("'%s' is no valid gameplay tag: %s"), *Name, *Why.ToString());
		return FGameplayTag();
	}
	FGameplayTag Found = Manager.RequestGameplayTag(FName(*Name), false);
	if (!Found.IsValid() && McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		Error = FString::Printf(TEXT("The gameplay tag %s is new, and adding it rewrites DefaultGameplayTags.ini, which is outside the caller's allowed paths."), *Name);
		return FGameplayTag();
	}
	if (!Found.IsValid())
	{
		IGameplayTagsEditorModule* Editor = FModuleManager::LoadModulePtr<IGameplayTagsEditorModule>(TEXT("GameplayTagsEditor"));
		if (!Editor || !Editor->AddNewGameplayTagToINI(Name, TEXT("A smart object activity (EngineWire place_smart_objects).")))
		{
			Error = FString::Printf(TEXT("Could not add the gameplay tag %s to the project's tag table."), *Name);
			return FGameplayTag();
		}
		Found = Manager.RequestGameplayTag(FName(*Name), false);
		if (Added)
		{
			Added->Add(Name);
		}
	}
	if (!Found.IsValid())
	{
		Error = FString::Printf(TEXT("The gameplay tag %s was added but does not resolve."), *Name);
	}
	return Found;
}

void ForgetTags(const TArray<FString>& Added)
{
	IGameplayTagsEditorModule* Editor = Added.IsEmpty() ? nullptr : FModuleManager::LoadModulePtr<IGameplayTagsEditorModule>(TEXT("GameplayTagsEditor"));
	for (int32 At = Added.Num() - 1; Editor && At >= 0; --At)
	{
		if (const TSharedPtr<FGameplayTagNode> Node = UGameplayTagsManager::Get().FindTagNode(FName(*Added[At])))
		{
			Editor->DeleteTagFromINI(Node);
		}
	}
}

UObject* WriteDefinition(const FString& Path, const TArray<FSlotSpec>& Specs, const FString& BehaviourClass, FString& BehaviourUsed, FString& Error)
{
	UClass* DefinitionClass = McpReflect::FindClass(DefinitionClassPath);
	const FString PackageName = Path.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(Path) : Path;
	if (!DefinitionClass || !FPackageName::IsValidLongPackageName(PackageName))
	{
		Error = DefinitionClass ? FString::Printf(TEXT("%s is no valid asset path (/Game/...)."), *Path) : FString(TEXT("The SmartObjects plugin's classes are not loaded."));
		return nullptr;
	}
	if (McpSafeOperations::IsEngineContentPackage(PackageName) || !McpCapabilityPrincipal::ActiveRequestPermitsPath(PackageName))
	{
		Error = FString::Printf(TEXT("%s is engine content or outside the caller's allowed paths; give definitionFolder a /Game folder you may write."), *Path);
		return nullptr;
	}
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
	const FString ObjectPath = PackageName + TEXT(".") + AssetName;
	UObject* Definition = FindObject<UObject>(nullptr, *ObjectPath);
	if (!Definition && FPackageName::DoesPackageExist(PackageName))
	{
		Definition = LoadObject<UObject>(nullptr, *ObjectPath);
	}
	if (Definition && !Definition->IsA(DefinitionClass))
	{
		Error = FString::Printf(TEXT("%s is a %s, not a Smart Object Definition."), *Path, *Definition->GetClass()->GetName());
		return nullptr;
	}
	if (!Definition)
	{
		FString Code;
		UPackage* Package = McpCreatePackageForNewAsset(PackageName, Error, Code);
		if (!Package)
		{
			return nullptr;
		}
		// No part of the open undo step: undo would leave a dead object over the file saved below, and the next call would be
		// told that the asset exists and find none.
		const TGuardValue<ITransaction*> NoStep(GUndo, nullptr);
		Definition = NewObject<UObject>(Package, DefinitionClass, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
		FAssetRegistryModule::AssetCreated(Definition);
	}
	Definition->Modify();
	FScriptArrayHelper* Slots = nullptr;
	FProperty* Inner = nullptr;
	TOptional<FScriptArrayHelper> Storage;
	const FStructProperty* SlotType = nullptr;
	if (!McpReflect::Array(Definition, Definition->GetClass(), TEXT("Slots"), Slots, Inner, Storage) || (SlotType = CastField<FStructProperty>(Inner)) == nullptr)
	{
		Error = TEXT("This engine's Smart Object Definition has no Slots array.");
		return nullptr;
	}
	Slots->EmptyAndAddValues(Specs.Num());
	const UScriptStruct* S = SlotType->Struct;
	for (int32 Index = 0; Index < Specs.Num(); ++Index)
	{
		void* Raw = Slots->GetRawPtr(Index);
		const FSlotSpec& Spec = Specs[Index];
		FStructProperty* Offset = CastField<FStructProperty>(McpReflect::Field(S, TEXT("Offset")));
		if (Offset && Offset->Struct->GetFName() == TEXT("Vector3f"))
		{
			*Offset->ContainerPtrToValuePtr<FVector3f>(Raw) = FVector3f(Spec.Offset);
		}
		FStructProperty* Rotation = CastField<FStructProperty>(McpReflect::Field(S, TEXT("Rotation")));
		if (Rotation && Rotation->Struct->GetFName() == TEXT("Rotator3f"))
		{
			*Rotation->ContainerPtrToValuePtr<FRotator3f>(Raw) = FRotator3f(0.f, static_cast<float>(Spec.Yaw), 0.f);
		}
		FStructProperty* Activities = CastField<FStructProperty>(McpReflect::Field(S, TEXT("ActivityTags")));
		if (Activities && Activities->Struct == FGameplayTagContainer::StaticStruct())
		{
			*Activities->ContainerPtrToValuePtr<FGameplayTagContainer>(Raw) = Spec.Activities;
		}
		if (FNameProperty* Name = CastField<FNameProperty>(McpReflect::Field(S, TEXT("Name"))))
		{
			Name->SetPropertyValue_InContainer(Raw, FName(*Spec.Name));
		}
		FStructProperty* Id = CastField<FStructProperty>(McpReflect::Field(S, TEXT("ID")));
		if (Id && Id->Struct == TBaseStructure<FGuid>::Get())
		{
			*Id->ContainerPtrToValuePtr<FGuid>(Raw) = FGuid::NewGuid();  // what the definition editor gives a new slot
		}
		McpReflect::SetBool(Raw, S, TEXT("bEnabled"), true);
	}
	// Each slot's selection conditions use the definition's schema, as the definition editor sets a new slot's.
	const FClassProperty* Schema = CastField<FClassProperty>(McpReflect::Field(Definition->GetClass(), TEXT("WorldConditionSchemaClass")));
	for (int32 Index = 0; Index < Specs.Num() && Schema; ++Index)
	{
		const UScriptStruct* QueryType = nullptr;
		void* Query = const_cast<void*>(McpReflect::Struct(Slots->GetRawPtr(Index), S, TEXT("SelectionPreconditions"), QueryType));
		if (const FClassProperty* QuerySchema = Query ? CastField<FClassProperty>(McpReflect::Field(QueryType, TEXT("SchemaClass"))) : nullptr)
		{
			QuerySchema->SetObjectPropertyValue_InContainer(Query, Schema->GetObjectPropertyValue_InContainer(Definition));
		}
	}
	// The engine refuses a definition whose slots have no behaviour: a default one, of the class asked for or the first
	// behaviour plugin loaded.
	BehaviourUsed.Reset();
	FScriptArrayHelper* Behaviours = nullptr;
	FProperty* BehaviourInner = nullptr;
	TOptional<FScriptArrayHelper> BehaviourStorage;
	if (CountObjects(Definition, Definition->GetClass(), TEXT("DefaultBehaviorDefinitions")) == 0 &&
		McpReflect::Array(Definition, Definition->GetClass(), TEXT("DefaultBehaviorDefinitions"), Behaviours, BehaviourInner, BehaviourStorage))
	{
		const FObjectPropertyBase* Ref = CastField<FObjectPropertyBase>(BehaviourInner);
		UClass* Chosen = nullptr;
		const TArray<FString> Candidates = BehaviourClass.IsEmpty() ? TArray<FString>{
			TEXT("/Script/GameplayBehaviorSmartObjectsModule.GameplayBehaviorSmartObjectBehaviorDefinition"),
			TEXT("/Script/GameplayInteractionsModule.GameplayInteractionSmartObjectBehaviorDefinition"),
			TEXT("/Script/MassSmartObjects.SmartObjectMassBehaviorDefinition")} : TArray<FString>{BehaviourClass};
		for (const FString& Candidate : Candidates)
		{
			UClass* Class = McpReflect::FindClass(*Candidate);
			if (Class && Ref && Class->IsChildOf(Ref->PropertyClass) && !Class->HasAnyClassFlags(CLASS_Abstract))
			{
				Chosen = Class;
				break;
			}
		}
		if (!Chosen && !BehaviourClass.IsEmpty())
		{
			Error = FString::Printf(TEXT("behaviorClass %s is no loaded smart object behaviour definition class."), *BehaviourClass);
			return nullptr;
		}
		if (Chosen)
		{
			Behaviours->Resize(1);
			Ref->SetObjectPropertyValue(Behaviours->GetRawPtr(0), NewObject<UObject>(Definition, Chosen, NAME_None, RF_Transactional));
			BehaviourUsed = Chosen->GetPathName();
		}
	}
	// The object's own tags merge with each slot's (Combine): the slots carry the activities.
	McpReflect::SetNumber(Definition, Definition->GetClass(), TEXT("ActivityTagsMergingPolicy"), 0.0);
	Definition->PostEditChange();
	Definition->MarkPackageDirty();
	if (!McpSafeAssetSave(Definition))
	{
		Error = FString::Printf(TEXT("Could not save %s."), *Path);
		return nullptr;
	}
	return Definition;
}

UActorComponent* Attach(AActor* Owner, UObject* Definition, FString& Error)
{
	UClass* ComponentClass = McpReflect::FindClass(ComponentClassPath);
	UFunction* Set = ComponentClass ? ComponentClass->FindFunctionByName(TEXT("SetDefinition")) : nullptr;
	if (!Set)
	{
		Error = TEXT("This engine's Smart Object component has no SetDefinition.");
		return nullptr;
	}
	Owner->Modify();
	UActorComponent* Component = Owner->FindComponentByClass(ComponentClass);
	const bool bNew = Component == nullptr;
	if (bNew)
	{
		Component = NewObject<UActorComponent>(Owner, ComponentClass, MakeUniqueObjectName(Owner, ComponentClass, TEXT("SmartObject")), RF_Transactional);
		if (USceneComponent* Scene = Cast<USceneComponent>(Component))
		{
			Scene->SetupAttachment(Owner->GetRootComponent());
		}
		Owner->AddInstanceComponent(Component);
	}
	else
	{
		Component->Modify();
		Component->UnregisterComponent();  // the editor world binds a registered component, and a bound one keeps its definition
	}
	struct
	{
		UObject* DefinitionAsset;
	} Params{Definition};
	Component->ProcessEvent(Set, &Params);
	Component->RegisterComponent();
	Owner->MarkPackageDirty();
	return Component;
}
} // namespace McpSmartObjects
