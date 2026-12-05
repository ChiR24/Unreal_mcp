// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai build_parkour_course: a course of pillars designed for a character's own moves at a difficulty
// (McpTraversal::Design), placed as Parkour_<name>_<i> cubes, proven by verify_traversal along them (every hop made, none
// skippable, the last reached from the first) and stored on ParkourCourse_<name> with each proven hop's take-off,
// velocity and landing. runner (a Character Blueprint) gets the RunParkourCourse behaviour and, with spawnRunner, one
// is placed on the first pillar to run the course in Play.

#include "Traversal/McpTraversalDesign.h"

#include "Common/McpActorStore.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Engine/Blueprint.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "FlowField/McpFlowFieldNav.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Character.h"

namespace McpTraversal
{
namespace
{
const FName PillarTag(TEXT("McpParkour"));
const FName CourseTag(TEXT("McpParkourCourse"));
} // namespace

bool HandleBuildParkourCourse(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	const auto Refuse = [&](const FString& Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	if (!World || GEditor->PlayWorld)
	{
		return Refuse(World ? TEXT("PIE_ACTIVE") : TEXT("NO_WORLD"), World ? TEXT("Stop Play In Editor first: the level cannot change while it plays.") : TEXT("No editor level is open."));
	}
	FMoves Moves;
	FString Code, Error;
	if (!MovesFrom(World, Payload, Moves, Code, Error))
	{
		return Refuse(Code, Error);
	}
	// The runner first: nothing changes for a request that would be refused.
	const FString RunnerPath = GetJsonStringField(Payload, TEXT("runner"));
	UBlueprint* Runner = RunnerPath.IsEmpty() ? nullptr : LoadObject<UBlueprint>(nullptr, *RunnerPath);
	if (!RunnerPath.IsEmpty() && !(Runner && Runner->GeneratedClass && Runner->GeneratedClass->IsChildOf(ACharacter::StaticClass())))
	{
		return Refuse(TEXT("NOT_A_CHARACTER"), FString::Printf(TEXT("runner names %s, which is no Character Blueprint."), *RunnerPath));
	}
	FMark From, To;
	if (!Payload->HasField(TEXT("from")) || !Locate(World, Payload->TryGetField(TEXT("from")), From, Error))
	{
		return Refuse(TEXT("ACTOR_NOT_FOUND"), Payload->HasField(TEXT("from")) ? Error : FString(TEXT("from is required: the actor or [x, y, z] the course starts at.")));
	}
	FCourseSpec Spec;
	Spec.Start = From.At;
	Spec.bTo = Payload->HasField(TEXT("to"));
	if (Spec.bTo && !Locate(World, Payload->TryGetField(TEXT("to")), To, Error))
	{
		return Refuse(TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("to: %s"), *Error));
	}
	Spec.To = To.At;
	Spec.Difficulty = FMath::Clamp(GetJsonNumberField(Payload, TEXT("difficulty"), 0.75), 0.2, 0.95);
	Spec.SizeCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("platformCm"), FMath::Max(150.0, 4.0 * Moves.RadiusCm)), 20.0, 5000.0);
	Spec.StartHeightCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("startHeightCm"), 0.0), 0.0, 100000.0);
	Spec.Yaw = GetJsonNumberField(Payload, TEXT("yaw"), 0.0);
	Spec.Seed = static_cast<int32>(GetJsonNumberField(Payload, TEXT("seed"), 1.0));
	// With a goal and no count, enough level hops at the difficulty to get there.
	double Level = 0.0;
	LandingSeconds(Moves.JumpCmS, 0.0, Moves.GravityCmS2, Level);
	const double Stride = Spec.Difficulty * Moves.SpeedCmS * Level + Spec.SizeCm - 2.0 * (Moves.RadiusCm + 10.0);
	const double Wanted = Spec.bTo && !Payload->HasField(TEXT("hops")) ? FMath::RoundToDouble(FVector::Dist2D(From.At, To.At) / FMath::Max(Stride, 1.0)) : GetJsonNumberField(Payload, TEXT("hops"), 8.0);
	Spec.Hops = FMath::Clamp(static_cast<int32>(Wanted), 1, 64);

	// A rerun replaces this course's pillars, so they are gone before the ground under the new ones is traced.
	const FString Name = GetJsonStringField(Payload, TEXT("name"), TEXT("Course"));
	const FString Prefix = TEXT("Parkour_") + Name + TEXT("_");
	TArray<AActor*> Old;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->ActorHasTag(PillarTag) && It->GetActorLabel().StartsWith(Prefix))
		{
			Old.Add(*It);
		}
	}
	for (AActor* Each : Old)
	{
		World->EditorDestroyActor(Each, true);
	}
	TArray<FPillar> Pillars;
	if (!Design(World, Moves, Spec, Pillars, Error))
	{
		return Refuse(TEXT("NO_ROOM"), Error);
	}
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube)
	{
		return Refuse(TEXT("ASSET_NOT_FOUND"), TEXT("The engine's /Engine/BasicShapes/Cube mesh is missing."));
	}
	TArray<TSharedPtr<FJsonValue>> Route, Placed;
	for (int32 Index = 0; Index < Pillars.Num(); ++Index)
	{
		const FPillar& Pillar = Pillars[Index];
		const double Tall = FMath::Max(Pillar.Top.Z - Pillar.BottomZ + 1.0, 10.0);
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector(Pillar.Top.X, Pillar.Top.Y, Pillar.Top.Z - 0.5 * Tall), FRotator(0.0, Pillar.Yaw, 0.0));
		if (!Actor)
		{
			return Refuse(TEXT("SPAWN_FAILED"), TEXT("Could not place a pillar."));
		}
		Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
		Actor->SetActorScale3D(FVector(Spec.SizeCm / 100.0, Spec.SizeCm / 100.0, Tall / 100.0));
		Actor->SetActorLabel(Prefix + FString::FromInt(Index));
		Actor->Tags.AddUnique(PillarTag);
		Route.Add(MakeShared<FJsonValueString>(Actor->GetActorLabel()));
		Placed.Add(MakeShared<FJsonValueObject>(McpFlowFieldNav::Spot(Pillar.Top)));
	}
	// Proven along the pillars: each hop made, none skippable, the last reached from the first.
	const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>();
	for (const TCHAR* Field : {TEXT("character"), TEXT("moves"), TEXT("cellCm")})
	{
		if (Payload->HasField(Field))
		{
			Check->SetField(Field, Payload->TryGetField(Field));
		}
	}
	Check->SetArrayField(TEXT("route"), Route);
	Check->SetField(TEXT("from"), Route[0]);
	Check->SetField(TEXT("to"), Route.Last());
	Check->SetNumberField(TEXT("marginCm"), Spec.SizeCm + 200.0);
	FVerdict Verdict;
	if (!Judge(World, Check, Verdict))
	{
		return Refuse(Verdict.Code, FString::Printf(TEXT("The pillars are placed, but verify_traversal could not judge them: %s"), *Verdict.Message));
	}
	UBlueprint* CourseBlueprint = McpActorStore::ActorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), TEXT("/Game/AI/BP_ParkourCourse")), TEXT("a parkour course"), Error);
	if (!CourseBlueprint)
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Error);
	}
	const TSharedPtr<FJsonObject> CourseReport = MakeShared<FJsonObject>();
	if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, CourseBlueprint, TEXT("AI"), TEXT("ParkourCourse"), {}, CourseReport))
	{
		return true;
	}
	AActor* Course = CourseBlueprint->GeneratedClass ? McpActorStore::Place(World, CourseBlueprint->GeneratedClass, CourseTag, TEXT("ParkourCourse_") + Name) : nullptr;
	if (!Course || !WriteCourse(Course, Verdict.Route, Moves))
	{
		return Refuse(TEXT("SPAWN_FAILED"), FString::Printf(TEXT("Could not place and fill a %s in the level."), *CourseBlueprint->GetName()));
	}
	Course->SetActorLocation(Pillars[0].Top);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("course"), Course->GetActorLabel());
	Result->SetStringField(TEXT("blueprint"), CourseBlueprint->GetPathName());
	Result->SetBoolField(TEXT("saved"), UEditorAssetLibrary::SaveLoadedAsset(CourseBlueprint, false));
	Result->SetArrayField(TEXT("pillars"), Route);
	Result->SetArrayField(TEXT("tops"), Placed);
	Result->SetNumberField(TEXT("hops"), Verdict.Route.Num());
	Result->SetNumberField(TEXT("difficulty"), Spec.Difficulty);

	if (Runner)
	{
		const FString ClassPath = CourseBlueprint->GeneratedClass->GetPathName();
		const TMap<FString, TSharedPtr<FJsonValue>> Values = {
			{TEXT("CourseType"), MakeShared<FJsonValueString>(TEXT("Object:") + ClassPath)},
			{TEXT("CourseClass"), MakeShared<FJsonValueString>(ClassPath)},
		};
		const TSharedPtr<FJsonObject> RunnerReport = MakeShared<FJsonObject>();
		if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, Runner, TEXT("AI"), TEXT("RunParkourCourse"), Values, RunnerReport))
		{
			return true;
		}
		RunnerReport->SetBoolField(TEXT("saved"), UEditorAssetLibrary::SaveLoadedAsset(Runner, false));
		if (GetJsonBoolField(Payload, TEXT("spawnRunner"), true))
		{
			const FString Label = TEXT("ParkourRunner_") + Name;
			if (ACharacter* Character = Cast<ACharacter>(McpActorStore::Place(World, Runner->GeneratedClass, CourseTag, Label)))
			{
				Character->SetActorLocation(Pillars[0].Top + FVector(0.0, 0.0, Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0));
				Character->AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
				McpActorStore::SetObject(Character, TEXT("ParkourCourse"), Course);
				RunnerReport->SetStringField(TEXT("placed"), Label);
			}
		}
		Result->SetObjectField(TEXT("runner"), RunnerReport);
	}
	Result->SetStringField(TEXT("verdict"), Verdict.Result->GetStringField(TEXT("verdict")));
	Result->SetObjectField(TEXT("verify"), Verdict.Result);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d pillars, %d hops at difficulty %.2f; verify_traversal: %s"),
		*Course->GetActorLabel(), Pillars.Num(), Verdict.Route.Num(), Spec.Difficulty, *Verdict.Message), Result);
	return true;
}
} // namespace McpTraversal
