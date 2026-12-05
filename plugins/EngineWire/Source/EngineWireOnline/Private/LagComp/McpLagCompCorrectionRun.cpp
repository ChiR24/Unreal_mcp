// Copyright (c) 2025 EngineWire Contributors
//
// test_corrections' packet emulation, correction counting and wrap-up (see McpLagCompCorrectionRun.h).

#include "LagComp/McpLagCompCorrectionRun.h"

#include "HAL/IConsoleManager.h"
#include "Misc/OutputDeviceRedirector.h"
#include "UObject/UnrealType.h"

namespace McpLagComp
{
namespace
{
// A packet simulation field by name: engines differ in which of them they have (incoming lag came later).
void SetPkt(FPacketSimulationSettings& Settings, const TCHAR* Name, int32 Value)
{
	if (const FIntProperty* Field = FindFProperty<FIntProperty>(FPacketSimulationSettings::StaticStruct(), Name))
	{
		Field->SetPropertyValue_InContainer(&Settings, Value);
	}
}
} // namespace

void SetEmulation(FCorrectionRun& State, UNetDriver* Driver, double LagMs, double JitterMs, double LossPercent, bool bIncoming)
{
#if DO_ENABLE_NET_TEST
	if (!Driver)
	{
		return;
	}
	State.Saved.Add({Driver, Driver->PacketSimulationSettings});
	FPacketSimulationSettings Settings = Driver->PacketSimulationSettings;
	SetPkt(Settings, TEXT("PktLag"), FMath::RoundToInt(LagMs));
	SetPkt(Settings, TEXT("PktLagVariance"), FMath::RoundToInt(JitterMs));
	SetPkt(Settings, TEXT("PktLoss"), FMath::RoundToInt(LossPercent));
	if (bIncoming)
	{
		SetPkt(Settings, TEXT("PktIncomingLagMin"), FMath::RoundToInt(FMath::Max(0.0, LagMs - JitterMs)));
		SetPkt(Settings, TEXT("PktIncomingLagMax"), FMath::RoundToInt(LagMs + JitterMs));
		SetPkt(Settings, TEXT("PktIncomingLoss"), FMath::RoundToInt(LossPercent));
	}
	Driver->SetPacketSimulationSettings(Settings);
#endif
}

double QuietStart(const FCorrectionRun& State, const FCorrectionTrack& Track)
{
	// A pawn driven from rest is corrected while it speeds up (its first moves reach a server that has not seen it move),
	// and each correction's replay can draw one more until a round trip and the server's adjustment interval (0.1 s)
	// after it is at full speed: the steady state starts there. An undriven or remote pawn starts at warmupSeconds.
	const double RoundTrip = (State.Run.LatencyMs + State.Run.JitterMs) / 1000.0 + 0.1;
	if (!State.Run.bDriven || Track.bRemote || !Track.bAutonomous)
	{
		return State.Run.WarmupSeconds;
	}
	return Track.SteadyAtS < 0.0 ? State.Run.QuietSeconds : FMath::Max(State.Run.WarmupSeconds, Track.SteadyAtS + RoundTrip);
}

// A client's correction goes to the client copy of its name nearest where it says the client was (the log may be
// written on its own thread, so it cannot say which world it came from). A server's goes to the remote client's track
// of that pawn, when the client is in a process of its own: what the server sends is all that is seen of it.
void Drain(FCorrectionRun& State)
{
	TArray<FCorrectionLog::FEntry> Entries;
	{
		FScopeLock Guard(&State.Log->Lock);
		Entries = MoveTemp(State.Log->Entries);
		State.Log->Entries.Reset();
	}
	for (const FCorrectionLog::FEntry& Entry : Entries)
	{
		State.Run.ServerErrors += Entry.bClient ? 0 : 1;
		int32 Index = INDEX_NONE;
		double Best = TNumericLimits<double>::Max();
		for (int32 Each = 0; Each < State.Copies.Num(); ++Each)
		{
			const FCopy& Copy = State.Copies[Each];
			if (!Entry.bClient)
			{
				Index = State.Run.Tracks[Each].bRemote && Copy.Server.IsValid() && Copy.Server->GetName() == Entry.Name ? Each : Index;
				continue;
			}
			const AActor* Client = Copy.Client.Get();
			const double Distance = Client && Client->GetName() == Entry.Name ? FVector::Dist(Client->GetActorLocation(), Entry.ClientLoc) : Best;
			Index = Distance < Best ? Each : Index;
			Best = FMath::Min(Best, Distance);
		}
		if (Index == INDEX_NONE)
		{
			continue;
		}
		FCorrectionTrack& Track = State.Run.Tracks[Index];
		// The first steps after the lag is switched on are the network settling, not the steady state judged.
		const double DisturbAt = State.Run.DisturbAt;
		const bool bAfter = DisturbAt >= 0.0 && Entry.At >= DisturbAt;
		// When the corrected move was made: from its stamp for a client's own pawn, else when the line was logged.
		const double StartStamp = State.Copies[Index].StampAtStart;
		const double MoveAt = Entry.bClient && StartStamp >= 0.0 && Entry.Stamp >= StartStamp ? Entry.Stamp - StartStamp : Entry.At;
		const double QuietFrom = QuietStart(State, Track);
		const double QuietUntil = MoveAt == Entry.At || Track.QuietUntilS < 0.0 ? State.Run.QuietSeconds : Track.QuietUntilS;
		const bool bLate = !bAfter && State.Run.Disturbed.IsEmpty() && MoveAt >= QuietUntil;
		const bool bQuiet = !bAfter && !bLate && MoveAt >= QuietFrom;
		// A long frame's correction comes a round trip later, after the server's wait between adjustments (0.1 s) and
		// up to two such frames, and is about the distance that frame loses.
		const double RoundTrip = (State.Run.LatencyMs + State.Run.JitterMs) / 1000.0 + 0.1;
		FCorrectionRun::FLongFrame* Hitch = !bQuiet || !Entry.bClient ? nullptr : State.LongFrames.FindByPredicate([&](const FCorrectionRun::FLongFrame& Frame) {
			return !Frame.bUsed && Entry.At >= Frame.At && Entry.At <= Frame.At + RoundTrip + 2.0 * Frame.Length &&
				Entry.Cm >= 0.5 * Frame.ExpectedCm && Entry.Cm <= 2.0 * Frame.ExpectedCm;
		});
		if (Hitch)
		{
			Hitch->bUsed = true;
		}
		(bAfter ? Track.After : bLate ? Track.Late : !bQuiet ? Track.Warmup : Hitch ? Track.Hitched : Track.Quiet) += 1;
		Track.MaxCm = FMath::Max(Track.MaxCm, Entry.Cm);
		Track.FirstAfterS = bAfter && Track.FirstAfterS < 0.0 ? Entry.At - DisturbAt : Track.FirstAfterS;
		Track.LastAfterS = bAfter ? Entry.At - DisturbAt : Track.LastAfterS;
	}
}

void Finish(FCorrectionRun& State)
{
#if DO_ENABLE_NET_TEST
	for (const TPair<TWeakObjectPtr<UNetDriver>, FPacketSimulationSettings>& Each : State.Saved)
	{
		if (UNetDriver* Driver = Each.Key.Get())
		{
			Driver->SetPacketSimulationSettings(Each.Value);
		}
	}
#endif
	if (IConsoleVariable* Show = IConsoleManager::Get().FindConsoleVariable(TEXT("p.NetShowCorrections")))
	{
		Show->Set(State.OldShow, ECVF_SetByCode);
	}
	GLog->RemoveOutputDevice(State.Log.Get());
	Drain(State);
	for (FCorrectionTrack& Track : State.Run.Tracks)
	{
		Track.QuietFromS = QuietStart(State, Track);
	}
	for (int32 Index = 0; Index < State.Copies.Num(); ++Index)
	{
		FitViewDelay(State.Copies[Index].ServerPath, State.Copies[Index].ClientPath, 1.0, State.Run.Tracks[Index]);
	}
}
} // namespace McpLagComp
