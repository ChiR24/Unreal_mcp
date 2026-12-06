// Copyright (c) 2025 EngineWire Contributors
//
// configure_lag_compensation: sets the physics settings for this editor (they take on worlds made after it: the next
// Play), the physics replication mode of actors and Blueprints, and the server's authority over movement; with persist
// the settings go to DefaultEngine.ini and DefaultGame.ini. It answers with verify_lag_compensation's checks and each
// setting changed.
//
// The same pass runs twice: first to plan (nothing written: which settings, actors and Blueprints would change), so
// every refusal comes before a write; then to write, as one undo step for the actors and Blueprints. A save or persist
// that still fails puts every value back, saves the Blueprints already saved again, and the step is cancelled.

#include "LagComp/McpLagCompConfigure.h"

#include "LagComp/McpLagComp.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Engine/Blueprint.h"
#include "GameFramework/GameNetworkManager.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Safety/McpSafeOperations.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "McpLagComp"

namespace McpLagComp
{
namespace
{
bool ConfigWritable(const UObject& Defaults)
{
	const FString File = FPaths::ConvertRelativePathToFull(Defaults.GetDefaultConfigFilename());
	return !IFileManager::Get().FileExists(*File) || !IFileManager::Get().IsReadOnly(*File);
}
} // namespace

bool HandleConfigureLagCompensation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const auto Refuse = [&](const FString& Text, const TCHAR* Code) { Bridge.SendAutomationError(Socket, RequestId, Text, Code); return true; };
	const FFacts Before = LagRead(Payload);
	FAsk Ask;
	Ask.Payload = Payload;
	Ask.bPrediction = GetJsonBoolField(Payload, TEXT("prediction"), Before.bPrediction);
	// The history's latency and its capture are Physics Prediction settings: an engine without them has nowhere to put them.
	if ((Ask.bPrediction || Payload->HasField(TEXT("maxLatencyMs")) || GetJsonBoolField(Payload, TEXT("historyCapture"), false)) && !Before.bPredictionAvailable)
	{
		return Refuse(TEXT("This engine has no networked Physics Prediction settings (UE 5.4 and later have them)."), TEXT("PREDICTION_UNAVAILABLE"));
	}
	Ask.Mode = GetJsonStringField(Payload, TEXT("replicationMode"));
	if (!Ask.Mode.IsEmpty() && ModeValue(Ask.Mode) < 0)
	{
		return Refuse(FString::Printf(TEXT("Unknown replicationMode '%s': default, predictive_interpolation, resimulation or none."), *Ask.Mode), TEXT("INVALID_ARGUMENT"));
	}
	if (!Ask.Mode.IsEmpty() && !ModeAvailable())
	{
		return Refuse(TEXT("This engine's actors have no physics replication mode (AActor::PhysicsReplicationMode)."), TEXT("MODE_UNAVAILABLE"));
	}
	Ask.StepMs = GetJsonNumberField(Payload, TEXT("fixedStepMs"), Before.StepMs);
	Ask.LatencyMs = GetJsonNumberField(Payload, TEXT("maxLatencyMs"), FMath::Max(Before.MaxLatencyMs, GetJsonNumberField(Payload, TEXT("targetLatencyMs"), -1.0)));
	// The history holds maxLatencyMs / fixedStepMs frames on every predicted body, so both are bounded.
	if (Ask.StepMs < 1.0 || Ask.StepMs > 100.0 || (Before.bPredictionAvailable && (Ask.LatencyMs <= 0.0 || Ask.LatencyMs > 2000.0)))
	{
		return Refuse(TEXT("fixedStepMs must be 1 to 100 and maxLatencyMs above 0 and at most 2000."), TEXT("INVALID_ARGUMENT"));
	}
	Ask.Paths = Payload->HasField(TEXT("paths")) ? LagStrings(Payload, TEXT("paths")) : TArray<FString>{TEXT("/Game")};
	Ask.Named = LagStrings(Payload, TEXT("actors"));
	Ask.NamedClasses = LagStrings(Payload, TEXT("classPaths"));
	Ask.bServerAuthority = GetJsonBoolField(Payload, TEXT("serverAuthority"), false);
	for (const FPhysicsActor& Each : Before.PhysicsActors)
	{
		Ask.PhysicsNames.Add(Each.Name);
	}
	const bool bPersist = GetJsonBoolField(Payload, TEXT("persist"), false);

	FChanges Plan;
	Apply(Ask, Plan);
	for (const FString& Name : Ask.Named)
	{
		if (!Plan.Found.Contains(Name))
		{
			return Refuse(FString::Printf(TEXT("No actor labelled '%s' in the editor level (Blueprints are named through classPaths)."), *Name), TEXT("ACTOR_NOT_FOUND"));
		}
	}
	const FString Why = Forbidden(Plan, bPersist);
	if (!Why.IsEmpty())
	{
		return Refuse(Why + TEXT(" Nothing was changed."), TEXT("PATH_NOT_PERMITTED"));
	}
	if (bPersist && (!ConfigWritable(*GetDefault<UPhysicsSettings>()) || (Ask.bServerAuthority && !ConfigWritable(*GetDefault<AGameNetworkManager>()))))
	{
		return Refuse(TEXT("The project's config files are read-only (checked out?), so persist cannot write them. Nothing was changed."), TEXT("PERSIST_FAILED"));
	}

	FChanges Done;
	Done.bWrite = true;
	TArray<TSharedPtr<FJsonValue>> Saved, Persisted;
	FString Failed;
	const TCHAR* FailedCode = TEXT("SAVE_FAILED");
	{
		FScopedTransaction Transaction(LOCTEXT("ConfigureLagCompensation", "Configure Lag Compensation"));
		Apply(Ask, Done);
		TArray<UBlueprint*> SavedBlueprints;
		for (UBlueprint* Blueprint : Done.Blueprints)
		{
			Blueprint->Modify();
			if (!McpSafeAssetSave(Blueprint))
			{
				Failed = FString::Printf(TEXT("%s could not be saved"), *Blueprint->GetPathName());
				break;
			}
			SavedBlueprints.Add(Blueprint);
			Saved.Add(MakeShared<FJsonValueString>(Blueprint->GetPathName()));
		}
		const bool bNetwork = Ask.bServerAuthority;
		if (Failed.IsEmpty() && bPersist)
		{
			if (!GetMutableDefault<UPhysicsSettings>()->TryUpdateDefaultConfigFile() || (bNetwork && !GetMutableDefault<AGameNetworkManager>()->TryUpdateDefaultConfigFile()))
			{
				Failed = TEXT("the project's config could not be written");
				FailedCode = TEXT("PERSIST_FAILED");
			}
		}
		if (!Failed.IsEmpty())
		{
			// Every value goes back, the Blueprints saved on the way are saved again as they were, and so is the config.
			Done.PutBack();
			for (UBlueprint* Blueprint : SavedBlueprints)
			{
				McpSafeAssetSave(Blueprint);
			}
			if (bPersist)
			{
				GetMutableDefault<UPhysicsSettings>()->TryUpdateDefaultConfigFile();
				bNetwork ? (void)GetMutableDefault<AGameNetworkManager>()->TryUpdateDefaultConfigFile() : (void)0;
			}
			Transaction.Cancel();
		}
	}
	if (!Failed.IsEmpty())
	{
		return Refuse(FString::Printf(TEXT("Lag compensation not configured: %s, so every change was put back."), *Failed), FailedCode);
	}
	if (bPersist)
	{
		Persisted.Add(MakeShared<FJsonValueString>(TEXT("PhysicsSettings")));
		Ask.bServerAuthority ? (void)Persisted.Add(MakeShared<FJsonValueString>(TEXT("GameNetworkManager"))) : (void)0;
	}
	TArray<TSharedPtr<FJsonValue>> Affected;
	for (const AActor* Actor : Done.Actors)
	{
		Affected.Add(MakeShared<FJsonValueString>(Actor->GetActorLabel()));
	}
	const TSharedPtr<FJsonObject> Result = Verify(LagRead(Payload));
	Result->SetArrayField(TEXT("changed"), Done.Rows);
	Result->SetArrayField(TEXT("saved"), Saved);
	Result->SetArrayField(TEXT("changedAssets"), Saved);
	Result->SetArrayField(TEXT("affectedActors"), Affected);
	Result->SetArrayField(TEXT("persisted"), Persisted);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Lag compensation configured (%d changes; settings take on the next Play; actor and Blueprint changes are one undo step, project settings are not): %s."),
		Done.Rows.Num(), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpLagComp

#undef LOCTEXT_NAMESPACE
