// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_photo_mode: the probe, across frames. It pauses the running Play session through the game
// mode (unless the game is paused already), lets the pause settle, watches every movable actor and the world clock for
// a while, sweeps the free camera's envelope from the player's view, lifts the pause it made and answers.

#include "PhotoMode/McpPhotoMode.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Brush.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Info.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpPhotoMode
{
namespace
{
UWorld* PlayWorld() { return McpHandlerUtils::GetPlayWorld(); }

bool Watchable(const AActor& Actor)
{
	const USceneComponent* Root = Actor.GetRootComponent();
	return Root && Root->Mobility == EComponentMobility::Movable && !Actor.IsA<AInfo>() && !Actor.IsA<AController>() && !Actor.IsA<APlayerCameraManager>()
		&& !Actor.IsA<AHUD>() && !Actor.IsA<ABrush>();
}

FString WhyMoves(const AActor& Actor)
{
	if (Actor.PrimaryActorTick.bTickEvenWhenPaused)
	{
		return TEXT("it ticks when paused");
	}
	for (const UActorComponent* Component : Actor.GetComponents())
	{
		if (Component && Component->PrimaryComponentTick.bTickEvenWhenPaused && Component->IsComponentTickEnabled())
		{
			return FString::Printf(TEXT("its %s ticks when paused"), *Component->GetName());
		}
	}
	const UPrimitiveComponent* Body = Cast<UPrimitiveComponent>(Actor.GetRootComponent());
	return Body && Body->IsSimulatingPhysics() ? TEXT("it simulates physics") : TEXT("something moves it while paused");
}

class FPhotoProbe : public TSharedFromThis<FPhotoProbe>
{
public:
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	double Seconds = 1.0;
	int32 DirectionCount = 64;
	FLimits Limits;
	FEnvelope Envelope;
	bool bWePaused = false;
	// The Play world judged for the caller at the start. The ticker runs with no caller, so PlayWorld() judges nothing
	// there: a world that replaced it (Play stopped and started again, perhaps another team's) is neither read nor unpaused.
	TWeakObjectPtr<UWorld> Pinned;

	void Begin()
	{
		Deadline = FPlatformTime::Seconds() + Seconds + 10.0;
		Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Self = AsShared()](float) { return Self->Tick(); }));
	}

private:
	int32 Settled = 0;
	double WatchStart = -1.0;
	double WorldStart = 0.0;
	double Deadline = 0.0;
	TArray<TWeakObjectPtr<AActor>> Actors;
	TArray<FTransform> From;
	FTSTicker::FDelegateHandle Handle;

	bool Tick()
	{
		UWorld* const Seen = PlayWorld();
		UWorld* World = Seen && Seen == Pinned.Get() ? Seen : nullptr;
		if (!World || !World->IsPaused() || FPlatformTime::Seconds() > Deadline)
		{
			Answer(nullptr, !World ? TEXT("Play stopped during the probe.") : !World->IsPaused() ? TEXT("Something lifted the pause during the probe.") : TEXT("The probe ran out of time."),
				!World ? TEXT("PIE_NOT_RUNNING") : !World->IsPaused() ? TEXT("PAUSE_LOST") : TEXT("PHOTO_TIMEOUT"));
			return false;
		}
		if (++Settled < 3)
		{
			return true;  // the pause takes hold on the next world tick
		}
		if (WatchStart < 0.0)
		{
			for (TActorIterator<AActor> It(World); It && Actors.Num() < 2048; ++It)
			{
				if (Watchable(**It))
				{
					Actors.Add(*It);
					From.Add(It->GetActorTransform());
				}
			}
			WorldStart = World->GetTimeSeconds();
			WatchStart = FPlatformTime::Seconds();
			return true;
		}
		if (FPlatformTime::Seconds() - WatchStart < Seconds)
		{
			return true;
		}
		Answer(World, FString(), nullptr);
		return false;
	}

	void Sweep(UWorld& World, const APlayerController& Player)
	{
		FVector View;
		FRotator Facing;
		Player.GetPlayerViewPoint(View, Facing);
		APawn* Pawn = Player.GetPawn();
		FCollisionQueryParams Params(SCENE_QUERY_STAT(McpPhotoMode), false, Pawn);
		if (Pawn)
		{
			TArray<AActor*> Attached;
			Pawn->GetAttachedActors(Attached, true, true);
			Params.AddIgnoredActors(Attached);
		}
		const FCollisionShape Sphere = FCollisionShape::MakeSphere(Envelope.ProbeCm);
		Envelope.bStartBlocked = World.OverlapBlockingTestByChannel(View, FQuat::Identity, ECC_Camera, Sphere, Params);
		Envelope.Directions = Directions(DirectionCount);
		for (const FVector& Direction : Envelope.Directions)
		{
			FHitResult Hit;
			const bool bHit = World.SweepSingleByChannel(Hit, View, View + Direction * Envelope.MaxRadiusCm, FQuat::Identity, ECC_Camera, Sphere, Params);
			Envelope.FreeCm.Add(bHit ? Hit.Distance : Envelope.MaxRadiusCm);
			Envelope.HitBy.Add(bHit && Hit.GetActor() ? Hit.GetActor()->GetActorLabel() : FString());
		}
		const double Radius = SuggestedRadius(Envelope, Limits);
		for (int32 Index = 0; Pawn && Radius > 0.0 && Index < Envelope.Directions.Num(); ++Index)
		{
			if (Envelope.Directions[Index].Z >= -0.5)
			{
				const FVector Camera = View + Envelope.Directions[Index] * FMath::Min(Envelope.FreeCm[Index], Radius);
				Envelope.PawnSeen.Add(!World.LineTraceTestByChannel(Camera, Pawn->GetActorLocation(), ECC_Visibility, Params));
			}
		}
	}

	void Answer(UWorld* World, const FString& Error, const TCHAR* Code)
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Handle);
		TSharedPtr<FJsonObject> Result;
		if (World)
		{
			TArray<FMover> Movers;
			for (int32 Index = 0; Index < Actors.Num(); ++Index)
			{
				const AActor* Actor = Actors[Index].Get();
				const double Moved = Actor ? FVector::Dist(Actor->GetActorLocation(), From[Index].GetLocation()) : 0.0;
				const double Turned = Actor ? FMath::RadiansToDegrees(Actor->GetActorQuat().AngularDistance(From[Index].GetRotation())) : 0.0;
				if (Moved > Limits.MovedCm || Turned > Limits.TurnedDeg)
				{
					Movers.Add({Actor->GetActorLabel(), Actor->GetClass()->GetName(), WhyMoves(*Actor), Moved, Turned});
				}
			}
			TArray<FString> Widgets;
			TArray<UUserWidget*> Found;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Found, UUserWidget::StaticClass(), true);
			for (const UUserWidget* Widget : Found)
			{
				if (Widget && Widget->IsInViewport() && Widget->IsVisible())
				{
					Widgets.Add(Widget->GetClass()->GetName());
				}
			}
			if (const APlayerController* Player = World->GetFirstPlayerController())
			{
				Sweep(*World, *Player);
			}
			Result = Measure(Movers, Actors.Num(), World->GetTimeSeconds() - WorldStart, FPlatformTime::Seconds() - WatchStart, Envelope, Widgets, Limits);
			Result->SetBoolField(TEXT("pausedByProbe"), bWePaused);
		}
		if (UWorld* Live = Pinned.Get(); Live && bWePaused)
		{
			UGameplayStatics::SetGamePaused(Live, false);
		}
		if (UEngineWireSubsystem* Live = Bridge.Get())
		{
			// Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal,
			// change watch, undo block, journal), which a reply sent straight from here would skip.
			Live->RunLatentReply(RequestId, TEXT("manage_sequence verify_photo_mode"),
				[Live, Socket = Socket, RequestId = RequestId, Seconds = Seconds, Result, Error, ErrorCode = FString(Code ? Code : TEXT(""))]()
				{
					if (Result)
					{
						const FString Verdict = Result->GetStringField(TEXT("verdict"));
						Live->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Paused %.1f s and swept the free camera: %s."), Seconds, *Verdict), Result);
					}
					else
					{
						Live->SendAutomationError(Socket, RequestId, Error, ErrorCode);
					}
				});
		}
	}
};
} // namespace

bool HandleVerifyPhotoMode(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = PlayWorld();
	APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
	if (!World || !Player)
	{
		Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("The Play session has no player to take photos from.") : TEXT("Photo mode is checked in a running Play session: start one (control_editor play) first."),
			World ? TEXT("NO_PLAYER") : TEXT("PIE_NOT_RUNNING"));
		return true;
	}
	const TSharedRef<FPhotoProbe> Probe = MakeShared<FPhotoProbe>();
	Probe->Bridge = &Bridge;
	Probe->RequestId = RequestId;
	Probe->Socket = Socket;
	Probe->Pinned = World;
	Probe->Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), 1.0), 0.25, 5.0);
	Probe->DirectionCount = FMath::Clamp(FMath::RoundToInt(GetJsonNumberField(Payload, TEXT("directions"), 64.0)), 16, 256);
	Probe->Envelope.MaxRadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxRadiusCm"), 500.0), 50.0, 5000.0);
	Probe->Envelope.ProbeCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("probeRadiusCm"), 12.0), 1.0, 100.0);
	Probe->Limits.MinRadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("minRadiusCm"), 150.0), 0.0, Probe->Envelope.MaxRadiusCm);
	if (!World->IsPaused())
	{
		Probe->bWePaused = UGameplayStatics::SetGamePaused(World, true);
		if (!Probe->bWePaused)
		{
			Bridge.SendAutomationError(Socket, RequestId, TEXT("The game mode refused to pause (its CanPause or the world settings' pausable flag): a photo mode cannot freeze this game."), TEXT("PAUSE_REFUSED"));
			return true;
		}
	}
	Probe->Begin();
	return true;
}
} // namespace McpPhotoMode
