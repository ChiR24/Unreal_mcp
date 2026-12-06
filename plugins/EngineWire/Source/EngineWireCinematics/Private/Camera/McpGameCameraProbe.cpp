// Copyright (c) 2025 EngineWire Contributors
//
// manage_character verify_gameplay_camera: the probe. The player's pawn is put back where it stood, the world is
// stepped a second so a lagging camera settles, and then the pawn walks forward, turns round while walking, strafes,
// backs up and looks up and down, a step at a time, while the player camera manager's view is sampled each step. The
// pawn and its control rotation are put back afterwards, so the session goes on as it was.

#include "Camera/McpGameCamera.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Camera/PlayerCameraManager.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"

namespace McpGameCamera
{
namespace
{
struct FMove
{
	double Seconds;
	double Forward;
	double Right;
	double YawDegS;
	double PitchDegS;
};

// The probe: what a player does in the first seconds with a new camera.
constexpr FMove Moves[] = {
	{0.5, 0.0, 0.0, 0.0, 0.0},     // stand
	{1.5, 1.0, 0.0, 0.0, 0.0},     // walk forward
	{1.0, 1.0, 0.0, 180.0, 0.0},   // turn round while walking
	{1.0, 0.0, 1.0, 0.0, 0.0},     // strafe right
	{1.0, -1.0, 0.0, 0.0, 0.0},    // back up
	{0.5, 0.0, 0.0, 0.0, 60.0},    // look up
	{0.5, 0.0, 0.0, 0.0, -120.0},  // look down
	{0.5, 0.0, 0.0, 0.0, 60.0},    // level again
	{0.5, 0.0, 0.0, 0.0, 0.0},     // stand
};

// One step of the world. The frame counter moves on as a real frame's would: tick functions run once a frame.
void StepWorld(UWorld& World, double Seconds)
{
	World.Tick(LEVELTICK_All, Seconds);
	++GFrameCounter;
}

bool Blocked(UWorld& World, const FVector& From, const FVector& To, const FCollisionQueryParams& Params)
{
	return World.LineTraceTestByChannel(From, To, ECC_Visibility, Params);
}
} // namespace

bool Probe(UWorld& World, APlayerController& Player, const TArray<AActor*>& Targets, double StepHz, TArray<FSample>& OutSamples, FString& OutError)
{
	// The world is stepped below: the pawn, the camera manager or a target can be destroyed (killed, fell out of the
	// world, respawned) on any step, so each is held weakly and checked after every step.
	const TWeakObjectPtr<APawn> PawnRef = Player.GetPawn();
	const TWeakObjectPtr<APlayerCameraManager> ManagerRef = Player.PlayerCameraManager;
	TArray<TWeakObjectPtr<AActor>> TargetRefs;
	for (AActor* Target : Targets)
	{
		TargetRefs.Add(Target);
	}
	APawn* Pawn = PawnRef.Get();
	if (!Pawn || !ManagerRef.IsValid())
	{
		OutError = TEXT("The player controls no pawn, so there is no gameplay camera to probe.");
		return false;
	}
	const double Step = 1.0 / FMath::Clamp(StepHz, 10.0, 240.0);
	const FTransform Start = Pawn->GetActorTransform();
	const FRotator StartControl = Player.GetControlRotation();
	const auto Gone = [&]()
	{
		if (PawnRef.Get() == Pawn && ManagerRef.IsValid() && Player.GetPawn() == Pawn)
		{
			return false;
		}
		OutError = TEXT("The player's pawn or camera was destroyed or replaced while the camera was probed (did it die or fall out of the world?).");
		return true;
	};
	const auto Reset = [&]()
	{
		Pawn->SetActorTransform(Start, false, nullptr, ETeleportType::ResetPhysics);
		Player.SetControlRotation(StartControl);
		if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
		{
			Movement->StopMovementImmediately();
		}
	};
	Reset();
	for (int32 Settle = 0; Settle < FMath::RoundToInt(1.0 / Step); ++Settle)
	{
		StepWorld(World, Step);
		if (Gone())
		{
			return false;
		}
	}
	FCollisionQueryParams Sight(SCENE_QUERY_STAT(McpGameCameraSight), true, Pawn);
	OutSamples.Reset();
	double Time = 0.0;
	for (const FMove& Move : Moves)
	{
		for (int32 Each = 0; Each < FMath::RoundToInt(Move.Seconds / Step); ++Each)
		{
			FRotator Control = Player.GetControlRotation();
			Control.Yaw += Move.YawDegS * Step;
			Control.Pitch = FMath::ClampAngle(Control.Pitch + Move.PitchDegS * Step, -89.0, 89.0);
			Player.SetControlRotation(Control);
			const FRotator Heading(0.0, Control.Yaw, 0.0);
			if (Move.Forward != 0.0 || Move.Right != 0.0)
			{
				Pawn->AddMovementInput(Heading.Vector() * Move.Forward + FRotationMatrix(Heading).GetUnitAxis(EAxis::Y) * Move.Right, 1.0f);
			}
			StepWorld(World, Step);
			Time += Step;
			if (Gone())
			{
				return false;
			}
			const APlayerCameraManager* Manager = ManagerRef.Get();

#if MCP_HAS_CAMERA_CACHE_VIEW
			const FMinimalViewInfo& View = Manager->GetCameraCacheView();
#else
			const FMinimalViewInfo& View = Manager->GetCameraCachePOV();
#endif
			FSample& Sample = OutSamples.AddDefaulted_GetRef();
			Sample.Time = Time;
			Sample.Camera = View.Location;
			Sample.Rotation = View.Rotation;
			Sample.Fov = View.FOV;
			Sample.Aspect = View.AspectRatio > 0.f ? View.AspectRatio : 16.f / 9.f;
			const FBox Box = Pawn->GetComponentsBoundingBox(false, true);
			Sample.Pawn = Box.GetCenter();
			Sample.PawnHeight = Box.GetSize().Z;
			const FVector Up(0.0, 0.0, Box.GetExtent().Z * 0.8);
			Sample.bPawnHidden = Blocked(World, Sample.Camera, Sample.Pawn, Sight) && Blocked(World, Sample.Camera, Sample.Pawn + Up, Sight)
				&& Blocked(World, Sample.Camera, Sample.Pawn - Up, Sight);
			Sample.bClipped = World.OverlapBlockingTestByChannel(Sample.Camera, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(GNearClippingPlane), Sight);
			for (const TWeakObjectPtr<AActor>& TargetRef : TargetRefs)
			{
				AActor* Target = TargetRef.Get();
				const FVector Centre = Target ? Target->GetComponentsBoundingBox(false, true).GetCenter() : FVector::ZeroVector;
				bool bInFront = false;
				const FVector2D Screen = Project(Sample, Centre, bInFront);
				FCollisionQueryParams Line(SCENE_QUERY_STAT(McpGameCameraTarget), true, Pawn);
				Line.AddIgnoredActor(Target);
				FHitResult Hit;
				const bool bOnScreen = Target && bInFront && FMath::Abs(Screen.X) <= 1.0 && FMath::Abs(Screen.Y) <= 1.0;
				const bool bHidden = bOnScreen && World.LineTraceSingleByChannel(Hit, Sample.Camera, Centre, ECC_Visibility, Line);
				Sample.Targets.Add(!bOnScreen ? ESeen::OffScreen : bHidden ? ESeen::Hidden : ESeen::Seen);
				Sample.Blockers.Add(bHidden && Hit.GetActor() ? Hit.GetActor()->GetActorLabel() : FString());
			}
		}
	}
	Reset();
	StepWorld(World, Step);
	return !Gone();
}

FLimits ReadLimits(const TSharedPtr<FJsonObject>& Payload)
{
	FLimits Limits;
	Limits.PlayerScreenHeight = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playerScreenHeight"), Limits.PlayerScreenHeight), 0.02, 1.0);
	Limits.JitterCm = FMath::Max(GetJsonNumberField(Payload, TEXT("jitterCm"), Limits.JitterCm), 0.01);
	Limits.MaxTurnDegS = FMath::Max(GetJsonNumberField(Payload, TEXT("maxTurnDegS"), Limits.MaxTurnDegS), 1.0);
	return Limits;
}

bool HandleVerifyGameplayCamera(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
	APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
	if (!Player)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The camera is probed in a running Play session: start one (control_editor play) first."), TEXT("NOT_PLAYING"));
		return true;
	}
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
	TArray<FSample> Samples;
	FString Error;
	if (!Probe(*World, *Player, Targets, GetJsonNumberField(Payload, TEXT("stepHz"), 60.0), Samples, Error))
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("NO_PLAYER_PAWN"));
		return true;
	}
	// The probe ticks the play world: the pawn or the camera manager can be gone (or the player unpossessed) by now.
	const APawn* Pawn = IsValid(Player) ? Player->GetPawn() : nullptr;
	const FString PawnLabel = IsValid(Pawn) ? Pawn->GetActorLabel() : FString(TEXT("(no pawn after the probe)"));
	const TSharedPtr<FJsonObject> Result = Measure(Samples, Names, ReadLimits(Payload));
	Result->SetStringField(TEXT("pawn"), PawnLabel);
	Result->SetStringField(TEXT("cameraManager"), IsValid(Player) && IsValid(Player->PlayerCameraManager) ? Player->PlayerCameraManager->GetClass()->GetName() : FString());
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Probed the camera on %s for %.1f s: %s."), *PawnLabel,
		Result->GetNumberField(TEXT("seconds")), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpGameCamera
