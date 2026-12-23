// Copyright (c) 2025 EngineWire Contributors
//
// test_rollback: GGPO's SyncTest on the engine's own rollback. A sim callback on the running game's physics solver
// records every simulating replicated body at the start of each physics step; after the steps asked for, it reads the
// rewind history (FRewindData::GetPastStateAtFrame, PrePushData: the state a rewind restores) for those steps, then asks
// the solver to rewind RewindFrames steps the way a server correction does (the rewind callback's
// TriggerRewindIfNeeded) on each of syncRounds consecutive steps, comparing every resimulated step with its latest
// forward state as SyncTest does, and once more for the late input, recording the resimulated steps. The rollback is
// the solver's own, on the game's server (or standalone) world: no packets are involved.
// Recorded, remembered and resimulated states are compared on the game thread when the solver is past the resim.

#include "LagComp/McpLagComp.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Components/PrimitiveComponent.h"

#include "LagComp/McpLagCompProbe.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpLagComp
{
void FinishRollback(const FRbRecord& Record, FRollback& Run)
{
	Run.Bodies = Record.Names.Num();
	for (const TPair<int32, TArray<FVector>>& Each : Record.Original)
	{
		Run.FirstFrame = Run.FirstFrame < 0 ? Each.Key : FMath::Min(Run.FirstFrame, Each.Key);
	}
	// How far the bodies moved over the recorded steps: a test of bodies at rest proves nothing.
	const TArray<FVector>* First = Record.Original.Find(Run.FirstFrame);
	for (const TPair<int32, TArray<FVector>>& Each : Record.Original)
	{
		for (int32 Index = 0; First && Index < Each.Value.Num(); ++Index)
		{
			Run.TravelCm = FMath::Max(Run.TravelCm, FVector::Dist(Each.Value[Index], (*First)[Index]));
		}
	}
	Run.Recorded = Record.Original.Num();
	Run.Resimulated = Record.Resim.Num();
	Run.bLateApplied = Record.bLateApplied;
	// Where the late body should be at the start of each resimulated step: the change in velocity, decayed by the
	// body's linear drag each step (Chaos: V *= 1 - drag * dt), integrated over the steps since the rewound one.
	TMap<int32, FVector> Shift;
	FVector Carried = Record.bLateApplied ? Record.LateDv : FVector::ZeroVector, Offset = FVector::ZeroVector;
	TArray<int32> Frames;
	Record.Resim.GetKeys(Frames);
	Frames.Sort();
	for (const int32 Frame : Frames)
	{
		Shift.Add(Frame, Offset);
		if (Run.OthersComparedBefore < 0 && Offset.Size() > Run.ToleranceCm)
		{
			Run.OthersComparedBefore = Frame;
		}
		const double Dt = Record.StepDt.FindRef(Frame);
		Carried *= FMath::Max(0.0, 1.0 - Record.LateDrag * Dt);
		Offset += Carried * Dt;
	}
	for (const int32 Frame : Frames)
	{
		const TArray<FVector>& Now = Record.Resim.FindChecked(Frame);
		const TArray<FVector>* Was = Record.Original.Find(Frame);
		Run.ResimCompared += Was ? 1 : 0;
		for (int32 Index = 0; Was && Index < Now.Num() && Index < Was->Num(); ++Index)
		{
			const bool bLateBody = Index == Record.LateIndex;
			if (!bLateBody && Run.OthersComparedBefore >= 0 && Frame >= Run.OthersComparedBefore)
			{
				continue;
			}
			const FVector Expected = (*Was)[Index] + (bLateBody ? Shift.FindRef(Frame) : FVector::ZeroVector);
			if (bLateBody)
			{
				Run.LateEffectCm = FMath::Max(Run.LateEffectCm, FVector::Dist(Now[Index], (*Was)[Index]));
				Run.LateExpectedCm = FMath::Max(Run.LateExpectedCm, Shift.FindRef(Frame).Size());
			}
			const double Error = FVector::Dist(Now[Index], Expected);
			if (Error > Run.ResimErrorCm || Run.WorstFrame < 0)
			{
				Run.ResimErrorCm = FMath::Max(Run.ResimErrorCm, Error);
				Run.WorstActor = Record.Names.IsValidIndex(Index) ? Record.Names[Index] : FString();
				Run.WorstFrame = Frame;
			}
		}
	}
}

#if MCP_HAS_CHAOS_RESIM_REQUEST
namespace
{
// Whether World is still a running game whose physics is Solver's: the solver, and with it the probe and any rewind
// callback, goes away with the game world.
bool RbRunning(UWorld* World, const Chaos::FPBDRigidsSolver* Solver)
{
	if (!World || !GEngine)
	{
		return false;
	}
	for (const FWorldContext* Context : McpHandlerUtils::GetEngineWorldContexts())
	{
		if (Context->World() == World && (Context->WorldType == EWorldType::PIE || Context->WorldType == EWorldType::Game))
		{
			FPhysScene* Scene = World->GetPhysicsScene();
			return Scene && Scene->GetSolver() == Solver;
		}
	}
	return false;
}

UWorld* RbGameWorld()
{
	if (GEngine)
	{
		for (const FWorldContext* Context : McpHandlerUtils::GetEngineWorldContexts())
		{
			// The server's world, or a standalone one: a client's physics is not where the server rolls back.
			if ((Context->WorldType == EWorldType::PIE || Context->WorldType == EWorldType::Game) && Context->World() && Context->World()->GetNetMode() != NM_Client)
			{
				return Context->World();
			}
		}
	}
	return nullptr;
}
} // namespace
#endif

bool HandleTestRollback(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
#if MCP_HAS_CHAOS_RESIM_REQUEST
	UWorld* World = RbGameWorld();
	FPhysScene* Scene = World ? World->GetPhysicsScene() : nullptr;
	Chaos::FPBDRigidsSolver* Solver = Scene ? Scene->GetSolver() : nullptr;
	if (!Solver || !Solver->GetRewindData())
	{
		Bridge.SendAutomationError(Socket, RequestId, Solver ? TEXT("The running game keeps no physics history to roll back: turn on physics prediction with history capture and async physics (configure_lag_compensation), then Play again.")
			: TEXT("No game is running: test_rollback runs in Play."), Solver ? TEXT("REWIND_HISTORY_OFF") : TEXT("PIE_NOT_RUNNING"));
		return true;
	}
	TArray<FString> Names;
	Payload->TryGetStringArrayField(TEXT("actorNames"), Names);
	TArray<FRbBody> Bodies;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		UPrimitiveComponent* Root = Cast<UPrimitiveComponent>(It->GetRootComponent());
		const bool bAsked = McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) && (Names.IsEmpty() ? It->GetIsReplicated() : (Names.Contains(It->GetActorNameOrLabel()) || Names.Contains(It->GetName())));
		Chaos::FSingleParticlePhysicsProxy* Proxy = Root && Root->IsSimulatingPhysics() && bAsked ? Root->GetBodyInstance()->GetPhysicsActor() : nullptr;
		if (Proxy)
		{
			Bodies.Add({It->GetActorNameOrLabel(), Proxy});
		}
	}
	if (Bodies.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No simulating body to test: replicate an actor whose root simulates physics, or name actors in actorNames."), TEXT("NO_BODIES"));
		return true;
	}
	const int32 Record = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("frames"), 30)), 4, 600);
	const int32 Back = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("rewindFrames"), 8)), 1, Record - 1);
	const int32 Rounds = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("syncRounds"), 16)), 0, 120);
	const double Tolerance = GetJsonNumberField(Payload, TEXT("toleranceCm"), 0.5);
	if (Tolerance < 0.0)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("toleranceCm cannot be negative."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const TSharedPtr<FJsonObject>* Late = nullptr;
	FString LateActor;
	TArray<TSharedPtr<FJsonValue>> LateDv;
	int32 LateIndex = INDEX_NONE;
	if (Payload->TryGetObjectField(TEXT("lateInput"), Late) && Late)
	{
		(*Late)->TryGetStringField(TEXT("actor"), LateActor);
		LateIndex = Bodies.IndexOfByPredicate([&](const FRbBody& Body) { return Body.Name == LateActor; });
		const TArray<TSharedPtr<FJsonValue>>* Dv = nullptr;
		if (LateIndex == INDEX_NONE || !(*Late)->TryGetArrayField(TEXT("deltaVelocity"), Dv) || Dv->Num() != 3)
		{
			Bridge.SendAutomationError(Socket, RequestId, LateIndex == INDEX_NONE ? FString::Printf(TEXT("lateInput.actor '%s' is not among the simulating bodies tested."), *LateActor)
				: FString(TEXT("lateInput.deltaVelocity takes [x, y, z] in cm/s.")), TEXT("INVALID_ARGUMENT"));
			return true;
		}
		LateDv = *Dv;
	}
	// One test at a time: a second probe would find the first's rewind callback, and lose its rewinds when that goes.
	static bool bTesting = false;
	if (bTesting)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("A test_rollback is still running: wait for its answer."), TEXT("TEST_RUNNING"));
		return true;
	}
	bTesting = true;
	const double Deadline = FPlatformTime::Seconds() + FMath::Clamp(GetJsonNumberField(Payload, TEXT("timeoutSeconds"), 20.0), 1.0, 120.0);
	FRbProbe* Probe = Solver->CreateAndRegisterSimCallbackObject_External<FRbProbe>(MoveTemp(Bodies), Record, Back, Rounds, Tolerance, McpHandlerUtils::HasLevelOutsideCaller(World));
	if (LateIndex != INDEX_NONE)
	{
		FScopeLock Guard(&Probe->Lock);
		Probe->Rec.LateIndex = LateIndex;
		Probe->Rec.LateDv = FVector(LateDv[0]->AsNumber(), LateDv[1]->AsNumber(), LateDv[2]->AsNumber());
	}
	// The rewind callback is the physics thread's (it calls it every step): it is installed and removed there, through
	// the solver's command queue, and only where the game has none of its own.
	Solver->EnqueueCommandImmediate([Solver, Probe]()
	{
		if (!Solver->GetRewindCallback())
		{
			TUniquePtr<FRbRewind> Own = MakeUnique<FRbRewind>(*Probe);
			Probe->OwnRewind = Own.Get();
			Solver->SetRewindCallback(MoveTemp(Own));
		}
	});
	TWeakObjectPtr<UWorld> Weak(World);
	TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
	bool bAnswered = false;
	bool bReleasing = false;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([=](float) mutable {
		if (!RbRunning(Weak.Get(), Solver))
		{
			// Play ended: the solver took the probe and the rewind callback with it.
			if (UEngineWireSubsystem* Self = bAnswered ? nullptr : Owner.Get())
			{
				// From the core ticker, after the dispatch ended: inside the request's brackets again, as every reply here.
				Self->RunLatentReply(RequestId, TEXT("manage_networking test_rollback"), [Self, Socket, RequestId]() {
					Self->SendAutomationError(Socket, RequestId, TEXT("Play stopped before the rollback test ended."), TEXT("PIE_NOT_RUNNING"));
				});
			}
			bTesting = false;
			return false;
		}
		if (!bAnswered)
		{
			const bool bTimedOut = FPlatformTime::Seconds() > Deadline;
			if (Owner.IsValid() && Probe->Phase.load() < 3 && !bTimedOut)
			{
				return true;
			}
			bAnswered = true;
			if (UEngineWireSubsystem* Self = Owner.Get())
			{
				FRollback Run;
				{
					FScopeLock Guard(&Probe->Lock);
					Run = Probe->Run;
					FinishRollback(Probe->Rec, Run);
					Run.LateDvCmS = Probe->Rec.LateDv;
				}
				Run.bTimedOut = bTimedOut && Probe->Phase.load() < 3;
				Run.bLate = LateIndex != INDEX_NONE;
				Run.LateActor = LateActor;
				// Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal,
				// change watch, undo block, journal), which a reply sent straight from here would skip.
				Self->RunLatentReply(RequestId, TEXT("manage_networking test_rollback"), [Self, Socket, RequestId, Run, Back]() {
					if (!Run.LostBody.IsEmpty())
					{
						Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s left the simulation during the test (destroyed, streamed out, its physics recreated, or made kinematic): test bodies that stay."),
							*Run.LostBody), TEXT("BODY_REMOVED"));
						return;
					}
					const TSharedPtr<FJsonObject> Result = VerifyRollback(Run);
					Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Rollback tested (%d bodies, %d steps, %d SyncTest rollbacks of %d steps, then %d steps resimulated from step %d): %s."),
						Run.Bodies, Run.Recorded, Run.SyncRounds, Back, Run.Resimulated, Run.RewoundTo, *Result->GetStringField(TEXT("verdict"))), Result);
				});
			}
		}
		if (!bReleasing)
		{
			bReleasing = true;
			Solver->EnqueueCommandImmediate([Solver, Probe]()
			{
				if (Probe->OwnRewind && Solver->GetRewindCallback() == Probe->OwnRewind)
				{
					Solver->SetRewindCallback(nullptr);
				}
				Probe->bRewindReleased = true;
			});
		}
		// The probe is freed once the physics thread has let go of the rewind callback that calls it.
		if (!Probe->bRewindReleased.load())
		{
			return true;
		}
		Solver->UnregisterAndFreeSimCallbackObject_External(Probe);
		bTesting = false;
		return false;
	}), 0.05f);
	return true;
#else
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's physics has no resimulation request (FRewindData::RequestResimulation): test_rollback needs it."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
#endif
}
} // namespace McpLagComp
