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
	FRbProbe(TArray<FRbBody> InBodies, int32 InSteps, int32 InBack, int32 InRounds, double InTolerance, bool bInLeftOut) : Bodies(MoveTemp(InBodies)), Steps(InSteps), Back(InBack), Rounds(InRounds)
	{
		Run.ToleranceCm = InTolerance;
		Run.bLeftOut = bInLeftOut;
		for (const FRbBody& Body : Bodies)
		{
			Rec.Names.Add(Body.Name);
		}
	}

	TArray<FRbBody> Bodies;
	const int32 Steps, Back, Rounds;
	int32 Round = 0; // SyncTest rounds done (under Lock)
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

	// Asked again each step until the solver resimulates (the first resimulated step moves Phase to 2): the solver turns
	// a rewind down while it cools off from the last one (FRewindData::AllowRewindToFrame, a resim that took longer than
	// its step), which a SyncTest round asking right after the previous round always met, so only the first round ran.
	// Each ask is Back steps behind the step just completed: a rollback kept at the step first asked for grew with the
	// wait past the input history the solver replays (it skips steps it holds no input for), and drifted steps behind.
	int32 Rewind(int32 LastCompletedStep)
	{
		if (Phase.load() != 1)
		{
			return INDEX_NONE;
		}
		Chaos::FRewindData* Data = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver())->GetRewindData();
		FScopeLock Guard(&Lock);
		Run.AskedFrom = FMath::Max(Run.AskedFrom, LastCompletedStep - Back);
		Run.RewoundTo = Data ? Data->FindValidResimFrame(Run.AskedFrom) : INDEX_NONE;
		return Run.RewoundTo;
	}

	virtual int32 TriggerRewindIfNeeded_Internal(int32 LastCompletedStep) override { return Rewind(LastCompletedStep); }

	// A SyncTest round's resimulated steps against their latest forward ones; they then become the latest (under Lock).
	void CompareRound()
	{
		int32 First = MAX_int32, Last = MIN_int32;
		for (const TPair<int32, TArray<FVector>>& Each : Rec.Resim)
		{
			First = FMath::Min(First, Each.Key);
			Last = FMath::Max(Last, Each.Key);
		}
		for (const TPair<int32, TArray<FVector>>& Each : Rec.Resim)
		{
			const TArray<FVector>* Was = Rec.Original.Find(Each.Key);
			Run.SyncCompared += Was ? 1 : 0;
			for (int32 Index = 0; Was && Index < Each.Value.Num() && Index < Was->Num(); ++Index)
			{
				const double Error = FVector::Dist(Each.Value[Index], (*Was)[Index]);
				if (Error > Run.SyncErrorCm || Run.SyncWorstFrame < 0)
				{
					Run.SyncErrorCm = FMath::Max(Run.SyncErrorCm, Error);
					Run.SyncWorstActor = Bodies[Index].Name;
					Run.SyncWorstFrame = Each.Key;
					Run.SyncWorstRound = Round + 1;
					Run.SyncWorstFrom = Run.RewoundTo;
					Run.SyncWorstFirst = First;
					Run.SyncWorstLast = Last;
					Run.SyncWorstForwardDtMs = 1000.0 * Rec.OriginalDt.FindRef(Each.Key - 1);
					Run.SyncWorstResimDtMs = 1000.0 * Rec.StepDt.FindRef(Each.Key - 1);
				}
			}
			const double* ForwardDt = Rec.OriginalDt.Find(Each.Key);
			const double ResimDt = Rec.StepDt.FindRef(Each.Key);
			Run.SyncDtDiffer += ForwardDt && !FMath::IsNearlyEqual(*ForwardDt, ResimDt, 1e-6) ? 1 : 0;
			Rec.Original.Add(Each.Key, Each.Value);
			Rec.OriginalDt.Add(Each.Key, ResimDt);
		}
		Rec.Resim.Reset();
		Rec.StepDt.Reset();
	}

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
			if (Rec.LateIndex != INDEX_NONE && Round == Rounds && Frame == Run.RewoundTo && !Rec.bLateApplied)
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
		if (Phase.load() == 2 && Round < Rounds)
		{
			// A SyncTest round is over: judge it and roll back again from this step.
			CompareRound();
			++Round;
			Run.SyncRounds = Round;
			Rec.OriginalDt.Add(Frame, GetDeltaTime_Internal());
			Rec.Original.Add(Frame, MoveTemp(Sample));
			Run.AskedFrom = Frame - Back;
			Run.RewoundTo = INDEX_NONE;
			AskedAt = Frame;
			Phase = 1;
			return;
		}
		if (Phase.load() == 2 || (Phase.load() == 1 && Frame > AskedAt + 30))
		{
			Phase = 3;
			return;
		}
		if (Phase.load() == 1)
		{
			Rec.OriginalDt.Add(Frame, GetDeltaTime_Internal());
			Rec.Original.Add(Frame, MoveTemp(Sample)); // stepped forward while the rewind waits: the latest state
			return;
		}
		if (Phase.load() != 0 || !Data)
		{
			return;
		}
		Rec.OriginalDt.Add(Frame, GetDeltaTime_Internal());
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
	virtual int32 TriggerRewindIfNeeded_Internal(int32 LatestStepCompleted) override { return Probe.Rewind(LatestStepCompleted); }
	FRbProbe& Probe;
};
} // namespace McpLagComp
#endif
