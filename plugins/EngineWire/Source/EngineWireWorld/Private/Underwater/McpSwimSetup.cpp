// Copyright (c) 2025 EngineWire Contributors
//
// build_environment setup_swimming: makes the level's water swimmable. Each water body gets water physics volumes whose
// top is its surface (a lake or ocean one box; a river a chain of boxes along its course, each short enough that the
// surface falls no more than the tolerance along it), and the underwater look its type's defaults give. With a Character
// Blueprint, the character can swim and gets the Oxygen behaviour (Resources/Recipes/Character/Oxygen.json). The result
// is then judged by verify_underwater.

#include "Underwater/McpUnderwater.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Editor.h"
#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PhysicsVolume.h"
#include "ScopedTransaction.h"
#include "Water/McpWaterScene.h"

#define LOCTEXT_NAMESPACE "McpUnderwater"

namespace McpEnvironmentHandlers
{
ENGINEWIRE_API void McpApplyWaterBodyDefaults(AActor* WaterActor, TSharedPtr<FJsonObject> Resp);
}

namespace McpUnderwater
{
bool HandleSetupSwimming(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || GEditor->PlayWorld)
	{
		Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play In Editor first: the level cannot change while it plays.") : TEXT("No editor level is open."), World ? TEXT("PIE_ACTIVE") : TEXT("NO_WORLD"));
		return true;
	}
	McpWater::FScene Scene;
	McpWater::Read(World, Scene);
	TSet<AActor*> Only;
	const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
	if (Payload->TryGetArrayField(TEXT("waterBodies"), Names))
	{
		for (const TSharedPtr<FJsonValue>& Name : *Names)
		{
			AActor* Actor = FindActorByNameInWorldForMcp(World, Name->AsString(), false);
			if (!Actor || !Scene.Bodies.ContainsByPredicate([Actor](const McpWater::FBody& Body) { return Body.Actor == Actor; }))
			{
				Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("waterBodies names '%s', which is no water body in the level."), *Name->AsString()), TEXT("ACTOR_NOT_FOUND"));
				return true;
			}
			Only.Add(Actor);
		}
	}
	UBlueprint* Character = nullptr;
	const FString CharacterPath = GetJsonStringField(Payload, TEXT("characterPath"));
	if (!CharacterPath.IsEmpty())
	{
		Character = LoadObject<UBlueprint>(nullptr, *CharacterPath);
		if (!Character || !Character->GeneratedClass || !Character->GeneratedClass->IsChildOf(ACharacter::StaticClass()))
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is no Character Blueprint, and only a Character swims."), *CharacterPath), TEXT("NOT_A_CHARACTER"));
			return true;
		}
	}
	if (Scene.Bodies.Num() == 0 && !Character)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The level has no water bodies to swim in (build_environment create_water_body adds one)."), TEXT("NO_WATER"));
		return true;
	}
	// Every write is checked before the first: the water bodies (named ones refused, the rest skipped), the volumes an
	// earlier run made for them, the level the new volumes go into, and the character.
	const auto Refuse = [&](const FString& What)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is outside this caller's paths. Nothing was changed."), *What), TEXT("PATH_NOT_PERMITTED"));
		return true;
	};
	TArray<const McpWater::FBody*> Targets;
	for (const McpWater::FBody& Body : Scene.Bodies)
	{
		if (Only.Num() && !Only.Contains(Body.Actor))
		{
			continue;
		}
		if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Body.Actor))
		{
			if (Only.Num())
			{
				return Refuse(Body.Actor->GetActorLabel());
			}
			continue;
		}
		for (const AActor* Old : Earlier(World, Body))
		{
			if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Old))
			{
				return Refuse(Old->GetActorLabel());
			}
		}
		Targets.Add(&Body);
	}
	if (Targets.Num() && !McpCapabilityPrincipal::ActiveRequestPermitsObject(World->GetCurrentLevel()))
	{
		return Refuse(FString::Printf(TEXT("The current level %s"), *World->GetCurrentLevel()->GetOutermost()->GetName()));
	}
	if (Character && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Character))
	{
		return Refuse(Character->GetPathName());
	}
	const double Tolerance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("surfaceToleranceCm"), 25.0), 5.0, 1000.0);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Made;
	// The character goes first: its recipe is the step that can fail, and puts the Blueprint back itself when it does, so
	// a failure leaves the level as it was. The level's volumes and looks, and the class defaults, are then one undo step.
	if (Character)
	{
		const double Breath = FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("breathSeconds"), 30.0));
		TMap<FString, TSharedPtr<FJsonValue>> Values;
		Values.Add(TEXT("Seconds"), MakeShared<FJsonValueNumber>(Breath));
		Values.Add(TEXT("Refill"), MakeShared<FJsonValueNumber>(FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("refillPerSecond"), 5.0))));
		Values.Add(TEXT("Damage"), MakeShared<FJsonValueNumber>(FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("drownDamagePerSecond"), 10.0))));
		if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, Character, TEXT("Character"), TEXT("Oxygen"), Values, Result))
		{
			return true;
		}
		// The class defaults after the compile: the character may swim, at the speed asked for.
		ACharacter* Defaults = Cast<ACharacter>(Character->GeneratedClass->GetDefaultObject());
		if (UCharacterMovementComponent* Movement = Defaults ? Defaults->GetCharacterMovement() : nullptr)
		{
			Movement->Modify();
			Movement->GetNavAgentPropertiesRef().bCanSwim = true;
			if (Payload->HasField(TEXT("swimSpeed")))
			{
				Movement->MaxSwimSpeed = static_cast<float>(FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("swimSpeed"), 300.0)));
			}
			Result->SetNumberField(TEXT("swimSpeed"), Movement->MaxSwimSpeed);
		}
		Character->MarkPackageDirty();
		Result->SetBoolField(TEXT("saved"), McpSafeAssetSave(Character));
		Result->SetNumberField(TEXT("breathSeconds"), Breath);
	}
	if (Targets.Num())
	{
		const FScopedTransaction Transaction(LOCTEXT("SetupSwimming", "Set Up Swimming"));
		for (const McpWater::FBody* Body : Targets)
		{
			Fill(World, *Body, Tolerance, Made);
			if (GetJsonBoolField(Payload, TEXT("underwaterLook"), true))
			{
				Body->Actor->Modify();
				McpEnvironmentHandlers::McpApplyWaterBodyDefaults(Body->Actor, Result);
			}
		}
	}
	const int32 Bodies = Targets.Num();
	Result->SetArrayField(TEXT("volumes"), Made);
	Result->SetNumberField(TEXT("bodies"), Bodies);
	// The verdict on what was built, with this character's breath and speed.
	const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>();
	Check->SetStringField(TEXT("characterPath"), CharacterPath);
	for (const TCHAR* Field : {TEXT("cellCm"), TEXT("surfaceToleranceCm"), TEXT("maxCells"), TEXT("breathSeconds"), TEXT("swimSpeed")})
	{
		if (Payload->HasField(Field))
		{
			Check->SetNumberField(Field, GetJsonNumberField(Payload, Field, 0.0));
		}
	}
	FJudged Judged;
	if (!Judge(World, Check, Judged))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The water is set up (%d volume(s)), but verify_underwater could not judge it: %s"), Made.Num(), *Judged.Message), Judged.ErrorCode);
		return true;
	}
	Result->SetObjectField(TEXT("verify"), Judged.Result);
	Result->SetStringField(TEXT("verdict"), Judged.Result->GetStringField(TEXT("verdict")));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d water volume(s) for %d water bod%s%s; verify_underwater: %s"),
		Made.Num(), Bodies, Bodies == 1 ? TEXT("y") : TEXT("ies"), Character ? TEXT(", and the character swims and holds its breath") : TEXT(""), *Judged.Message), Result);
	return true;
}
} // namespace McpUnderwater

#undef LOCTEXT_NAMESPACE
