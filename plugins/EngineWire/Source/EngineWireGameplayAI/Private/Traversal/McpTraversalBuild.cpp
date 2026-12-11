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
#include "Safety/McpSafeOperations.h"
#include "Engine/Blueprint.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "FlowField/McpFlowFieldNav.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpOwnTransaction.h"
#include "GameFramework/Character.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpTraversal
{
namespace
{
const FName PillarTag(TEXT("McpParkour"));
const FName CourseTag(TEXT("McpParkourCourse"));

// A pillar of this course: Prefix and its index, so course "A" never takes "A_2"'s pillars (Parkour_A_2_0).
bool OwnPillar(const AActor& Actor, const FString& Prefix)
{
	const FString Label = Actor.GetActorLabel();
	return Actor.ActorHasTag(PillarTag) && Label.StartsWith(Prefix) && Label.Len() > Prefix.Len() && Label.RightChop(Prefix.Len()).IsNumeric()
		&& !Label.RightChop(Prefix.Len()).Contains(TEXT("."));
}
} // namespace

bool HandleBuildParkourCourse(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	// Once the old course goes, every change is one undo step, taken back when the build is refused after it.
	TUniquePtr<FMcpOwnTransaction> Transaction;
	const auto Undone = [&]() { return Transaction && Transaction->Undo(); };
	// Report, when given, rides on the refusal (a failed proof carries verify_traversal's problems and where they are).
	const auto Refuse = [&](const FString& Code, const FString& Message, const TSharedPtr<FJsonObject>& Report = nullptr)
	{
		const bool bWrote = Transaction.IsValid();
		const bool bUndone = Undone();
		const FString Text = Message + (!bWrote ? TEXT("") : bUndone ? TEXT(" The level was put back as it was.") : TEXT(" The changes could not be undone: use Undo in the editor."));
		Report ? Bridge.SendAutomationResponse(Socket, RequestId, false, Text, Report, Code) : Bridge.SendAutomationError(Socket, RequestId, Text, Code);
		return true;
	};
	if (!World || McpHandlerUtils::IsPlaySessionRunning())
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
	if (Runner && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Runner))
	{
		return Refuse(TEXT("PATH_NOT_PERMITTED"), FString::Printf(TEXT("%s is outside this caller's paths. Nothing was changed."), *RunnerPath));
	}
	if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(World->GetCurrentLevel()))
	{
		return Refuse(TEXT("PATH_NOT_PERMITTED"), TEXT("The current level is outside this caller's paths. Nothing was changed."));
	}
	FMark From, To;
	if (!Payload->HasField(TEXT("from")))
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("from is required: the actor or [x, y, z] the course starts at."));
	}
	if (!Locate(World, Payload->TryGetField(TEXT("from")), From, Error))
	{
		return Refuse(TEXT("ACTOR_NOT_FOUND"), Error);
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
		if (OwnPillar(**It, Prefix))
		{
			if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
			{
				return Refuse(TEXT("PATH_NOT_PERMITTED"), FString::Printf(TEXT("Pillar %s of this course is in a level outside this caller's paths. Nothing was changed."), *It->GetActorLabel()));
			}
			Old.Add(*It);
		}
	}
	// The step opens with the first change: a design refused with no old course to clear changed nothing, and said the
	// changes could not be undone.
	const FText Title = FText::FromString(TEXT("Build Parkour Course ") + Name);
	if (!Old.IsEmpty())
	{
		Transaction = MakeUnique<FMcpOwnTransaction>(Title);
	}
	for (AActor* Each : Old)
	{
		World->EditorDestroyActor(Each, true);
	}
	TArray<FPillar> Pillars;
	if (!Design(World, Moves, Spec, Pillars, Error))
	{
		return Refuse(TEXT("NO_ROOM"), Error + (Old.IsEmpty() ? TEXT(" Nothing was changed.") : TEXT("")));
	}
	if (!Transaction)
	{
		Transaction = MakeUnique<FMcpOwnTransaction>(Title);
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
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transactional;
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector(Pillar.Top.X, Pillar.Top.Y, Pillar.Top.Z - 0.5 * Tall), FRotator(0.0, Pillar.Yaw, 0.0), Params);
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
		return Refuse(Verdict.Code, FString::Printf(TEXT("The pillars were placed, but verify_traversal could not judge them: %s"), *Verdict.Message));
	}
	// A course is stored only proven: a hop not made or one that can be skipped is no course of this difficulty.
	if (Verdict.Result->GetStringField(TEXT("verdict")) != TEXT("ok"))
	{
		FString Found;
		for (const TSharedPtr<FJsonValue>& Row : Verdict.Result->GetArrayField(TEXT("problems")))
		{
			Found += FString::Printf(TEXT(" %s (%d)"), *Row->AsObject()->GetStringField(TEXT("text")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
		}
		const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
		Report->SetObjectField(TEXT("verify"), Verdict.Result);
		return Refuse(TEXT("COURSE_NOT_PROVEN"), FString::Printf(TEXT("The designed pillars failed verify_traversal: %s%s Try another seed, difficulty or platformCm."), *Verdict.Message, *Found), Report);
	}
	UBlueprint* CourseBlueprint = McpActorStore::ActorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), TEXT("/Game/AI/BP_ParkourCourse")), TEXT("a parkour course"), Error);
	if (!CourseBlueprint)
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Error);
	}
	const TSharedPtr<FJsonObject> CourseReport = MakeShared<FJsonObject>();
	if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, CourseBlueprint, TEXT("AI"), TEXT("ParkourCourse"), {}, CourseReport))
	{
		return Undone(), true; // the recipe answered, and put the Blueprint back itself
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
	Result->SetArrayField(TEXT("pillars"), Route);
	Result->SetArrayField(TEXT("tops"), Placed);
	Result->SetNumberField(TEXT("hops"), Verdict.Route.Num());
	Result->SetNumberField(TEXT("difficulty"), Spec.Difficulty);
	// The pillars only lean toward to (the hop count is a straight-line estimate): say how far the last one ends from it.
	const double Short = Spec.bTo ? FVector::Dist2D(Pillars.Last().Top, Spec.To) : 0.0;
	if (Spec.bTo)
	{
		Result->SetNumberField(TEXT("endsFromToCm"), FMath::RoundToDouble(Short));
	}
	const FString Ends = Spec.bTo && Short > Stride ? FString::Printf(TEXT(" It ends %.0f m short of to: add hops."), Short / 100.0) : FString();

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
			return Undone(), true;
		}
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
	Transaction->Keep();
	// Saved only now: an undo after a refused runner step takes back memory, never a saved file.
	Result->SetBoolField(TEXT("saved"), McpSafeAssetSave(CourseBlueprint));
	if (Runner)
	{
		Result->GetObjectField(TEXT("runner"))->SetBoolField(TEXT("saved"), McpSafeAssetSave(Runner));
	}
	Result->SetStringField(TEXT("verdict"), Verdict.Result->GetStringField(TEXT("verdict")));
	Result->SetObjectField(TEXT("verify"), Verdict.Result);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d pillars, %d hops at difficulty %.2f; verify_traversal: %s%s"),
		*Course->GetActorLabel(), Pillars.Num(), Verdict.Route.Num(), Spec.Difficulty, *Verdict.Message, *Ends), Result);
	return true;
}
} // namespace McpTraversal
