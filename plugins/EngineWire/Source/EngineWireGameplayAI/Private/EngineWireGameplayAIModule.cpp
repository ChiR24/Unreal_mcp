// Copyright (c) 2025 EngineWire Contributors
//
// The GameplayAI domain pack: the actions it adds to manage_ai (with squad tactics, stealth and companions),
// manage_combat (combat feel, weapon handling, boss encounters), manage_blueprint (wanted systems, vertical slices),
// manage_level_structure (arenas) and manage_character (camera envelopes), each with the engine plugins it reaches by
// reflection (McpActionPack.h). EngineWire's StartupModule loads this module.

#include "McpActionPack.h"

#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/AI/Companion/McpCompanion.h"
#include "Domains/AI/Stealth/McpStealth.h"
#include "Domains/AI/Tactics/McpTactics.h"
#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Character/McpCharacterHandlers.h"
#include "Domains/Combat/McpCombatPrivate.h"
#include "Domains/LevelStructure/Arena/McpArena.h"
#include "Crowd/McpCrowd.h"
#include "FlowField/McpFlowFieldStore.h"
#include "Modules/ModuleManager.h"
#include "Playtest/McpPlaytest.h"
#include "RacingLine/McpRacingTrack.h"
#include "Traversal/McpTraversal.h"

namespace
{
using FSocket = TSharedPtr<FMcpBridgeWebSocket>;

// The pointer-taking handlers.
bool SquadTactics(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FSocket Socket)
{
	return McpTactics::HandleSquadTactics(&Bridge, RequestId, Payload, Socket);
}

bool Stealth(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FSocket Socket)
{
	return McpStealth::HandleStealth(&Bridge, RequestId, Payload, Socket);
}

bool Companion(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FSocket Socket)
{
	return McpCompanion::HandleCompanion(&Bridge, RequestId, Payload, Socket);
}

bool AuditArena(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FSocket Socket)
{
	return McpArena::HandleAuditArena(&Bridge, RequestId, Payload, Socket);
}

bool CameraEnvelope(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FSocket Socket)
{
	const bool bCompile = McpConsolidatedActions::GetPayloadSubAction(Payload) == TEXT("compile_camera_envelope");
	return McpCharacterHandlers::HandleCameraEnvelope(&Bridge, RequestId, Payload, Socket, bCompile);
}

// The combat and Blueprint handlers read the context their tool's dispatcher builds; each one answers its own pair.
bool Combat(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FSocket Socket)
{
	static const FString Action(TEXT("manage_combat"));
	const McpCombatHandlers::FCombatActionContext Context{Bridge, RequestId, Action, Payload, Socket,
		McpConsolidatedActions::GetPayloadSubAction(Payload), GetJsonStringField(Payload, TEXT("name")),
		GetJsonStringField(Payload, TEXT("path"), TEXT("/Game")), GetJsonStringField(Payload, TEXT("blueprintPath"))};
	return Context.HandleCombatFeel() || Context.HandleWeaponHandling() || Context.HandleBossEncounter();
}

bool Blueprint(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FSocket Socket)
{
	const McpBlueprintHandlers::FBlueprintActionContext Context =
		McpBlueprintHandlers::BuildBlueprintActionContext(Bridge, RequestId, TEXT("manage_blueprint"), Payload, Socket);
	return McpBlueprintHandlers::HandleBlueprintWantedSystem(Context) || McpBlueprintHandlers::HandleBlueprintVerticalSlice(Context);
}
} // namespace

class FEngineWireGameplayAIModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		for (FMcpActionPack* Pack : {&Ai, &CombatPack, &BlueprintPack, &LevelPack, &CharacterPack})
		{
			Pack->Register();
		}
	}

	virtual void ShutdownModule() override
	{
		McpRacingActions::StopMeasurements();
		for (FMcpActionPack* Pack : {&Ai, &CombatPack, &BlueprintPack, &LevelPack, &CharacterPack})
		{
			Pack->Unregister();
		}
	}

private:
	FMcpActionPack Ai{TEXT("manage_ai"), {
		{TEXT("verify_flow_field"), &McpFlowFieldActions::HandleVerifyFlowField, {}},
		{TEXT("generate_flow_field"), &McpFlowFieldActions::HandleGenerateFlowField, {}},
		{TEXT("verify_racing_line"), &McpRacingActions::HandleVerifyRacingLine, {}},
		{TEXT("plan_racing_line"), &McpRacingActions::HandlePlanRacingLine, {}},
		{TEXT("measure_racing_car"), &McpRacingActions::HandleMeasureRacingCar, {TEXT("ChaosVehiclesPlugin")}},
		{TEXT("verify_smart_objects"), &McpCrowd::HandleVerifySmartObjects, {TEXT("SmartObjects")}},
		{TEXT("place_smart_objects"), &McpCrowd::HandlePlaceSmartObjects, {TEXT("SmartObjects")}},
		{TEXT("verify_crowd_schedule"), &McpCrowd::HandleVerifyCrowdSchedule, {TEXT("SmartObjects")}},
		{TEXT("plan_crowd_schedule"), &McpCrowd::HandlePlanCrowdSchedule, {TEXT("SmartObjects")}},
		{TEXT("verify_traversal"), &McpTraversal::HandleVerifyTraversal, {}},
		{TEXT("build_parkour_course"), &McpTraversal::HandleBuildParkourCourse, {}},
		{TEXT("run_bot_playtest"), &McpPlaytest::HandleRunBotPlaytest, {}},
		{TEXT("verify_nne_model"), &McpPlaytest::HandleVerifyNneModel, {}},
		{TEXT("compile_squad_tactics"), &SquadTactics, {}},
		{TEXT("audit_squad_tactics"), &SquadTactics, {}},
		{TEXT("compile_stealth"), &Stealth, {}},
		{TEXT("audit_stealth"), &Stealth, {}},
		{TEXT("compile_companion"), &Companion, {}},
		{TEXT("audit_companion"), &Companion, {}},
	}};
	FMcpActionPack CombatPack{TEXT("manage_combat"), {
		{TEXT("compile_combat_feel"), &Combat, {}},
		{TEXT("audit_combat_feel"), &Combat, {}},
		{TEXT("compile_weapon_handling"), &Combat, {}},
		{TEXT("audit_weapon_handling"), &Combat, {}},
		{TEXT("compile_boss_encounter"), &Combat, {}},
		{TEXT("audit_boss_encounter"), &Combat, {}},
	}};
	FMcpActionPack BlueprintPack{TEXT("manage_blueprint"), {
		{TEXT("compile_wanted_system"), &Blueprint, {}},
		{TEXT("audit_wanted_system"), &Blueprint, {}},
		{TEXT("compile_vertical_slice"), &Blueprint, {}},
		{TEXT("audit_vertical_slice"), &Blueprint, {}},
	}};
	FMcpActionPack LevelPack{TEXT("manage_level_structure"), {
		{TEXT("audit_arena"), &AuditArena, {}},
	}};
	FMcpActionPack CharacterPack{TEXT("manage_character"), {
		{TEXT("compile_camera_envelope"), &CameraEnvelope, {}},
		{TEXT("audit_camera_envelope"), &CameraEnvelope, {}},
	}};
};

IMPLEMENT_MODULE(FEngineWireGameplayAIModule, EngineWireGameplayAI)
