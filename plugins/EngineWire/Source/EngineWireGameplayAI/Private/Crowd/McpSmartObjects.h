// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

class AActor;
class UActorComponent;
class UObject;
class UWorld;

// The level's smart objects as the crowd tools read them, by reflection on the SmartObjects plugin (no link to it): each
// Smart Object component, the definition asset it names (DefinitionRef.SmartObjectDefinition) and that definition's slots
// placed in the world the way USmartObjectDefinition::GetSlotWorldTransform places them, each with the activity tags a
// request matches against (the slot's own and the object's, merged by the definition's ActivityTagsMergingPolicy).
namespace McpSmartObjects
{
inline const TCHAR* ComponentClassPath = TEXT("/Script/SmartObjectsModule.SmartObjectComponent");
inline const TCHAR* DefinitionClassPath = TEXT("/Script/SmartObjectsModule.SmartObjectDefinition");

struct FSlot
{
	int32 Object = INDEX_NONE;  // index into the objects read
	int32 Index = INDEX_NONE;   // the slot's index in its definition
	FString Name;
	FTransform World;
	FGameplayTagContainer Activities;
	bool bEnabled = true;
	bool bBehaviour = false;  // a behaviour definition of its own or the definition's default: the engine refuses a slot with none
};

struct FObject
{
	AActor* Owner = nullptr;
	UActorComponent* Component = nullptr;
	UObject* Definition = nullptr;
	FString Label;
	int32 SlotCount = 0;
};

struct FLevel
{
	TArray<FObject> Objects;
	TArray<FSlot> Slots;
};

/** Every Smart Object component in the level and its slots (Only, when not empty, keeps the objects whose owner's label
 *  or name is in it). */
FLevel Read(UWorld* World, const TArray<FString>& Only = {});

/** Non-null entries of an object array field (a definition's or a slot's behaviour definitions). */
int32 CountObjects(const void* Container, const UStruct* Owner, FName Name);

/** A slot as it lives in a definition: where on the object, which way it faces, what it is for. */
struct FSlotSpec
{
	FVector Offset = FVector::ZeroVector;
	double Yaw = 0.0;
	FGameplayTagContainer Activities;
	FString Name;
};

/** The definition at Path written with Slots (made when there is none), saved; null with Error. A definition with no
 *  default behaviour gets one of BehaviourClass (a USmartObjectBehaviorDefinition class path), else of the first loaded
 *  of the GameplayBehavior, GameplayInteraction and Mass behaviour definitions; BehaviourUsed names it. */
UObject* WriteDefinition(const FString& Path, const TArray<FSlotSpec>& Slots, const FString& BehaviourClass, FString& BehaviourUsed, FString& Error);

/** Owner's Smart Object component (added when it has none) set to Definition. Null with Error. */
UActorComponent* Attach(AActor* Owner, UObject* Definition, FString& Error);

/** The tag, registered in the project's tag table when it is new (DefaultGameplayTags.ini). Invalid with Error when Name
 *  is no valid tag name; a tag added to the ini is appended to Added. */
FGameplayTag Tag(const FString& Name, FString& Error, TArray<FString>* Added = nullptr);
/** Takes the tags Tag added (Added) back out of the project's tag table, for a request refused after adding them. */
void ForgetTags(const TArray<FString>& Added);
// Whether Name is a gameplay tag the project can hold, read only (Tag adds one the table lacks to the ini).
bool TagNameValid(const FString& Name, FString& Error);
} // namespace McpSmartObjects
