// Copyright (c) 2025 EngineWire Contributors
//
// verify_lag_compensation and configure_lag_compensation: the requests. A configure sets the physics settings for this
// editor (they take on worlds made after it: the next Play), the physics replication mode of actors and Blueprints,
// and the server's authority over movement; with persist the settings go to DefaultEngine.ini and DefaultGame.ini. It
// answers with verify_lag_compensation's checks and each setting changed.

#include "LagComp/McpLagComp.h"

#include "Dom/JsonObject.h"
#include "EditorAssetLibrary.h"
#include "Engine/Blueprint.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameNetworkManager.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "UObject/UnrealType.h"

namespace McpLagComp
{
namespace
{
TArray<FString> LagStrings(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
	TArray<FString> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Payload->TryGetArrayField(Field, Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			Out.Add(Value->AsString());
		}
	}
	return Out;
}

FFacts LagRead(const TSharedPtr<FJsonObject>& Payload)
{
	const TArray<FString> Paths = Payload->HasField(TEXT("paths")) ? LagStrings(Payload, TEXT("paths")) : TArray<FString>{TEXT("/Game")};
	FFacts Facts = ReadFacts(Paths, LagStrings(Payload, TEXT("classPaths")), GetJsonNumberField(Payload, TEXT("targetLatencyMs"), -1.0));
	Facts.JitterMs = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("jitterMs"), 0.0));
	Facts.LossBurst = FMath::Max(0, static_cast<int32>(GetJsonNumberField(Payload, TEXT("lossBurst"), 0.0)));
	Facts.bInOrder = GetJsonBoolField(Payload, TEXT("inOrder"), false);
	return Facts;
}

// The settings rows a configure changed: setting, from, to.
struct FChanges
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	void Add(const FString& Setting, const FString& From, const FString& To)
	{
		if (From != To)
		{
			const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("setting"), Setting);
			Row->SetStringField(TEXT("from"), From);
			Row->SetStringField(TEXT("to"), To);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
	}
};

FString LagText(double Value)
{
	return FString::SanitizeFloat(Value, 0);
}

void LagSetBool(const UStruct* Struct, void* Container, const TCHAR* Name, bool bValue, const FString& Setting, FChanges& Changes)
{
	if (const FBoolProperty* Property = FindFProperty<FBoolProperty>(Struct, Name))
	{
		const bool bWas = Property->GetPropertyValue_InContainer(Container);
		Property->SetPropertyValue_InContainer(Container, bValue);
		Changes.Add(Setting, bWas ? TEXT("true") : TEXT("false"), bValue ? TEXT("true") : TEXT("false"));
	}
}

void LagSetNumber(const UStruct* Struct, void* Container, const TCHAR* Name, double Value, const FString& Setting, double Shown, FChanges& Changes)
{
	if (const FNumericProperty* Property = FindFProperty<FNumericProperty>(Struct, Name))
	{
		void* At = Property->ContainerPtrToValuePtr<void>(Container);
		const double Was = Property->IsFloatingPoint() ? Property->GetFloatingPointPropertyValue(At) : static_cast<double>(Property->GetSignedIntPropertyValue(At));
		Property->IsFloatingPoint() ? Property->SetFloatingPointPropertyValue(At, Value) : Property->SetIntPropertyValue(At, static_cast<int64>(Value));
		Changes.Add(Setting, LagText(Was * Shown), LagText(Value * Shown));
	}
}

bool Refuse(UEngineWireSubsystem& Bridge, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& RequestId, const FString& Text, const TCHAR* Code)
{
	Bridge.SendAutomationError(Socket, RequestId, Text, Code);
	return true;
}
} // namespace

bool HandleVerifyLagCompensation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const TSharedPtr<FJsonObject> Result = Verify(LagRead(Payload));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Lag compensation checked (prediction %s, %d frames of history, %d replicated physics actors): %s."),
		Result->GetBoolField(TEXT("physicsPrediction")) ? TEXT("on") : TEXT("off"), static_cast<int32>(Result->GetNumberField(TEXT("historyFrames"))),
		Result->GetArrayField(TEXT("physicsActors")).Num(), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleConfigureLagCompensation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FFacts Before = LagRead(Payload);
	const bool bPrediction = GetJsonBoolField(Payload, TEXT("prediction"), Before.bPredictionAvailable);
	// The history's latency and its capture are Physics Prediction settings: an engine without them has nowhere to put them.
	const bool bPredictionAsked = bPrediction || Payload->HasField(TEXT("maxLatencyMs")) || GetJsonBoolField(Payload, TEXT("historyCapture"), false);
	if (bPredictionAsked && !Before.bPredictionAvailable)
	{
		return Refuse(Bridge, Socket, RequestId, TEXT("This engine has no networked Physics Prediction settings (UE 5.4 and later have them)."), TEXT("PREDICTION_UNAVAILABLE"));
	}
	const FString Mode = GetJsonStringField(Payload, TEXT("replicationMode"));
	if (!Mode.IsEmpty() && ModeValue(Mode) < 0)
	{
		return Refuse(Bridge, Socket, RequestId, FString::Printf(TEXT("Unknown replicationMode '%s': default, predictive_interpolation, resimulation or none."), *Mode), TEXT("INVALID_ARGUMENT"));
	}
	if (!Mode.IsEmpty() && !ModeAvailable())
	{
		return Refuse(Bridge, Socket, RequestId, TEXT("This engine's actors have no physics replication mode (AActor::PhysicsReplicationMode)."), TEXT("MODE_UNAVAILABLE"));
	}
	const double StepMs = GetJsonNumberField(Payload, TEXT("fixedStepMs"), Before.StepMs);
	const double TargetMs = GetJsonNumberField(Payload, TEXT("targetLatencyMs"), -1.0);
	const double LatencyMs = GetJsonNumberField(Payload, TEXT("maxLatencyMs"), FMath::Max(Before.MaxLatencyMs, TargetMs));
	if (StepMs <= 0.0 || (Before.bPredictionAvailable && LatencyMs <= 0.0))
	{
		return Refuse(Bridge, Socket, RequestId, TEXT("fixedStepMs and maxLatencyMs must be above 0."), TEXT("INVALID_ARGUMENT"));
	}
	const TArray<FString> Named = LagStrings(Payload, TEXT("actors"));
	const TArray<FString> NamedClasses = LagStrings(Payload, TEXT("classPaths"));

	FChanges Changes;
	UPhysicsSettings* Settings = GetMutableDefault<UPhysicsSettings>();
	if (const FStructProperty* Prediction = FindFProperty<FStructProperty>(UPhysicsSettings::StaticClass(), TEXT("PhysicsPrediction")))
	{
		void* Value = Prediction->ContainerPtrToValuePtr<void>(Settings);
		LagSetBool(Prediction->Struct, Value, TEXT("bEnablePhysicsPrediction"), bPrediction, TEXT("PhysicsPrediction.bEnablePhysicsPrediction"), Changes);
		if (Payload->HasField(TEXT("historyCapture")))
		{
			LagSetBool(Prediction->Struct, Value, TEXT("bEnablePhysicsHistoryCapture"), GetJsonBoolField(Payload, TEXT("historyCapture")), TEXT("PhysicsPrediction.bEnablePhysicsHistoryCapture"), Changes);
		}
		LagSetNumber(Prediction->Struct, Value, TEXT("MaxSupportedLatencyPrediction"), LatencyMs, TEXT("PhysicsPrediction.MaxSupportedLatencyPrediction"), 1.0, Changes);
	}
	// Prediction and history match client and server physics ticks, which needs fixed async steps.
	if (Payload->HasField(TEXT("asyncPhysics")) || bPrediction)
	{
		LagSetBool(UPhysicsSettings::StaticClass(), Settings, TEXT("bTickPhysicsAsync"), GetJsonBoolField(Payload, TEXT("asyncPhysics"), true), TEXT("bTickPhysicsAsync"), Changes);
	}
	LagSetNumber(UPhysicsSettings::StaticClass(), Settings, TEXT("AsyncFixedTimeStepSize"), StepMs / 1000.0, TEXT("AsyncFixedTimeStepSize (ms)"), 1000.0, Changes);

	// The mode goes to the named actors and Blueprints, or, with none named, to every replicated physics actor in
	// scope, as physics objects that interact should share one.
	const bool bServerAuthority = GetJsonBoolField(Payload, TEXT("serverAuthority"), false);
	TSet<FString> PhysicsNames;
	for (const FPhysicsActor& Each : Before.PhysicsActors)
	{
		PhysicsNames.Add(Each.Name);
	}
	TSet<FString> Found;
	TSet<UBlueprint*> ToSave;
	ForEachInScope(Payload->HasField(TEXT("paths")) ? LagStrings(Payload, TEXT("paths")) : TArray<FString>{TEXT("/Game")}, NamedClasses,
		[&](AActor& Actor, const FString& Name, UBlueprint* Owner)
		{
			const bool bNamed = Owner ? NamedClasses.ContainsByPredicate([Owner](const FString& Path) { const FString Package = Owner->GetOutermost()->GetName(); return Path == Package || Path.StartsWith(Package + TEXT(".")); }) : Named.Contains(Name);
			Found.Add(Name);
			if (!Mode.IsEmpty() && (bNamed || (Named.IsEmpty() && NamedClasses.IsEmpty() && PhysicsNames.Contains(Name))))
			{
				const int64 Was = GetMode(Actor);
				Actor.Modify();
				SetMode(Actor, ModeValue(Mode));
				Changes.Add(Name + TEXT(".PhysicsReplicationMode"), ModeName(Was), Mode);
				if (Owner)
				{
					ToSave.Add(Owner);
				}
			}
			ACharacter* Character = bServerAuthority ? Cast<ACharacter>(&Actor) : nullptr;
			UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
			for (const TCHAR* Flag : {TEXT("bServerAcceptClientAuthoritativePosition"), TEXT("bIgnoreClientMovementErrorChecksAndCorrection")})
			{
				const FBoolProperty* Property = Movement ? FindFProperty<FBoolProperty>(Movement->GetClass(), Flag) : nullptr;
				if (Property && Property->GetPropertyValue_InContainer(Movement))
				{
					Movement->Modify();
					LagSetBool(Movement->GetClass(), Movement, Flag, false, Name + TEXT(".") + Flag, Changes);
					if (Owner)
				{
					ToSave.Add(Owner);
				}
				}
			}
		});
	for (const FString& Name : Named)
	{
		if (!Found.Contains(Name))
		{
			return Refuse(Bridge, Socket, RequestId, FString::Printf(TEXT("No actor labelled '%s' in the editor level."), *Name), TEXT("ACTOR_NOT_FOUND"));
		}
	}
	AGameNetworkManager* Network = GetMutableDefault<AGameNetworkManager>();
	if (bServerAuthority)
	{
		LagSetBool(AGameNetworkManager::StaticClass(), Network, TEXT("ClientAuthorativePosition"), false, TEXT("GameNetworkManager.ClientAuthorativePosition"), Changes);
		LagSetBool(AGameNetworkManager::StaticClass(), Network, TEXT("bMovementTimeDiscrepancyDetection"), true, TEXT("GameNetworkManager.bMovementTimeDiscrepancyDetection"), Changes);
	}
	TArray<TSharedPtr<FJsonValue>> Saved;
	for (UBlueprint* Blueprint : ToSave)
	{
		Blueprint->Modify();
		if (!UEditorAssetLibrary::SaveLoadedAsset(Blueprint, false))
		{
			return Refuse(Bridge, Socket, RequestId, FString::Printf(TEXT("%s was changed but could not be saved."), *Blueprint->GetPathName()), TEXT("SAVE_FAILED"));
		}
		Saved.Add(MakeShared<FJsonValueString>(Blueprint->GetPathName()));
	}
	TArray<TSharedPtr<FJsonValue>> Persisted;
	if (GetJsonBoolField(Payload, TEXT("persist"), false))
	{
		if (!Settings->TryUpdateDefaultConfigFile() || (bServerAuthority && !Network->TryUpdateDefaultConfigFile()))
		{
			return Refuse(Bridge, Socket, RequestId, TEXT("The settings were set for this session but the project's config could not be written (read-only or locked?)."), TEXT("PERSIST_FAILED"));
		}
		Persisted.Add(MakeShared<FJsonValueString>(TEXT("PhysicsSettings")));
		if (bServerAuthority)
		{
			Persisted.Add(MakeShared<FJsonValueString>(TEXT("GameNetworkManager")));
		}
	}
	const TSharedPtr<FJsonObject> Result = Verify(LagRead(Payload));
	Result->SetArrayField(TEXT("changed"), Changes.Rows);
	Result->SetArrayField(TEXT("saved"), Saved);
	Result->SetArrayField(TEXT("persisted"), Persisted);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Lag compensation configured (%d changes; settings take on the next Play): %s."), Changes.Rows.Num(),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpLagComp
