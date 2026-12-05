// Copyright (c) 2025 EngineWire Contributors
//
// test_rollback's probe on the physics thread (see McpLagCompRollback.cpp).

#pragma once

#include "LagComp/McpLagComp.h"

#if MCP_HAS_CHAOS_RESIM_REQUEST
#include "Chaos/SimCallbackObject.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "RewindData.h"

namespace McpLagComp
{
struct FRbBody
{
	FString Name;
	// Compared only, never followed, until the solver shows its particle still simulating this step: the game can free
	// a proxy on this thread at any time (actor destroyed or streamed out, physics state recreated).
	Chaos::FSingleParticlePhysicsProxy* Proxy = nullptr;
};

class FRbProbe final : public Chaos::TSimCallbackObject<Chaos::FSimCallbackNoInput, Chaos::FSimCallbackNoOutput, Chaos::ESimCallbackOptions::Presimulate | Chaos::ESimCallbackOptions::Rewind>
{
public:
	FRbProbe(TArray<FRbBody> InBodies, int32 InSteps, int32 InBack, double InTolerance) : Bodies(MoveTemp(InBodies)), Steps(InSteps), Back(InBack)
	{
		Run.ToleranceCm = InTolerance;
		for (const FRbBody& Body : Bodies)
		{
			Rec.Names.Add(Body.Name);
		}
	}

	TArray<FRbBody> Bodies;
	const int32 Steps, Back;
	FCriticalSection Lock;
	// What FinishRollback judges (a late input, GGPO's rollback case, is a velocity change on one body that "arrives" for
	// the rewound step, applied at the start of that step in the resimulation only), and the history and rewind numbers.
	FRbRecord Rec;
	FRollback Run;
	// 0 recording, 1 rewind wanted, 2 resimulating, 3 done.
	std::atomic<int32> Phase{0};
	int32 AskedAt = -1;
	// Physics thread only: the rewind callback this probe installed where the game had none, so it is removed only while
	// still the solver's. bRewindReleased: the physics thread is done with it, so the probe may be freed.
	Chaos::IRewindCallback* OwnRewind = nullptr;
	std::atomic<bool> bRewindReleased{false};

	int32 Rewind()
	{
		if (Phase.load() != 1 || Run.RewoundTo >= 0)
		{
			return INDEX_NONE;
		}
		Chaos::FRewindData* Data = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver())->GetRewindData();
		Run.RewoundTo = Data ? Data->FindValidResimFrame(Run.AskedFrom) : INDEX_NONE;
		return Run.RewoundTo;
	}

	virtual int32 TriggerRewindIfNeeded_Internal(int32 LastCompletedStep) override { return Rewind(); }

	virtual void OnPreSimulate_Internal() override
	{
		if (Phase.load() == 3)
		{
			return;
		}
		Chaos::FPBDRigidsSolver* Solver = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver());
		// Every body must still be a simulating particle of this solver before its proxy is followed; one that left
		// ends the test.
		TSet<const IPhysicsProxyBase*> Live;
		for (auto& Particle : Solver->GetParticles().GetNonDisabledDynamicView())
		{
			Live.Add(Particle.Handle()->PhysicsProxy());
		}
		for (const FRbBody& Body : Bodies)
		{
			if (!Live.Contains(Body.Proxy))
			{
				FScopeLock Guard(&Lock);
				Run.LostBody = Body.Name;
				Phase = 3;
				return;
			}
		}
		Chaos::FRewindData* Data = Solver->GetRewindData();
		const int32 Frame = Solver->GetCurrentFrame();
		const bool bResim = Data && Data->IsResim();
		TArray<FVector> Sample;
		for (const FRbBody& Body : Bodies)
		{
			const Chaos::FRigidBodyHandle_Internal* Handle = Body.Proxy->GetPhysicsThreadAPI();
			Sample.Add(Handle ? FVector(Handle->X()) : FVector::ZeroVector);
		}
		FScopeLock Guard(&Lock);
		if (bResim && Phase.load() >= 1 && Phase.load() < 3)
		{
			if (Rec.LateIndex != INDEX_NONE && Frame == Run.RewoundTo && !Rec.bLateApplied)
			{
				if (Chaos::FRigidBodyHandle_Internal* Late = Bodies[Rec.LateIndex].Proxy->GetPhysicsThreadAPI())
				{
					Late->SetV(Late->V() + Chaos::FVec3(Rec.LateDv));
					Rec.LateDrag = Late->LinearEtherDrag();
					Rec.bLateApplied = true;
				}
			}
			Rec.StepDt.Add(Frame, GetDeltaTime_Internal());
			Rec.Resim.Add(Frame, MoveTemp(Sample));
			Phase = 2;
			return;
		}
		if (Phase.load() == 2 || (Phase.load() == 1 && Frame > AskedAt + 30))
		{
			Phase = 3;
			return;
		}
		if (Phase.load() != 0 || !Data)
		{
			return;
		}
		Rec.Original.Add(Frame, MoveTemp(Sample));
		if (Rec.Original.Num() < Steps)
		{
			return;
		}
		for (const TPair<int32, TArray<FVector>>& Each : Rec.Original)
		{
			// The steps a rollback can start from: after the earliest one kept (its slot is the next overwritten, and
			// FindValidResimFrame never rewinds to it) and before the latest.
			if (Each.Key <= Data->GetEarliestFrame_Internal() || !Data->IsFrameWithinRewindHistory(Each.Key))
			{
				continue;
			}
			++Run.HistoryChecked;
			for (int32 Index = 0; Index < Bodies.Num(); ++Index)
			{
				const Chaos::FGeometryParticleHandle* Particle = Bodies[Index].Proxy->GetHandle_LowLevel();
				const double Error = Particle ? FVector::Dist(FVector(Data->GetPastStateAtFrame(*Particle, Each.Key, Chaos::FFrameAndPhase::PrePushData).GetX()), Each.Value[Index]) : 0.0;
				if (Error > Run.HistoryErrorCm)
				{
					Run.HistoryErrorCm = Error;
					Run.HistoryWorstActor = Bodies[Index].Name;
					Run.HistoryWorstFrame = Each.Key;
				}
				Run.HistoryMismatched += Error > Run.ToleranceCm ? 1 : 0;
			}
		}
		Run.AskedFrom = Frame - Back;
		AskedAt = Frame;
		Phase = 1;
	}
};

// Rewinds for the probe when the game has no rollback of its own installed (physics prediction off).
class FRbRewind final : public Chaos::IRewindCallback
{
public:
	explicit FRbRewind(FRbProbe& InProbe) : Probe(InProbe) {}
	virtual int32 TriggerRewindIfNeeded_Internal(int32 LatestStepCompleted) override { return Probe.Rewind(); }
	FRbProbe& Probe;
};
} // namespace McpLagComp
#endif
