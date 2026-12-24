// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai plan_crowd_schedule: plans a crowd's day on the level's smart objects (McpCrowd::Plan, each change of period
// a bottleneck min-cost flow of agents to slots and homes) and puts it in the game: an actor labelled
// CrowdSchedule_<name> of the Blueprint at blueprintPath holds the plan, and its pure ScheduleTargetAt(Index, Seconds)
// gives agent Index the place, facing and activity for that game time. agentBlueprint (a Character) gets the
// FollowCrowdSchedule behaviour, which walks the agent there through its AI controller; with spawnAgents its agents are
// placed at their homes, each with its index. The result is proven with verify_crowd_schedule.

#include "Crowd/McpCrowd.h"

#include "Common/McpActorStore.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#include "ScopedTransaction.h"
#include "Components/CapsuleComponent.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpCrowd
{
bool HandlePlanCrowdSchedule(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	const auto Refuse = [&](const FString& Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	if (!World || McpHandlerUtils::IsPlaySessionRunning())
	{
		return Refuse(World ? TEXT("PIE_ACTIVE") : TEXT("NO_WORLD"), World ? TEXT("Stop Play In Editor first: the level cannot change while it plays.") : TEXT("No editor level is open."));
	}
	FString Error;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	FSchedule Schedule;
	if (!Payload->TryGetArrayField(TEXT("schedule"), Rows) || !ParseSchedule(*Rows, Schedule, Error))
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Rows ? Error : FString(TEXT("schedule is required: rows of {activity, from, to, agents}.")));
	}
	// The agent Blueprint: a Character, whose capsule and walk speed the plan uses.
	UBlueprint* Agent = nullptr;
	const FString AgentPath = GetJsonStringField(Payload, TEXT("agentBlueprint"));
	const FString PlanPath = GetJsonStringField(Payload, TEXT("blueprintPath"), TEXT("/Game/AI/BP_CrowdSchedule"));
	double Walk = 600.0, Radius = 0.0, HalfHeight = 0.0;
	// The caller's right to the plan's path comes first: what sits at a path outside it is neither read nor told.
	FString PlanPackage;
	if (!McpActorStore::MayCarry(PlanPath, TEXT("a crowd schedule"), PlanPackage, Error))
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Error);
	}
	// Another crowd's seat obstacle is never made a plan Blueprint: the plan's variables and graph would make it that
	// crowd's obstacle no more, and its next plan would be refused.
	if (IsSeatObstacleAt(PlanPath))
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("blueprintPath %s is a crowd's seat obstacle (an Actor Blueprint holding only its CrowdObstacle nav modifier): name another plan Blueprint. Nothing was changed."), *PlanPath));
	}
	if (!AgentPath.IsEmpty())
	{
		Agent = LoadObject<UBlueprint>(nullptr, *AgentPath);
		const ACharacter* Default = Agent && Agent->GeneratedClass ? Cast<ACharacter>(Agent->GeneratedClass->GetDefaultObject()) : nullptr;
		if (!Default)
		{
			return Refuse(TEXT("NOT_A_CHARACTER"), FString::Printf(TEXT("agentBlueprint names %s, which is no Character Blueprint."), *AgentPath));
		}
		// The agent's seat obstacle is kept beside it: a plan Blueprint there would be given the obstacle's nav modifier.
		if (PlanPackage == SeatObstaclePath(Agent->GetPathName()))
		{
			return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("blueprintPath %s is where agentBlueprint's seat obstacle is kept: name another plan Blueprint."), *PlanPath));
		}
		// An asset of the project's own where the obstacle is kept is refused here, before anything is written.
		FString ObstacleCode;
		if (!CheckSeatObstacle(Agent, ObstacleCode, Error))
		{
			return Refuse(ObstacleCode, Error);
		}
		Walk = Default->GetCharacterMovement() ? Default->GetCharacterMovement()->MaxWalkSpeed : Walk;
		Radius = Default->GetCapsuleComponent() ? Default->GetCapsuleComponent()->GetUnscaledCapsuleRadius() : 0.0;
		HalfHeight = Default->GetCapsuleComponent() ? Default->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight() : 0.0;
	}
	const TSharedPtr<FJsonObject> Options = MakeShared<FJsonObject>(*Payload);
	if (!Options->HasField(TEXT("walkSpeedCmS")))
	{
		Options->SetNumberField(TEXT("walkSpeedCmS"), Walk);
	}
	if (!Options->HasField(TEXT("agentRadiusCm")) && Radius > 0.0)
	{
		Options->SetNumberField(TEXT("agentRadiusCm"), Radius);
		Options->SetNumberField(TEXT("agentHalfHeightCm"), HalfHeight);
	}
	FSiteOptions SiteOpts;
	// The ranges verify_crowd_schedule reads them in, so the plan and its proof judge the same agent.
	SiteOpts.WalkCmS = FMath::Clamp(GetJsonNumberField(Options, TEXT("walkSpeedCmS"), 600.0), 10.0, 5000.0);
	SiteOpts.RadiusCm = FMath::Clamp(GetJsonNumberField(Options, TEXT("agentRadiusCm"), 0.0), 0.0, 500.0);
	SiteOpts.HalfHeightCm = FMath::Clamp(GetJsonNumberField(Options, TEXT("agentHalfHeightCm"), 0.0), 0.0, 500.0);
	const TArray<TSharedPtr<FJsonValue>>* Objects = nullptr;
	if (Options->TryGetArrayField(TEXT("objects"), Objects))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Objects)
		{
			SiteOpts.Objects.Add(Each->AsString());
		}
	}
	FSite Site = Survey(World, SiteOpts);
	const int32 Agents = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Options, TEXT("agents"), Schedule.MostAgents)), 0, 2000);
	if (Agents < Schedule.MostAgents)
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("agents is %d, but the schedule needs %d at once."), Agents, Schedule.MostAgents));
	}
	FVector Centre;
	const TSharedPtr<FJsonValue> Home = Options->TryGetField(TEXT("home"));
	if (!Home.IsValid() || !Point(World, Home, Centre, Error))
	{
		return Refuse(TEXT("ACTOR_NOT_FOUND"), Home.IsValid() ? FString::Printf(TEXT("home: %s"), *Error) : FString(TEXT("home is required: the actor or [x, y, z] the agents live round.")));
	}
	const TArray<FVector> Homes = HomesAround(World, Centre, Agents, FMath::Max(2.5 * Site.RadiusCm, 80.0));
	if (Homes.Num() < Agents)
	{
		return Refuse(TEXT("HOME_OFF_NAVMESH"), HomesShortWhy(Centre, Homes.Num(), Agents, FMath::Max(2.5 * Site.RadiusCm, 80.0)));
	}
	if (Site.Level.Objects.IsEmpty())
	{
		return Refuse(TEXT("NO_SMART_OBJECTS"), TEXT("The level has no Smart Object components (place_smart_objects gives actors slots)."));
	}
	const double SecondsPerHour = FMath::Clamp(GetJsonNumberField(Options, TEXT("secondsPerHour"), 60.0), 1.0, 86400.0);
	const double ArrivePercent = FMath::Clamp(GetJsonNumberField(Options, TEXT("arriveWithinPercent"), 25.0), 1.0, 100.0);
	const double StartHour = FMath::Clamp(GetJsonNumberField(Options, TEXT("startHour"), Schedule.Rows[0].From / 60.0), 0.0, 24.0);
	const FDay Day = Plan(Site, Schedule, Homes, PeriodAt(Schedule, FMath::RoundToInt(StartHour * 60.0)));

	const FString Name = GetJsonStringField(Options, TEXT("name"), TEXT("Crowd"));
	UBlueprint* PlanBlueprint = McpActorStore::ActorBlueprint(PlanPath, TEXT("a crowd schedule"), Error);
	if (!PlanBlueprint)
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Error);
	}
	// The seat obstacle before the plan is authored and placed: a failure to compile or save it leaves no plan actor in
	// the level and no plan Blueprint saved.
	// A later step of this call that fails puts the obstacle back as it was: one it made is deleted, one it resized gets
	// its earlier size again, so the agents planned before keep the obstacle they were planned with.
	FSeatObstacleBefore ObstacleBefore;
	const auto PutBack = [&ObstacleBefore](const FString& Why)
	{
		const FString Left = PutBackSeatObstacle(ObstacleBefore);
		return Left.IsEmpty() ? Why : Why + TEXT(" ") + Left;
	};
	// McpBlueprintBehaviour::AuthorRecipeFile's steps, with the obstacle put back before the refusal is sent.
	const auto Author = [&](const UBlueprint* Blueprint, const TCHAR* Name, const TMap<FString, TSharedPtr<FJsonValue>>& Values, const TSharedPtr<FJsonObject>& Report)
	{
		McpBlueprintBehaviour::FAuthorResult Authored;
		Authored.ErrorCode = TEXT("INVALID_RECIPE");
		if (const TSharedPtr<FJsonObject> Recipe = McpBlueprintBehaviour::LoadRecipe(TEXT("AI"), Name, Values, Authored.Message))
		{
			Authored = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), Recipe);
		}
		if (!Authored.bApplied)
		{
			Bridge.SendAutomationResponse(Socket, RequestId, false, PutBack(Authored.Message), Authored.Report, Authored.ErrorCode);
			return false;
		}
		Report->SetBoolField(TEXT("compiled"), GetJsonBoolField(Authored.Report, TEXT("compiled")));
		return true;
	};
	const UBlueprint* Obstacle = Agent ? SeatObstacleBlueprint(Agent, Error, &ObstacleBefore) : nullptr;
	if (Agent && !Obstacle)
	{
		return Refuse(TEXT("WRITE_FAILED"), PutBack(Error));
	}
	const TSharedPtr<FJsonObject> PlanReport = MakeShared<FJsonObject>(), AgentReport = MakeShared<FJsonObject>();
	if (!Author(PlanBlueprint, TEXT("CrowdSchedule"), {}, PlanReport))
	{
		return true;
	}
	const FString ClassPath = PlanBlueprint->GeneratedClass->GetPathName();
	if (Agent && !Author(Agent, TEXT("FollowCrowdSchedule"), {
			{TEXT("ScheduleType"), MakeShared<FJsonValueString>(TEXT("Object:") + ClassPath)},
			{TEXT("ScheduleClass"), MakeShared<FJsonValueString>(ClassPath)},
			{TEXT("ObstacleClass"), MakeShared<FJsonValueString>(Obstacle->GeneratedClass->GetPathName())},
		}, AgentReport))
	{
		return true;
	}
	PlanReport->SetBoolField(TEXT("saved"), McpSafeAssetSave(PlanBlueprint));
	AgentReport->SetBoolField(TEXT("saved"), Agent && McpSafeAssetSave(Agent));
	// One undo step for what the level gets: the plan actor, the earlier agents removed and the new ones placed. Opened once
	// both Blueprints are compiled and saved: undo would leave a Blueprint made inside it dead over its file, and take out
	// the level's earlier agents, which the compile makes anew.
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "PlanCrowdSchedule", "Plan Crowd Schedule"));
	const FString Label = TEXT("CrowdSchedule_") + Name;
	AActor* PlanActor = McpActorStore::Place(World, PlanBlueprint->GeneratedClass, PlanTag, Label);
	if (!PlanActor)
	{
		return Refuse(TEXT("SPAWN_FAILED"), FString::Printf(TEXT("Could not place a %s in the level. Its Blueprint is written%s."), *PlanBlueprint->GetName(),
			Agent ? TEXT(", and the agents'") : TEXT("")));
	}
	WritePlan(PlanActor, Site, Schedule, Day, SecondsPerHour, StartHour, ArrivePercent);

	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("plan"), PlanActor->GetActorLabel());
	Result->SetStringField(TEXT("blueprint"), PlanBlueprint->GetPathName());
	Result->SetBoolField(TEXT("compiled"), PlanReport->HasField(TEXT("compiled")) && PlanReport->GetBoolField(TEXT("compiled")));
	Result->SetBoolField(TEXT("saved"), PlanReport->GetBoolField(TEXT("saved")));
	Result->SetNumberField(TEXT("agents"), Agents);
	Result->SetNumberField(TEXT("periods"), Schedule.Periods.Num());

	int32 Spawned = 0;
	if (Agent)
	{
		AgentReport->SetStringField(TEXT("blueprint"), Agent->GetPathName());
		AgentReport->SetStringField(TEXT("navmesh"), CrowdNavmeshCutsObstacles(World));
		AgentReport->SetStringField(TEXT("obstacle"), Obstacle->GetPathName());
		Result->SetObjectField(TEXT("agent"), AgentReport);
		if (GetJsonBoolField(Options, TEXT("spawnAgents"), true))
		{
			// A rerun replaces this crowd's agents, once every new one stands.
			const FString Prefix = TEXT("Crowd_") + Name + TEXT("_");
			const TArray<AActor*> Earlier = AgentsPlaced(*World, Prefix, Result);
			TArray<AActor*> New;
			const ACharacter* Default = Cast<ACharacter>(Agent->GeneratedClass->GetDefaultObject());
			const double Lift = Default && Default->GetCapsuleComponent() ? Default->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0 : 90.0;
			for (int32 A = 0; A < Homes.Num(); ++A)
			{
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				AActor* Placed = World->SpawnActor<AActor>(Agent->GeneratedClass, FTransform(Homes[A] + FVector(0.0, 0.0, Lift)), Params);
				if (!Placed)
				{
					break;
				}
				New.Add(Placed);
				Placed->SetActorLabel(Prefix + FString::FromInt(A));
				Placed->Tags.AddUnique(AgentTag);
				McpActorStore::SetNumber(Placed, TEXT("CrowdIndex"), A);
				McpActorStore::SetObject(Placed, TEXT("CrowdSchedule"), PlanActor);
				if (ACharacter* Character = Cast<ACharacter>(Placed))
				{
					Character->AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
					// Agents meeting on the way step round each other rather than push.
					if (UCharacterMovementComponent* Movement = Character->GetCharacterMovement())
					{
						Movement->bUseRVOAvoidance = true;
					}
				}
			}
			Spawned = New.Num();
			const bool bAll = Spawned == Homes.Num();
			for (AActor* Each : bAll ? Earlier : New)
			{
				World->EditorDestroyActor(Each, true);
			}
			if (!bAll)
			{
				return Refuse(TEXT("SPAWN_FAILED"), FString::Printf(TEXT("Only %d of %d agents could be placed, so they were removed again and the crowd's %d earlier agents stay. %s is in the level."), Spawned, Homes.Num(), Earlier.Num(), *Label));
			}
		}
	}
	Result->SetNumberField(TEXT("spawned"), Spawned);

	const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>(*Options);
	Check->RemoveField(TEXT("schedule"));
	Check->SetStringField(TEXT("plan"), Label);
	FJudged Judged;
	if (!Judge(World, Check, Judged))
	{
		return Refuse(Judged.ErrorCode, FString::Printf(TEXT("The plan is placed, but verify_crowd_schedule could not judge it: %s"), *Judged.Message));
	}
	if (!Agent)
	{
		// No agents were asked for, so who follows the plan is the game's to decide: unstaffed is not this call's finding.
		TArray<TSharedPtr<FJsonValue>> Kept;
		for (const TSharedPtr<FJsonValue>& Problem : Judged.Result->GetArrayField(TEXT("problems")))
		{
			if (Problem->AsObject()->GetStringField(TEXT("check")) != TEXT("unstaffed"))
			{
				Kept.Add(Problem);
			}
		}
		Judged.Result->SetArrayField(TEXT("problems"), Kept);
		Judged.Result->SetStringField(TEXT("verdict"), Kept.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	}
	Result->SetStringField(TEXT("verdict"), Judged.Result->GetStringField(TEXT("verdict")));
	Result->SetObjectField(TEXT("verify"), Judged.Result);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d agents over %d periods, %d placed; verify_crowd_schedule: %s"),
		*Label, Agents, Schedule.Periods.Num(), Spawned, *Judged.Message), Result);
	return true;
}
} // namespace McpCrowd
