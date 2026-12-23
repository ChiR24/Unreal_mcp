// Copyright (c) 2025 EngineWire Contributors
//
// A character's moves, read from what it moves with: a CharacterMovementComponent (JumpZVelocity, MaxWalkSpeed,
// GravityScale, MaxStepHeight, the walkable floor) or, by reflection with no link to the plugin, a Mover
// CharacterMoverComponent (its CommonLegacyMovementSettings: JumpUpwardsSpeed, MaxSpeed, MaxStepHeight,
// MaxWalkSlopeCosine; its gravity override, else the level's); the capsule from its capsule component.

#include "Traversal/McpTraversal.h"

#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "UObject/UnrealType.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpTraversal
{
namespace
{
// The class's components: native ones on its default object and those its Blueprints' construction scripts add.
TArray<UActorComponent*> ComponentsOf(UClass* Class, const AActor* Instance)
{
	TArray<UActorComponent*> Found;
	if (Instance)
	{
		Instance->GetComponents(Found);
		return Found;
	}
	if (const AActor* Default = Cast<AActor>(Class->GetDefaultObject()))
	{
		Default->GetComponents(Found);
	}
	for (UClass* Each = Class; Each; Each = Each->GetSuperClass())
	{
		const UBlueprintGeneratedClass* Generated = Cast<UBlueprintGeneratedClass>(Each);
		if (Generated && Generated->SimpleConstructionScript)
		{
			for (const USCS_Node* Node : Generated->SimpleConstructionScript->GetAllNodes())
			{
				if (Node && Node->ComponentTemplate)
				{
					Found.Add(Node->ComponentTemplate);
				}
			}
		}
	}
	return Found;
}

bool ReadNumber(const UObject* Object, const TCHAR* Name, double& Out)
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

// A Mover component's CommonLegacyMovementSettings: its own, else the class defaults it would be made with.
const UObject* LegacySettings(const UActorComponent* Mover)
{
	const FArrayProperty* Shared = FindFProperty<FArrayProperty>(Mover->GetClass(), TEXT("SharedSettings"));
	const FObjectPropertyBase* Inner = Shared ? CastField<FObjectPropertyBase>(Shared->Inner) : nullptr;
	if (Inner)
	{
		FScriptArrayHelper Helper(Shared, Shared->ContainerPtrToValuePtr<void>(Mover));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			const UObject* Each = Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index));
			if (Each && Each->GetClass()->GetName() == TEXT("CommonLegacyMovementSettings"))
			{
				return Each;
			}
		}
	}
	const UClass* Settings = FindObject<UClass>(nullptr, TEXT("/Script/Mover.CommonLegacyMovementSettings"));
	return Settings ? Settings->GetDefaultObject() : nullptr;
}
} // namespace

bool ReadMoves(UWorld* World, UClass* Class, const AActor* Instance, FMoves& Out)
{
	const double LevelGravity = World ? -World->GetGravityZ() : 980.0;
	const UClass* MoverClass = FindObject<UClass>(nullptr, TEXT("/Script/Mover.MoverComponent"));
	bool bRead = false, bCapsule = false;
	for (const UActorComponent* Component : ComponentsOf(Class, Instance))
	{
		if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Component); Capsule && !bCapsule)
		{
			bCapsule = true;
			Out.RadiusCm = Capsule->GetScaledCapsuleRadius();
			Out.HalfHeightCm = Capsule->GetScaledCapsuleHalfHeight();
		}
		if (bRead)
		{
			continue;
		}
		if (const UCharacterMovementComponent* Movement = Cast<UCharacterMovementComponent>(Component))
		{
			Out.JumpCmS = Movement->JumpZVelocity;
			Out.SpeedCmS = Movement->MaxWalkSpeed;
			Out.GravityCmS2 = LevelGravity * Movement->GravityScale;
			Out.StepCm = Movement->MaxStepHeight;
			Out.WalkableZ = Movement->GetWalkableFloorZ();
			Out.Source = TEXT("CharacterMovement");
			bRead = true;
		}
		else if (MoverClass && Component->IsA(MoverClass))
		{
			const UObject* Settings = LegacySettings(Component);
			double Value = 0.0;
			Out.JumpCmS = ReadNumber(Settings, TEXT("JumpUpwardsSpeed"), Value) ? Value : Out.JumpCmS;
			Out.SpeedCmS = ReadNumber(Settings, TEXT("MaxSpeed"), Value) ? Value : Out.SpeedCmS;
			Out.StepCm = ReadNumber(Settings, TEXT("MaxStepHeight"), Value) ? Value : Out.StepCm;
			Out.WalkableZ = ReadNumber(Settings, TEXT("MaxWalkSlopeCosine"), Value) ? Value : Out.WalkableZ;
			const FBoolProperty* Override = FindFProperty<FBoolProperty>(Component->GetClass(), TEXT("bHasGravityOverride"));
			const FStructProperty* Accel = FindFProperty<FStructProperty>(Component->GetClass(), TEXT("GravityAccelOverride"));
			const bool bOverride = Override && Accel && Accel->Struct == TBaseStructure<FVector>::Get() && Override->GetPropertyValue_InContainer(Component);
			Out.GravityCmS2 = bOverride ? -Accel->ContainerPtrToValuePtr<FVector>(Component)->Z : LevelGravity;
			Out.Source = TEXT("Mover");
			bRead = true;
		}
	}
	return bRead;
}

bool MovesFrom(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FMoves& Out, FString& Code, FString& Error)
{
	Out = FMoves();
	Out.GravityCmS2 = World ? -World->GetGravityZ() : Out.GravityCmS2;
	Out.Source = TEXT("given");
	FString Name;
	if (Payload->TryGetStringField(TEXT("character"), Name) && !Name.IsEmpty())
	{
		UClass* Class = nullptr;
		const AActor* Instance = nullptr;
		if (const UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *Name, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			Class = Blueprint->GeneratedClass;
		}
		else if (UClass* Loaded = LoadObject<UClass>(nullptr, *Name, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			Class = Loaded;
		}
		else if (World)
		{
			for (TActorIterator<AActor> It(World); It && !Instance; ++It)
			{
				if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
				{
					continue;
				}
				Instance = It->GetActorLabel() == Name || It->GetName() == Name ? *It : nullptr;
			}
			Class = Instance ? Instance->GetClass() : nullptr;
		}
		if (!Class || !Class->IsChildOf(AActor::StaticClass()))
		{
			Code = TEXT("CHARACTER_NOT_FOUND");
			Error = FString::Printf(TEXT("character: no Blueprint, actor class or placed actor is called %s."), *Name);
			return false;
		}
		Out.Source.Reset();
		if (!ReadMoves(World, Class, Instance, Out))
		{
			Code = TEXT("NO_MOVEMENT");
			Error = FString::Printf(TEXT("%s has neither a CharacterMovementComponent nor a Mover component to read its moves from."), *Name);
			return false;
		}
	}
	const TSharedPtr<FJsonObject>* Given = nullptr;
	if (Payload->TryGetObjectField(TEXT("moves"), Given))
	{
		const auto Take = [&](const TCHAR* Field, double& Into, double Low, double High)
		{
			double Value = 0.0;
			if ((*Given)->TryGetNumberField(Field, Value))
			{
				Into = FMath::Clamp(Value, Low, High);
			}
		};
		Take(TEXT("radiusCm"), Out.RadiusCm, 1.0, 1000.0);
		Take(TEXT("halfHeightCm"), Out.HalfHeightCm, 1.0, 2000.0);
		Take(TEXT("speedCmS"), Out.SpeedCmS, 0.0, 1e5);
		Take(TEXT("jumpCmS"), Out.JumpCmS, 0.0, 1e5);
		Take(TEXT("gravityCmS2"), Out.GravityCmS2, 1.0, 1e5);
		Take(TEXT("stepCm"), Out.StepCm, 0.0, 1000.0);
		Take(TEXT("maxDropCm"), Out.MaxDropCm, 0.0, 1e6);
		double Degrees = 0.0;
		if ((*Given)->TryGetNumberField(TEXT("walkableDeg"), Degrees))
		{
			Out.WalkableZ = FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Degrees, 0.0, 89.0)));
		}
	}
	Out.HalfHeightCm = FMath::Max(Out.HalfHeightCm, Out.RadiusCm);
	if (Out.GravityCmS2 <= 0.0)
	{
		Code = TEXT("INVALID_ARGUMENT");
		Error = TEXT("Gravity does not pull down here, so no jump comes back to the ground.");
		return false;
	}
	return true;
}
} // namespace McpTraversal
