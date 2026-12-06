// Copyright (c) 2025 EngineWire Contributors
//
// configure_lag_compensation's one pass, run first to plan (nothing written) and then to write.

#include "LagComp/McpLagCompConfigure.h"

#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameNetworkManager.h"
#include "LagComp/McpLagComp.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "UObject/UnrealType.h"

namespace McpLagComp
{
namespace
{
FString LagText(double Value)
{
	return FString::SanitizeFloat(Value, 0);
}

void LagSetBool(const UStruct* Struct, void* Container, const TCHAR* Name, bool bValue, const FString& Setting, FChanges& Changes)
{
	if (const FBoolProperty* Property = FindFProperty<FBoolProperty>(Struct, Name))
	{
		const bool bWas = Property->GetPropertyValue_InContainer(Container);
		if (Changes.bWrite && bWas != bValue)
		{
			Property->SetPropertyValue_InContainer(Container, bValue);
			Changes.Restore.Add([Property, Container, bWas] { Property->SetPropertyValue_InContainer(Container, bWas); });
		}
		Changes.Add(Setting, bWas ? TEXT("true") : TEXT("false"), bValue ? TEXT("true") : TEXT("false"));
	}
}

void LagSetNumber(const UStruct* Struct, void* Container, const TCHAR* Name, double Value, const FString& Setting, double Shown, FChanges& Changes)
{
	if (const FNumericProperty* Property = FindFProperty<FNumericProperty>(Struct, Name))
	{
		void* At = Property->ContainerPtrToValuePtr<void>(Container);
		const bool bFloat = Property->IsFloatingPoint();
		const double Was = bFloat ? Property->GetFloatingPointPropertyValue(At) : static_cast<double>(Property->GetSignedIntPropertyValue(At));
		const auto Set = [Property, At, bFloat](double To) { bFloat ? Property->SetFloatingPointPropertyValue(At, To) : Property->SetIntPropertyValue(At, static_cast<int64>(To)); };
		if (Changes.bWrite && Was != Value)
		{
			Set(Value);
			Changes.Restore.Add([Set, Was] { Set(Was); });
		}
		Changes.Add(Setting, LagText(Was * Shown), LagText(Value * Shown));
	}
}

} // namespace

void Apply(const FAsk& Ask, FChanges& Changes)
{
	UPhysicsSettings* Settings = GetMutableDefault<UPhysicsSettings>();
	if (const FStructProperty* Prediction = FindFProperty<FStructProperty>(UPhysicsSettings::StaticClass(), TEXT("PhysicsPrediction")))
	{
		void* Value = Prediction->ContainerPtrToValuePtr<void>(Settings);
		LagSetBool(Prediction->Struct, Value, TEXT("bEnablePhysicsPrediction"), Ask.bPrediction, TEXT("PhysicsPrediction.bEnablePhysicsPrediction"), Changes);
		if (Ask.Payload->HasField(TEXT("historyCapture")))
		{
			LagSetBool(Prediction->Struct, Value, TEXT("bEnablePhysicsHistoryCapture"), GetJsonBoolField(Ask.Payload, TEXT("historyCapture")), TEXT("PhysicsPrediction.bEnablePhysicsHistoryCapture"), Changes);
		}
		LagSetNumber(Prediction->Struct, Value, TEXT("MaxSupportedLatencyPrediction"), Ask.LatencyMs, TEXT("PhysicsPrediction.MaxSupportedLatencyPrediction"), 1.0, Changes);
	}
	// Prediction and history match client and server physics ticks, which needs fixed async steps.
	if (Ask.Payload->HasField(TEXT("asyncPhysics")) || Ask.bPrediction)
	{
		LagSetBool(UPhysicsSettings::StaticClass(), Settings, TEXT("bTickPhysicsAsync"), GetJsonBoolField(Ask.Payload, TEXT("asyncPhysics"), true), TEXT("bTickPhysicsAsync"), Changes);
	}
	LagSetNumber(UPhysicsSettings::StaticClass(), Settings, TEXT("AsyncFixedTimeStepSize"), Ask.StepMs / 1000.0, TEXT("AsyncFixedTimeStepSize (ms)"), 1000.0, Changes);
	if (Ask.bServerAuthority)
	{
		AGameNetworkManager* Network = GetMutableDefault<AGameNetworkManager>();
		LagSetBool(AGameNetworkManager::StaticClass(), Network, TEXT("ClientAuthorativePosition"), false, TEXT("GameNetworkManager.ClientAuthorativePosition"), Changes);
		LagSetBool(AGameNetworkManager::StaticClass(), Network, TEXT("bMovementTimeDiscrepancyDetection"), true, TEXT("GameNetworkManager.bMovementTimeDiscrepancyDetection"), Changes);
	}
	Changes.SettingRows = Changes.Rows.Num();

	// The mode goes to the named actors and Blueprints, or, with none named, to every replicated physics actor in
	// scope, as physics objects that interact should share one. Only a level actor answers to an actors entry.
	ForEachInScope(Ask.Paths, Ask.NamedClasses, [&](AActor& Actor, const FString& Name, UBlueprint* Owner)
	{
		const bool bNamed = Owner ? Ask.NamedClasses.ContainsByPredicate([Owner](const FString& Path) { const FString Package = Owner->GetOutermost()->GetName(); return Path == Package || Path.StartsWith(Package + TEXT(".")); }) : Ask.Named.Contains(Name);
		if (!Owner)
		{
			Changes.Found.Add(Name);
		}
		if (!Ask.Mode.IsEmpty() && (bNamed || (Ask.Named.IsEmpty() && Ask.NamedClasses.IsEmpty() && Ask.PhysicsNames.Contains(Name))))
		{
			const int64 Was = GetMode(Actor), To = ModeValue(Ask.Mode);
			if (Was != To)
			{
				Changes.Touch(Actor, Owner);
				if (Changes.bWrite)
				{
					Actor.Modify();
					SetMode(Actor, To);
					TWeakObjectPtr<AActor> Weak(&Actor);
					Changes.Restore.Add([Weak, Was] { if (AActor* Back = Weak.Get()) SetMode(*Back, Was); });
				}
			}
			Changes.Add(Name + TEXT(".PhysicsReplicationMode"), ModeName(Was), Ask.Mode);
		}
		ACharacter* Character = Ask.bServerAuthority ? Cast<ACharacter>(&Actor) : nullptr;
		UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
		for (const TCHAR* Flag : {TEXT("bServerAcceptClientAuthoritativePosition"), TEXT("bIgnoreClientMovementErrorChecksAndCorrection")})
		{
			const FBoolProperty* Property = Movement ? FindFProperty<FBoolProperty>(Movement->GetClass(), Flag) : nullptr;
			if (Property && Property->GetPropertyValue_InContainer(Movement))
			{
				Changes.Touch(Actor, Owner);
				if (Changes.bWrite)
				{
					Movement->Modify();
				}
				LagSetBool(Movement->GetClass(), Movement, Flag, false, Name + TEXT(".") + Flag, Changes);
			}
		}
	});
}

FString Forbidden(const FChanges& Plan, bool bPersist)
{
	using namespace McpCapabilityPrincipal;
	if ((Plan.SettingRows > 0 || bPersist) && ActiveRequestIsPathRestricted())
	{
		return TEXT("The project's physics and network settings lie under none of this caller's paths.");
	}
	for (const AActor* Actor : Plan.Actors)
	{
		if (!ActiveRequestPermitsObject(Actor))
		{
			return FString::Printf(TEXT("'%s' is in a level outside this caller's paths."), *Actor->GetActorLabel());
		}
	}
	for (const UBlueprint* Blueprint : Plan.Blueprints)
	{
		const FString Package = Blueprint->GetOutermost()->GetName();
		if (McpSafeOperations::IsEngineContentPackage(Package) || !ActiveRequestPermitsPath(Package))
		{
			return FString::Printf(TEXT("%s cannot be changed here (engine content, or outside this caller's paths)."), *Package);
		}
	}
	return FString();
}
} // namespace McpLagComp
