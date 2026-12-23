// Copyright (c) 2025 EngineWire Contributors
//
// test_corrections: client-side corrections in a networked Play (control_editor play netMode listen_server or client)
// under simulated lag. The net drivers of the server and of every client get packet emulation (latency, jitter, loss)
// for the run; each client's pawn can be driven forward as a player would, so the client predicts its movement while
// its moves reach the server late; at quietSeconds a velocity change lands on one actor's server copy only, which the
// client did not predict and must be corrected for. The corrections are the engine's own (p.NetShowCorrections lines,
// "*** Client: Error for ..." in the client world that received one, "*** Server: Error for ..." where the server sent
// one), and each tracked actor's client copy, matched to the server's by its network GUID, is compared with it every
// frame and once more after the last settleSeconds without input. A client in a process of its own (control_editor
// play separateProcesses) is seen from the server only: its moves arrive over a real socket from another process, the
// server delays both directions, and the corrections are the ones the server sends that player's pawn.

#include "LagComp/McpLagCompCorrectionRun.h"

#include "Components/PrimitiveComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Domains/Play/McpPlaySession.h"
#include "Engine/NetConnection.h"
#include "Engine/PackageMapClient.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameNetworkManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Foundation/McpCapabilityPrincipal.h"


namespace McpLagComp
{
namespace
{
// The client's own prediction data for Actor's copy, when it is a character the client moves.
FNetworkPredictionData_Client_Character* ClientMoves(AActor* Actor)
{
	ACharacter* Character = Cast<ACharacter>(Actor);
	UCharacterMovementComponent* Move = Character && Character->GetLocalRole() == ROLE_AutonomousProxy ? Character->GetCharacterMovement() : nullptr;
	return Move ? Move->GetPredictionData_Client_Character() : nullptr;
}

// One frame: drive the clients' pawns, land the disturbance when due, and compare every copy with the server's.
bool Step(FCorrectionRun& State)
{
	const double Now = FPlatformTime::Seconds() - State.Start;
	if (State.Run.bDriven && Now < State.Run.Seconds - State.Run.SettleSeconds)
	{
		for (const TWeakObjectPtr<APawn>& Pawn : State.Driven)
		{
			if (Pawn.IsValid())
			{
				Pawn->AddMovementInput(Pawn->GetActorForwardVector(), 1.0f);
			}
		}
	}
	// This frame, when it is longer than the server lets a move be and the client's pawn moves far enough in what the
	// server adds to it for a correction (see FCorrectionRun::FLongFrame).
	const double Frame = FApp::GetDeltaTime();
	if (Frame > State.MaxMoveS)
	{
		double Speed = 0.0;
		for (const FCopy& Copy : State.Copies)
		{
			Speed = Copy.Client.IsValid() && Copy.Client->GetLocalRole() == ROLE_AutonomousProxy ? FMath::Max(Speed, Copy.Client->GetVelocity().Size()) : Speed;
		}
		const double LostCm = Speed * (FMath::Min(Frame, State.MaxMoveS * State.ServerMoveScalar) - State.MaxMoveS);
		if (LostCm > State.AcceptCm)
		{
			State.LongFrames.Add({Now, Frame, LostCm, false});
		}
	}
	if (!State.Run.bDisturbApplied && Now >= State.Run.QuietSeconds && State.Target.IsValid())
	{
		ACharacter* Character = Cast<ACharacter>(State.Target.Get());
		UPrimitiveComponent* Root = Cast<UPrimitiveComponent>(State.Target->GetRootComponent());
		if (Character)
		{
			Character->LaunchCharacter(State.Dv, false, false);
		}
		else if (Root && Root->IsSimulatingPhysics())
		{
			Root->SetPhysicsLinearVelocity(State.Dv, true);
		}
		State.Run.bDisturbApplied = true;
		State.Run.DisturbAt = Now;
	}
	for (int32 Index = 0; Index < State.Copies.Num(); ++Index)
	{
		const FCopy& Copy = State.Copies[Index];
		if (Copy.Server.IsValid() && Copy.Client.IsValid())
		{
			FCorrectionTrack& Track = State.Run.Tracks[Index];
			// The move time the driven pawn first runs at its full speed.
			const ACharacter* Character = Cast<ACharacter>(Copy.Client.Get());
			const FNetworkPredictionData_Client_Character* Moves = Copy.StampAtStart >= 0.0 ? ClientMoves(Copy.Client.Get()) : nullptr;
			if (State.Run.bDriven && Moves && Track.SteadyAtS < 0.0 &&
				Character->GetVelocity().Size2D() >= 0.95 * Character->GetCharacterMovement()->GetMaxSpeed())
			{
				Track.SteadyAtS = Moves->CurrentTimeStamp - Copy.StampAtStart;
			}
			// And the move time the steady window ends at: the pawn stops being driven no sooner.
			if (Moves && Track.QuietUntilS < 0.0 && Now >= State.Run.QuietSeconds)
			{
				Track.QuietUntilS = Moves->CurrentTimeStamp - Copy.StampAtStart;
			}
			Track.FinalCm = FVector::Dist(Copy.Server->GetActorLocation(), Copy.Client->GetActorLocation());
			Track.MaxDivergenceCm = FMath::Max(Track.MaxDivergenceCm, Track.FinalCm);
			// What the client shows of an actor it does not control, beside the server's, for the lag compensation fit.
			if (!Track.bAutonomous && Now >= State.Run.WarmupSeconds)
			{
				State.Copies[Index].ServerPath.Add({Now, Copy.Server->GetActorLocation()});
				State.Copies[Index].ClientPath.Add({Now, Copy.Client->GetActorLocation()});
			}
		}
	}
	Drain(State);
	return Now < State.Run.Seconds;
}
} // namespace

bool HandleTestCorrections(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* Server = ServerWorld();
	const TArray<UWorld*> Clients = McpPlaySession::ClientWorlds();
	// Clients in processes of their own (control_editor play separateProcesses) are seen from the server only.
	const int32 Remote = Server && Clients.IsEmpty() ? McpPlaySession::RemotePlayers(*Server) : 0;
	if (!Server || (Clients.IsEmpty() && Remote == 0))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No networked Play with a client is running: start one with control_editor play netMode listen_server (clients 2 or more, optionally separateProcesses) or client."), TEXT("NOT_NETWORKED"));
		return true;
	}
	const TSharedRef<FCorrectionRun> State = MakeShared<FCorrectionRun>();
	FCorrections& Run = State->Run;
	Run.Clients = Clients.Num() + Remote;
	Run.RemoteClients = Remote;
	Run.bLeftOut = McpHandlerUtils::HasLevelOutsideCaller(Server);
	Run.LatencyMs = FMath::Clamp(GetJsonNumberField(Payload, TEXT("latencyMs"), 150.0), 0.0, 2000.0);
	Run.JitterMs = FMath::Clamp(GetJsonNumberField(Payload, TEXT("jitterMs"), 0.0), 0.0, 500.0);
	Run.LossPercent = FMath::Clamp(GetJsonNumberField(Payload, TEXT("lossPercent"), 0.0), 0.0, 50.0);
	Run.Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), 4.0), 1.0, 60.0);
	Run.QuietSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("quietSeconds"), 1.5), 0.0, Run.Seconds);
	Run.WarmupSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("warmupSeconds"), 0.5), 0.0, Run.QuietSeconds);
	Run.SettleSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("settleSeconds"), 1.0), 0.0, Run.Seconds - Run.QuietSeconds);
	Run.ToleranceCm = GetJsonNumberField(Payload, TEXT("toleranceCm"), 5.0);
	Run.MaxQuietPerSecond = GetJsonNumberField(Payload, TEXT("maxQuietCorrectionsPerSecond"), 0.5);
	if (Run.ToleranceCm < 0.0 || Run.MaxQuietPerSecond < 0.0)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("toleranceCm and maxQuietCorrectionsPerSecond cannot be negative."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
#if !DO_ENABLE_NET_TEST
	if (Run.LatencyMs > 0.0 || Run.JitterMs > 0.0 || Run.LossPercent > 0.0)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("This build has no packet emulation (DO_ENABLE_NET_TEST), so no lag can be added: send latencyMs, jitterMs and lossPercent 0."), TEXT("NET_EMULATION_UNAVAILABLE"));
		return true;
	}
#endif
	// One run at a time: two would set and restore the same net drivers and console variable in any order.
	static TWeakPtr<FCorrectionRun> Running;
	if (Running.IsValid())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("A test_corrections run is still going: wait for its answer."), TEXT("TEST_RUNNING"));
		return true;
	}
	// A pawn in another process is driven by its own player only.
	Run.bDriven = Remote == 0 && (!Payload->HasField(TEXT("drive")) || Payload->GetBoolField(TEXT("drive")));
	TArray<FString> Names;
	Payload->TryGetStringArrayField(TEXT("actorNames"), Names);
	TArray<AActor*> Tracked;
	for (TActorIterator<AActor> It(Server); It; ++It)
	{
		if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			continue;
		}
		const APawn* Pawn = Cast<APawn>(*It);
		const APlayerController* Player = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
		if (Names.IsEmpty() ? (Player && !Player->IsLocalController()) : (Names.Contains(It->GetActorNameOrLabel()) || Names.Contains(It->GetName())))
		{
			Tracked.Add(*It);
		}
	}
	const TSharedPtr<FJsonObject>* Disturb = nullptr;
	if (Payload->TryGetObjectField(TEXT("disturb"), Disturb) && Disturb)
	{
		FString Name;
		const TArray<TSharedPtr<FJsonValue>>* Dv = nullptr;
		(*Disturb)->TryGetStringField(TEXT("actor"), Name);
		AActor* const* Found = Name.IsEmpty() ? (Tracked.IsEmpty() ? nullptr : &Tracked[0])
			: Tracked.FindByPredicate([&](const AActor* Actor) { return Actor->GetActorNameOrLabel() == Name || Actor->GetName() == Name; });
		const UPrimitiveComponent* Root = Found ? Cast<UPrimitiveComponent>((*Found)->GetRootComponent()) : nullptr;
		if (!Found || !(*Disturb)->TryGetArrayField(TEXT("deltaVelocity"), Dv) || Dv->Num() != 3 || (!Cast<ACharacter>(*Found) && !(Root && Root->IsSimulatingPhysics())))
		{
			Bridge.SendAutomationError(Socket, RequestId, TEXT("disturb takes actor (a tracked character or simulating body) and deltaVelocity [x, y, z] cm/s."), TEXT("INVALID_ARGUMENT"));
			return true;
		}
		State->Target = *Found;
		State->Dv = FVector((*Dv)[0]->AsNumber(), (*Dv)[1]->AsNumber(), (*Dv)[2]->AsNumber());
		Run.Disturbed = (*Found)->GetActorNameOrLabel();
	}
	for (UWorld* Client : Clients)
	{
		const APlayerController* Player = Client->GetFirstPlayerController();
		if (Run.bDriven && Player && Player->GetPawn() && McpCapabilityPrincipal::ActiveRequestPermitsObject(Player->GetPawn()))
		{
			State->Driven.Add(Player->GetPawn());
		}
		for (AActor* Actor : Tracked)
		{
			AActor* Copy = ClientCopy(*Server, *Client, *Actor);
			FCorrectionTrack Track;
			Track.Actor = Actor->GetActorNameOrLabel();
			Track.Client = Client->GetOutermost()->GetName();
			Track.bAutonomous = Copy && Copy->GetLocalRole() == ROLE_AutonomousProxy;
			Track.bDisturbed = Actor == State->Target.Get();
			Track.FinalCm = Copy ? 0.0 : -1.0;
			Run.Tracks.Add(Track);
			const FNetworkPredictionData_Client_Character* Moves = ClientMoves(Copy);
			State->Copies.Add({Actor, Copy, {}, {}, Moves ? static_cast<double>(Moves->CurrentTimeStamp) : -1.0});
		}
	}
	for (AActor* Actor : Remote > 0 ? Tracked : TArray<AActor*>())
	{
		const APawn* Pawn = Cast<APawn>(Actor);
		const APlayerController* Player = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
		FCorrectionTrack Track;
		Track.Actor = Actor->GetActorNameOrLabel();
		Track.Client = Player && Player->GetNetConnection() ? FString::Printf(TEXT("remote %s"), *Player->GetNetConnection()->LowLevelGetRemoteAddress(true)) : TEXT("remote");
		Track.bAutonomous = Player && !Player->IsLocalController();
		Track.bDisturbed = Actor == State->Target.Get();
		Track.bRemote = true;
		Track.FinalCm = -1.0;
		Run.Tracks.Add(Track);
		State->Copies.Add({Actor, nullptr});
	}
	if (Run.Tracks.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Nothing to track: no client's pawn is on the server, or actorNames names nothing there."), TEXT("NO_ACTORS"));
		return true;
	}
	// Each side adds the latency to what it sends, so the round trip is twice it plus the jitter.
	// A client in another process is out of reach: the server delays what it receives as well.
	SetEmulation(*State, Server->GetNetDriver(), Run.LatencyMs / 2.0, Run.JitterMs / 2.0, Run.LossPercent, Remote > 0);
	for (UWorld* Client : Clients)
	{
		SetEmulation(*State, Client->GetNetDriver(), Run.LatencyMs / 2.0, Run.JitterMs / 2.0, Run.LossPercent, false);
	}
	if (IConsoleVariable* Show = IConsoleManager::Get().FindConsoleVariable(TEXT("p.NetShowCorrections")))
	{
		State->OldShow = Show->GetInt();
		Show->Set(1, ECVF_SetByCode);
	}
	// The server's move limits, as CharacterMovement reads them.
	if (const AGameNetworkManager* Network = Server->NetworkManager)
	{
		State->MaxMoveS = Network->MaxMoveDeltaTime;
		State->AcceptCm = FMath::Sqrt(FMath::Max(0.0f, Network->MAXPOSITIONERRORSQUARED));
	}
	if (const IConsoleVariable* Scalar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.NetServerMaxMoveDeltaTimeScalar")))
	{
		State->ServerMoveScalar = FMath::Max(1.0f, Scalar->GetFloat());
	}
	Running = State;
	State->Start = State->Log->Start = FPlatformTime::Seconds();
	GLog->AddOutputDevice(State->Log.Get());
	TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
	TWeakObjectPtr<UWorld> Weak(Server);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State, Owner, Weak, Socket, RequestId](float) {
		if (Weak.IsValid() && Owner.IsValid() && Step(*State))
		{
			return true;
		}
		Finish(*State);
		if (UEngineWireSubsystem* Self = Owner.Get())
		{
			// Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal,
			// change watch, undo block, journal), which a reply sent straight from here would skip.
			const bool bPlayStopped = !Weak.IsValid();
			Self->RunLatentReply(RequestId, TEXT("manage_networking test_corrections"), [Self, State, Socket, RequestId, bPlayStopped]() {
				if (bPlayStopped)
				{
					// Play stopped mid-run: the counts so far judge nothing.
					Self->SendAutomationError(Socket, RequestId, TEXT("Play stopped before the corrections test ended; nothing was judged."), TEXT("PIE_NOT_RUNNING"));
					return;
				}
				const TSharedPtr<FJsonObject> Result = VerifyCorrections(State->Run);
				Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Corrections tested (%d clients, %.0f ms round trip, %d tracked): %s."), State->Run.Clients,
					State->Run.LatencyMs, State->Run.Tracks.Num(), *Result->GetStringField(TEXT("verdict"))), Result);
			});
		}
		return false;
	}), 0.0f);
	return true;
}
} // namespace McpLagComp
