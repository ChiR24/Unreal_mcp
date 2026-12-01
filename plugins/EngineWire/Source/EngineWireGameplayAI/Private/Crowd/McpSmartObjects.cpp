// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpSmartObjects.h"

#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/Reflection/McpReflectRead.h"
#include "GameFramework/Actor.h"

namespace McpSmartObjects
{
namespace
{
const FGameplayTagContainer* Tags(const void* Container, const UStruct* Struct, FName Name)
{
	return McpReflect::Typed<FGameplayTagContainer>(Container, Struct, Name);
}

// A float vector or rotator field (FVector3f, FRotator3f have no TBaseStructure), matched by the struct's name.
template <typename T>
const T* Float3(const void* Container, const UStruct* Owner, FName Name, const TCHAR* StructName)
{
	const UScriptStruct* Type = nullptr;
	const void* Value = McpReflect::Struct(Container, Owner, Name, Type);
	return Value && Type && Type->GetFName() == StructName ? static_cast<const T*>(Value) : nullptr;
}

UObject* DefinitionOf(const UActorComponent* Component)
{
	const UScriptStruct* RefType = nullptr;
	const void* Ref = McpReflect::Struct(Component, Component->GetClass(), TEXT("DefinitionRef"), RefType);
	return Ref ? McpReflect::Object(Ref, RefType, TEXT("SmartObjectDefinition")) : nullptr;
}

bool Matches(const AActor* Owner, const TArray<FString>& Only)
{
	return Only.IsEmpty() || Only.ContainsByPredicate([Owner](const FString& Each)
		{ return Each.Equals(Owner->GetActorLabel(), ESearchCase::IgnoreCase) || Each.Equals(Owner->GetName(), ESearchCase::IgnoreCase); });
}
} // namespace

FLevel Read(UWorld* World, const TArray<FString>& Only)
{
	FLevel Out;
	UClass* ComponentClass = McpReflect::FindClass(ComponentClassPath);
	if (!World || !ComponentClass)
	{
		return Out;
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (!Matches(*It, Only))
		{
			continue;
		}
		TArray<UActorComponent*> Components;
		It->GetComponents(ComponentClass, Components);
		for (UActorComponent* Component : Components)
		{
			FObject Object;
			Object.Owner = *It;
			Object.Component = Component;
			Object.Label = It->GetActorLabel();
			Object.Definition = DefinitionOf(Component);
			const int32 ObjectIndex = Out.Objects.Num();
			const USceneComponent* Scene = Cast<USceneComponent>(Component);
			const FTransform Owner = Scene ? Scene->GetComponentTransform() : It->GetActorTransform();
			if (UObject* Definition = Object.Definition)
			{
				const UClass* Type = Definition->GetClass();
				const FGameplayTagContainer* ObjectTags = Tags(Definition, Type, TEXT("ActivityTags"));
				const bool bOverride = McpReflect::Number(Definition, Type, TEXT("ActivityTagsMergingPolicy"), 0.0) > 0.5;  // ESmartObjectTagMergingPolicy::Override
				const bool bDefaultBehaviour = CountObjects(Definition, Type, TEXT("DefaultBehaviorDefinitions")) > 0;
				FScriptArrayHelper* Slots = nullptr;
				FProperty* Inner = nullptr;
				TOptional<FScriptArrayHelper> Storage;
				const FStructProperty* SlotType = nullptr;
				if (McpReflect::Array(Definition, Type, TEXT("Slots"), Slots, Inner, Storage) && (SlotType = CastField<FStructProperty>(Inner)) != nullptr)
				{
					for (int32 Index = 0; Index < Slots->Num(); ++Index)
					{
						const void* Raw = Slots->GetRawPtr(Index);
						const UScriptStruct* S = SlotType->Struct;
						FSlot Slot;
						Slot.Object = ObjectIndex;
						Slot.Index = Index;
						const FVector3f* Offset = Float3<FVector3f>(Raw, S, TEXT("Offset"), TEXT("Vector3f"));
						const FRotator3f* Rotation = Float3<FRotator3f>(Raw, S, TEXT("Rotation"), TEXT("Rotator3f"));
						// USmartObjectDefinition::GetSlotWorldTransform.
						Slot.World = FTransform(FRotator(Rotation ? *Rotation : FRotator3f::ZeroRotator), FVector(Offset ? *Offset : FVector3f::ZeroVector)) * Owner;
						Slot.bEnabled = McpReflect::Bool(Raw, S, TEXT("bEnabled"), true);
						Slot.bBehaviour = bDefaultBehaviour || CountObjects(Raw, S, TEXT("BehaviorDefinitions")) > 0;
						const FProperty* NameField = McpReflect::Field(S, TEXT("Name"));
						const FNameProperty* NameProp = CastField<FNameProperty>(NameField);
						const FName SlotName = NameProp ? NameProp->GetPropertyValue_InContainer(Raw) : NAME_None;
						Slot.Name = SlotName.IsNone() ? FString::Printf(TEXT("%s.%d"), *Object.Label, Index) : FString::Printf(TEXT("%s.%s"), *Object.Label, *SlotName.ToString());
						const FGameplayTagContainer* Own = Tags(Raw, S, TEXT("ActivityTags"));
						if (Own && (bOverride ? !Own->IsEmpty() : true))
						{
							Slot.Activities.AppendTags(*Own);
						}
						if (ObjectTags && (!bOverride || !Own || Own->IsEmpty()))
						{
							Slot.Activities.AppendTags(*ObjectTags);
						}
						Out.Slots.Add(MoveTemp(Slot));
						++Object.SlotCount;
					}
				}
			}
			Out.Objects.Add(MoveTemp(Object));
		}
	}
	return Out;
}

int32 CountObjects(const void* Container, const UStruct* Owner, FName Name)
{
	FScriptArrayHelper* Items = nullptr;
	FProperty* Inner = nullptr;
	TOptional<FScriptArrayHelper> Storage;
	const FObjectPropertyBase* Ref = nullptr;
	if (!McpReflect::Array(Container, Owner, Name, Items, Inner, Storage) || (Ref = CastField<FObjectPropertyBase>(Inner)) == nullptr)
	{
		return 0;
	}
	int32 Out = 0;
	for (int32 Index = 0; Index < Items->Num(); ++Index)
	{
		Out += Ref->GetObjectPropertyValue(Items->GetRawPtr(Index)) != nullptr;
	}
	return Out;
}
} // namespace McpSmartObjects
