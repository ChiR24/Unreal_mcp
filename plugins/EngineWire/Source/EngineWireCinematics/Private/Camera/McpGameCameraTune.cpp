// Copyright (c) 2025 EngineWire Contributors
//
// manage_character tune_gameplay_camera: the player's spring arm is tuned against verify_gameplay_camera's own probe.
// The probe's score (problems weighted, hidden samples, unseen targets, and how far the player's size in frame is from
// the size asked for) is minimised by coordinate descent: each round tries every change (camera collision on, the arm
// length that puts the player at the size asked for, a longer and a shorter arm, the arm raised, position lag on, off
// and tighter, rotation lag on and off) on the live arm, probes again from the same place, and keeps the best change if
// it lowers the score. What was kept is written to the arm's template in the pawn's Blueprint, the object every new arm
// is made from, and the Blueprint is saved, so the next Play starts with it. Nothing is compiled: compiling in Play
// would replace the live pawn and leave the player without one, and a template's values need no compile.

#include "Camera/McpGameCamera.h"

#include "Camera/PlayerCameraManager.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Safety/McpSafeOperations.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "McpGameCamera"

namespace McpGameCamera
{
namespace
{
struct FArm
{
	float Length = 300.f;
	FVector Socket = FVector::ZeroVector;
	bool bCollision = true;
	float Probe = 12.f;
	bool bLag = false;
	float LagSpeed = 10.f;
	bool bRotationLag = false;
	float RotationLagSpeed = 10.f;

	static FArm From(const USpringArmComponent& Arm)
	{
		return {Arm.TargetArmLength, Arm.SocketOffset, Arm.bDoCollisionTest != 0, Arm.ProbeSize, Arm.bEnableCameraLag != 0, Arm.CameraLagSpeed, Arm.bEnableCameraRotationLag != 0, Arm.CameraRotationLagSpeed};
	}
	void To(USpringArmComponent& Arm) const
	{
		Arm.TargetArmLength = Length;
		Arm.SocketOffset = Socket;
		Arm.bDoCollisionTest = bCollision;
		Arm.ProbeSize = Probe;
		Arm.ProbeChannel = ECC_Camera;
		Arm.bEnableCameraLag = bLag;
		Arm.CameraLagSpeed = LagSpeed;
		Arm.bEnableCameraRotationLag = bRotationLag;
		Arm.CameraRotationLagSpeed = RotationLagSpeed;
	}
};

struct FCandidate
{
	FString Name;
	FArm Arm;
};

TArray<FCandidate> Candidates(const FArm& Now, const TSharedPtr<FJsonObject>& Measured, double WantHeight)
{
	TArray<FCandidate> Out;
	const auto Add = [&Out, &Now](const TCHAR* Name, TFunctionRef<void(FArm&)> Change)
	{
		FArm Arm = Now;
		Change(Arm);
		Out.Add({Name, Arm});
	};
	if (!Now.bCollision)
	{
		Add(TEXT("camera collision on"), [](FArm& Arm) { Arm.bCollision = true; Arm.Probe = FMath::Max(Arm.Probe, 12.f); });
	}
	// The player's height in frame falls off as one over the distance, so the distance that gives the size asked for
	// is the measured one times measured size over wanted size; the arm takes the difference.
	const double Height = Measured->GetNumberField(TEXT("playerScreenHeight"));
	const double Distance = Measured->GetNumberField(TEXT("distanceCm"));
	if (Height > 0.0 && FMath::Abs(Height / WantHeight - 1.0) > 0.05)
	{
		const float Fit = FMath::Clamp(static_cast<float>(Now.Length + Distance * (Height / WantHeight - 1.0)), 50.f, 3000.f);
		Add(TEXT("arm fitted to the player's size"), [Fit](FArm& Arm) { Arm.Length = Fit; });
	}
	Add(TEXT("arm longer"), [](FArm& Arm) { Arm.Length = FMath::Min(Arm.Length * 1.25f, 3000.f); });
	Add(TEXT("arm shorter"), [](FArm& Arm) { Arm.Length = FMath::Max(Arm.Length * 0.8f, 50.f); });
	Add(TEXT("arm raised"), [](FArm& Arm) { Arm.Socket.Z += 40.f; });
	Add(Now.bLag ? TEXT("position lag off") : TEXT("position lag on"), [](FArm& Arm) { Arm.bLag = !Arm.bLag; });
	if (Now.bLag)
	{
		Add(TEXT("position lag tighter"), [](FArm& Arm) { Arm.LagSpeed = FMath::Min(Arm.LagSpeed * 2.f, 100.f); });
	}
	Add(Now.bRotationLag ? TEXT("rotation lag off") : TEXT("rotation lag on"), [](FArm& Arm) { Arm.bRotationLag = !Arm.bRotationLag; });
	return Out;
}

double ScoreAt(const TSharedPtr<FJsonObject>& Measured, double WantHeight)
{
	const double Height = FMath::Max(Measured->GetNumberField(TEXT("playerScreenHeight")), 1.0e-3);
	return Score(Measured) + 20.0 * FMath::Abs(FMath::Loge(Height / WantHeight));
}

// The arm's template in the pawn's own Blueprint, so a parent Blueprint shared with other pawns is never changed: its own
// construction script node, or else its override of the ancestor's node (made, in the open undo step, when it has none).
// Null when the pawn is no Blueprint or no Blueprint adds the arm (a native component).
USpringArmComponent* Template(UClass* PawnClass, FName ArmName, UBlueprint*& OutBlueprint)
{
	UBlueprint* Own = PawnClass ? Cast<UBlueprint>(PawnClass->ClassGeneratedBy) : nullptr;
	for (UClass* Class = PawnClass; Class && Own; Class = Class->GetSuperClass())
	{
		UBlueprint* Blueprint = Cast<UBlueprint>(Class->ClassGeneratedBy);
		for (USCS_Node* Node : Blueprint && Blueprint->SimpleConstructionScript ? Blueprint->SimpleConstructionScript->GetAllNodes() : TArray<USCS_Node*>())
		{
			if (!Node || Node->GetVariableName() != ArmName || !Cast<USpringArmComponent>(Node->ComponentTemplate))
			{
				continue;
			}
			OutBlueprint = Own;
			if (Blueprint == Own)
			{
				return Cast<USpringArmComponent>(Node->ComponentTemplate);
			}
			Own->Modify();
			UInheritableComponentHandler* Overrides = Own->GetInheritableComponentHandler(true);
			if (!Overrides)
			{
				return nullptr;
			}
			Overrides->Modify();
			USpringArmComponent* Stored = Cast<USpringArmComponent>(Overrides->CreateOverridenComponentTemplate(FComponentKey(Node)));
			// The generated class takes a new override when it is next compiled (Play compiles a changed Blueprint).
			FBlueprintEditorUtils::MarkBlueprintAsModified(Own);
			return Stored;
		}
	}
	return nullptr;
}

TSharedPtr<FJsonObject> ArmJson(const FArm& Arm)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("targetArmLength"), FMath::RoundToDouble(Arm.Length * 10.0) / 10.0);
	Out->SetArrayField(TEXT("socketOffset"), {MakeShared<FJsonValueNumber>(Arm.Socket.X), MakeShared<FJsonValueNumber>(Arm.Socket.Y), MakeShared<FJsonValueNumber>(Arm.Socket.Z)});
	Out->SetBoolField(TEXT("collisionTest"), Arm.bCollision);
	Out->SetNumberField(TEXT("probeSize"), Arm.Probe);
	Out->SetBoolField(TEXT("cameraLag"), Arm.bLag);
	Out->SetNumberField(TEXT("cameraLagSpeed"), Arm.LagSpeed);
	Out->SetBoolField(TEXT("rotationLag"), Arm.bRotationLag);
	Out->SetNumberField(TEXT("rotationLagSpeed"), Arm.RotationLagSpeed);
	return Out;
}
} // namespace

bool HandleTuneGameplayCamera(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
	APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
	APawn* Pawn = Player ? Player->GetPawn() : nullptr;
	if (!Pawn)
	{
		Bridge.SendAutomationError(Socket, RequestId, Player ? TEXT("The player controls no pawn.") : TEXT("The camera is tuned in a running Play session: start one (control_editor play) first."),
			Player ? TEXT("NO_PLAYER_PAWN") : TEXT("NOT_PLAYING"));
		return true;
	}
	USpringArmComponent* Arm = Pawn->FindComponentByClass<USpringArmComponent>();
	if (!Arm)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has no spring arm: tuning moves a spring arm (verify_gameplay_camera still measures any camera)."), *Pawn->GetActorLabel()),
			TEXT("NOT_TUNABLE"));
		return true;
	}
	// A kept arm is written to the pawn's own Blueprint: a restricted caller is refused before anything is tried.
	const UObject* Owner = Pawn->GetClass()->ClassGeneratedBy;
	if (GetJsonBoolField(Payload, TEXT("apply"), true) && Owner && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Owner))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is outside this caller's paths (give apply false to tune only this Play)."), *Owner->GetPathName()),
			TEXT("PATH_NOT_PERMITTED"));
		return true;
	}
	const FString PawnName = Pawn->GetActorLabel();
	TArray<AActor*> Targets;
	const TArray<FString> Names = McpGetStringListField(Payload, TEXT("targets"), TEXT("target"));
	for (const FString& Name : Names)
	{
		AActor* Target = FindActorByNameInWorldForMcp(World, Name, false);
		if (!Target)
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' in the play world."), *Name), TEXT("NOT_FOUND"));
			return true;
		}
		Targets.Add(Target);
	}
	const FLimits Limits = ReadLimits(Payload);
	const double StepHz = GetJsonNumberField(Payload, TEXT("stepHz"), 60.0);
	FString Error;
	const auto Run = [&]() -> TSharedPtr<FJsonObject>
	{
		TArray<FSample> Samples;
		return Probe(*World, *Player, Targets, StepHz, Samples, Error) ? Measure(Samples, Names, Limits) : nullptr;
	};
	const FArm Original = FArm::From(*Arm);
	TSharedPtr<FJsonObject> Before = Run();
	if (!Before)
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("NO_PLAYER_PAWN"));
		return true;
	}
	FArm Best = Original;
	TSharedPtr<FJsonObject> BestMeasured = Before;
	double BestScore = ScoreAt(Before, Limits.PlayerScreenHeight);
	TArray<TSharedPtr<FJsonValue>> Kept;
	const int32 Rounds = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("rounds"), 3.0)), 1, 8);
	for (int32 Round = 0; Round < Rounds; ++Round)
	{
		FCandidate Winner;
		TSharedPtr<FJsonObject> WinnerMeasured;
		double WinnerScore = BestScore;
		for (const FCandidate& Candidate : Candidates(Best, BestMeasured, Limits.PlayerScreenHeight))
		{
			Candidate.Arm.To(*Arm);
			const TSharedPtr<FJsonObject> Measured = Run();
			const double Scored = Measured ? ScoreAt(Measured, Limits.PlayerScreenHeight) : TNumericLimits<double>::Max();
			if (Scored < WinnerScore - 1.0e-6)
			{
				Winner = Candidate;
				WinnerMeasured = Measured;
				WinnerScore = Scored;
			}
		}
		if (!WinnerMeasured)
		{
			break;  // no change lowers the score: a local minimum
		}
		Best = Winner.Arm;
		BestMeasured = WinnerMeasured;
		BestScore = WinnerScore;
		Kept.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s (score %.1f)"), *Winner.Name, WinnerScore)));
	}
	Best.To(*Arm);

	// The kept arm goes into the Blueprint, so the next Play starts with it.
	// One undo step: the override made in the pawn's Blueprint, if any, and the arm's values.
	UBlueprint* Blueprint = nullptr;
	USpringArmComponent* Stored = nullptr;
	bool bSaved = false;
	if (GetJsonBoolField(Payload, TEXT("apply"), true) && !Kept.IsEmpty())
	{
		const FScopedTransaction Transaction(LOCTEXT("TuneGameplayCamera", "Tune Gameplay Camera"));
		Stored = Template(Pawn->GetClass(), Arm->GetFName(), Blueprint);
		if (Stored)
		{
			Stored->Modify();
			Best.To(*Stored);
			Stored->PostEditChange();
		}
	}
	if (Stored)
	{
		bSaved = McpSafeAssetSave(Blueprint); // the checked sink: never engine content, inside a restricted caller's paths
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), BestMeasured->GetStringField(TEXT("verdict")));
	Result->SetNumberField(TEXT("scoreBefore"), FMath::RoundToDouble(ScoreAt(Before, Limits.PlayerScreenHeight) * 10.0) / 10.0);
	Result->SetNumberField(TEXT("scoreAfter"), FMath::RoundToDouble(BestScore * 10.0) / 10.0);
	Result->SetArrayField(TEXT("kept"), Kept);
	Result->SetObjectField(TEXT("armBefore"), ArmJson(Original));
	Result->SetObjectField(TEXT("armAfter"), ArmJson(Best));
	Result->SetObjectField(TEXT("before"), Before);
	Result->SetObjectField(TEXT("after"), BestMeasured);
	Result->SetStringField(TEXT("pawn"), PawnName);
	Result->SetStringField(TEXT("blueprint"), Blueprint ? Blueprint->GetPathName() : FString());
	Result->SetBoolField(TEXT("saved"), bSaved);
	if (!bSaved)
	{
		// Why nothing was written: a native arm has no Blueprint template to hold the values, a Blueprint one was refused.
		Result->SetStringField(TEXT("notSavedBecause"), !Stored
			? TEXT("The spring arm is made in C++, with no Blueprint template to write into: set armAfter's values in its constructor.")
			: TEXT("The Blueprint could not be saved (engine content, or outside this caller's paths): the values stand in memory only."));
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Tuned %s's camera: score %.1f to %.1f in %d changes; %s%s."), *PawnName,
		Result->GetNumberField(TEXT("scoreBefore")), Result->GetNumberField(TEXT("scoreAfter")), Kept.Num(), *Result->GetStringField(TEXT("verdict")),
		Stored ? *FString::Printf(TEXT(", written to %s"), *Blueprint->GetName()) : TEXT("")), Result);
	return true;
}
} // namespace McpGameCamera

#undef LOCTEXT_NAMESPACE
