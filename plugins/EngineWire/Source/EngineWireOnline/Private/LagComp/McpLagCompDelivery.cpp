// Copyright (c) 2025 EngineWire Contributors
//
// The owning client's input delivery to a rollback server, model checked (McpModelCheck): every way the network the
// game must survive can delay and drop the client's input packets, searched exhaustively, for the shortest schedule
// that leaves the server without an input when it simulates that frame (it extrapolates, so the player is corrected and
// resimulates), and for one whose correction reaches the client from further back than its physics history rewinds.
//
// The protocol, as networked physics prediction runs it: the client runs ahead of the server by the one-way delay it
// measured when it synced its tick offset plus np2.TickOffsetBufferTime, sends one packet per physics tick carrying its
// newest inputs, and the server needs a frame's input to have arrived by the tick it simulates it. A packet's one-way
// delay is any whole number of ticks the round trip and jitter allow, and up to LossBurst packets in a row can be lost.
// With in-order delivery a packet never arrives before the one sent before it.
// The engine scales the inputs per packet and the buffer after holes (McpLagCompDeliveryFacts.cpp), so the search runs
// twice. At the floor (fewest inputs, smallest buffer: a quiet network) it finds the first hole and a correction from
// past the history. At the ceiling (both scaled to their caps) a hole means it persists: more inputs and a longer buffer
// only remove holes, so one reachable there is reachable in every configuration the scaling can take.

#include "LagComp/McpLagComp.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"
#include "HAL/IConsoleManager.h"

namespace McpLagComp
{
namespace
{

// State: Loc 0 before the tick offset is synced, else 1 + the index of the measured delay. Bits 0-15: whether the input
// of each age (0 newest) has reached the server in time; 16-23 the packets lost in a row; 24-31 the delay of the last
// packet delivered (255: none yet); 32: a hole waits for its correction's delay; 33: a hole happened; 34: a correction
// came from past the client's history.
constexpr int32 RunBit = 16, LastBit = 24, PendingBit = 32, HoleBit = 33, PastBit = 34;
constexpr int32 NoDelay = 255;
enum ELabel : int32 { Synced, Lost, Delivered, Corrected };

int32 Field(const McpModelCheck::FState& State, int32 Bit) { return static_cast<int32>((State.Bits[0] >> Bit) & 0xFF); }
void SetField(McpModelCheck::FState& State, int32 Bit, int32 Value)
{
	State.Bits[0] = (State.Bits[0] & ~(uint64(0xFF) << Bit)) | (uint64(Value & 0xFF) << Bit);
}

struct FNet
{
	TArray<int32> Delays; // the one-way delays a packet can take, in ticks
	int32 Inputs = 1, Buffer = 0, History = 0, LossBurst = 0;
	bool bInOrder = false;
};

void Successors(const FNet& Net, const McpModelCheck::FState& From, TArray<McpModelCheck::FMove>& Out)
{
	if (From.Loc == 0)
	{
		for (int32 Index = 0; Index < Net.Delays.Num(); ++Index)
		{
			McpModelCheck::FState To = From;
			To.Loc = Index + 1;
			Out.Add({Synced * 1000 + Net.Delays[Index], To});
		}
		return;
	}
	const int32 Lead = Net.Buffer + Net.Delays[From.Loc - 1];
	if (From.Has(PendingBit))
	{
		for (const int32 Delay : Net.Delays)
		{
			McpModelCheck::FState To = From;
			To.Set(PendingBit, false);
			// The server's state for the frame it guessed reaches the client this many ticks ahead of that frame.
			To.Set(PastBit, From.Has(PastBit) || Lead + Delay > Net.History);
			Out.Add({Corrected * 1000 + Delay, To});
		}
		return;
	}
	const uint64 AgeMask = (uint64(1) << Net.Inputs) - 1;
	McpModelCheck::FState Tick = From;
	Tick.Bits[0] = (Tick.Bits[0] & ~uint64(0xFFFF)) | ((From.Bits[0] << 1) & AgeMask); // a new input, not yet sent
	const int32 Run = Field(From, RunBit), Last = Field(From, LastBit);
	const auto Settle = [&Net, &Out](McpModelCheck::FState To, int32 Label)
	{
		// The oldest input this packet carried is carried by no later one: it reached the server in time or never will.
		if (!To.Has(Net.Inputs - 1))
		{
			To.Set(HoleBit);
			To.Set(PendingBit);
		}
		Out.Add({Label, To});
	};
	if (Run < Net.LossBurst)
	{
		McpModelCheck::FState To = Tick;
		SetField(To, RunBit, Run + 1);
		Settle(To, Lost * 1000);
	}
	for (const int32 Delay : Net.Delays)
	{
		// In order: it arrives no earlier than the last packet delivered, sent Run + 1 ticks before it.
		if (Net.bInOrder && Last != NoDelay && Delay < Last - (Run + 1))
		{
			continue;
		}
		McpModelCheck::FState To = Tick;
		for (int32 Age = 0; Age < Net.Inputs; ++Age)
		{
			if (Age + Delay <= Lead)
			{
				To.Set(Age);
			}
		}
		SetField(To, RunBit, 0);
		SetField(To, LastBit, Delay);
		Settle(To, Delivered * 1000 + Delay);
	}
}

// The trace as steps a person can follow: which packets were lost or late, and where the server had to guess.
TArray<TSharedPtr<FJsonValue>> Schedule(const McpModelCheck::FTrace& Trace, const FNet& Net, double StepMs)
{
	TArray<TSharedPtr<FJsonValue>> Steps;
	int32 Packet = 0;
	for (int32 Index = 0; Index < Trace.Labels.Num(); ++Index)
	{
		const int32 Kind = Trace.Labels[Index] / 1000, Ticks = Trace.Labels[Index] % 1000;
		FString Step;
		switch (Kind)
		{
		case Synced: Step = FString::Printf(TEXT("tick offset synced on a %d-tick (%.0f ms) one-way delay: the client leads by %d ticks"), Ticks, Ticks * StepMs, Net.Buffer + Ticks); break;
		case Lost: Step = FString::Printf(TEXT("packet %d lost"), ++Packet); break;
		case Delivered: Step = FString::Printf(TEXT("packet %d arrives %d ticks (%.0f ms) after it was sent"), ++Packet, Ticks, Ticks * StepMs); break;
		default: Step = FString::Printf(TEXT("the correction reaches the client %d ticks later, %d ticks behind it"), Ticks, Net.Buffer + Net.Delays[Trace.States[Index].Loc - 1] + Ticks); break;
		}
		Steps.Add(MakeShared<FJsonValueString>(Step));
		if (Kind != Corrected && Trace.States[Index + 1].Has(PendingBit))
		{
			Steps.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("the input of packet %d reached the server too late in every packet that carried it: the server guesses it"), Packet - Net.Inputs + 1)));
		}
	}
	return Steps;
}
} // namespace

namespace
{
struct FRun
{
	FNet Net;
	int32 Fastest = 0, Slowest = 0;
	McpModelCheck::FResult Result;
};

FRun Run(const FFacts& Facts, int32 Inputs, double BufferMs)
{
	FRun Out;
	FNet& Net = Out.Net;
	const double OneWayMs = Facts.TargetLatencyMs / 2.0;
	Out.Fastest = FMath::Max(0, FMath::CeilToInt(FMath::Max(0.0, OneWayMs - Facts.JitterMs) / Facts.StepMs));
	Out.Slowest = FMath::Min(254, FMath::CeilToInt((OneWayMs + Facts.JitterMs) / Facts.StepMs));
	for (int32 Ticks = Out.Fastest; Ticks <= Out.Slowest; ++Ticks)
	{
		Net.Delays.Add(Ticks);
	}
	Net.Inputs = FMath::Clamp(Inputs, 1, 16);
	Net.Buffer = FMath::CeilToInt(BufferMs / Facts.StepMs); // as APlayerController counts its buffer ticks
	Net.History = HistoryFrames(Facts);
	Net.LossBurst = FMath::Clamp(Facts.LossBurst, 0, 254);
	Net.bInOrder = Facts.bInOrder;

	McpModelCheck::FModel Model;
	// Inputs from before the game started count as delivered.
	for (int32 Age = 0; Age < Net.Inputs; ++Age)
	{
		Model.Initial.Set(Age);
	}
	SetField(Model.Initial, LastBit, NoDelay);
	Model.Successors = [&Net](const McpModelCheck::FState& From, TArray<McpModelCheck::FMove>& Out) { Successors(Net, From, Out); };
	Model.Goals.Add([](const McpModelCheck::FState& State) { return State.Has(HoleBit); });
	Model.Goals.Add([](const McpModelCheck::FState& State) { return State.Has(PastBit); });
	Out.Result = McpModelCheck::Check(Model);
	return Out;
}

// One delivery checked at both ends of its scaling: the floor's fields at the top, the ceiling's under ceiling.
TSharedPtr<FJsonObject> CheckOne(const FFacts& Facts, const FDelivery& Delivery, bool& bHole, bool& bPast, bool& bPersists)
{
	const FRun Floor = Run(Facts, Delivery.Inputs, Delivery.BufferMs);
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	if (!Delivery.Actor.IsEmpty())
	{
		Out->SetStringField(TEXT("actor"), Delivery.Actor);
		TArray<TSharedPtr<FJsonValue>> Overrides;
		for (const FString& Each : Delivery.Overrides)
		{
			Overrides.Add(MakeShared<FJsonValueString>(Each));
		}
		Out->SetArrayField(TEXT("overrides"), Overrides);
	}
	Out->SetBoolField(TEXT("exhaustive"), Floor.Result.bExhausted);
	Out->SetNumberField(TEXT("states"), Floor.Result.States);
	Out->SetNumberField(TEXT("delayTicksMin"), Floor.Fastest);
	Out->SetNumberField(TEXT("delayTicksMax"), Floor.Slowest);
	Out->SetNumberField(TEXT("bufferTicks"), Floor.Net.Buffer);
	Out->SetNumberField(TEXT("inputsPerPacket"), Floor.Net.Inputs);
	Out->SetNumberField(TEXT("inputsAtStart"), Delivery.InputsStart);
	Out->SetBoolField(TEXT("dynamicInputs"), Delivery.bDynamicInputs);
	Out->SetBoolField(TEXT("dynamicBuffer"), Delivery.bDynamicBuffer);
	Out->SetNumberField(TEXT("lossBurst"), Floor.Net.LossBurst);
	Out->SetBoolField(TEXT("inOrder"), Floor.Net.bInOrder);
	bHole = Floor.Result.Goals[0].bReachable;
	bPast = Floor.Result.Goals[1].bReachable;
	Out->SetBoolField(TEXT("inputHole"), bHole);
	Out->SetBoolField(TEXT("rewindPastHistory"), bPast);
	if (bHole)
	{
		Out->SetArrayField(TEXT("holeSchedule"), Schedule(Floor.Result.Goals[0].Witness, Floor.Net, Facts.StepMs));
	}
	if (bPast)
	{
		Out->SetArrayField(TEXT("pastHistorySchedule"), Schedule(Floor.Result.Goals[1].Witness, Floor.Net, Facts.StepMs));
	}
	bPersists = false;
	const bool bScales = Delivery.InputsMax != Delivery.Inputs || Delivery.BufferMaxMs != Delivery.BufferMs;
	if (bHole && bScales)
	{
		const FRun Ceiling = Run(Facts, Delivery.InputsMax, Delivery.BufferMaxMs);
		const TSharedPtr<FJsonObject> Top = MakeShared<FJsonObject>();
		Top->SetBoolField(TEXT("exhaustive"), Ceiling.Result.bExhausted);
		Top->SetNumberField(TEXT("inputsPerPacket"), Ceiling.Net.Inputs);
		Top->SetNumberField(TEXT("bufferTicks"), Ceiling.Net.Buffer);
		// One more input per packet per IncreaseTimeInterval at most.
		const IConsoleVariable* Interval = IConsoleManager::Get().FindConsoleVariable(TEXT("np2.Resim.DynamicInputReplicationScaling.IncreaseTimeInterval"));
		Top->SetNumberField(TEXT("secondsToMaxInputs"), (Ceiling.Net.Inputs - Floor.Net.Inputs) * (Interval ? Interval->GetFloat() : 2.0));
		bPersists = Ceiling.Result.Goals[0].bReachable;
		Top->SetBoolField(TEXT("inputHole"), bPersists);
		if (bPersists)
		{
			Top->SetArrayField(TEXT("holeSchedule"), Schedule(Ceiling.Result.Goals[0].Witness, Ceiling.Net, Facts.StepMs));
		}
		Out->SetObjectField(TEXT("ceiling"), Top);
	}
	else
	{
		// Without a hole the scaling never climbs; without scaling the floor is all there is.
		bPersists = bHole && !bScales;
	}
	return Out;
}
} // namespace

TSharedPtr<FJsonObject> CheckDelivery(const FFacts& Facts, TArray<TSharedPtr<FJsonValue>>& Problems)
{
	TArray<FString> Holes, Pasts, Persists;
	bool bHole = false, bPast = false, bPersists = false;
	const TSharedPtr<FJsonObject> Out = CheckOne(Facts, Facts.Delivery, bHole, bPast, bPersists);
	const auto Note = [&](const FString& Where)
	{
		if (bHole) { Holes.Add(Where); }
		if (bPast) { Pasts.Add(Where); }
		if (bPersists) { Persists.Add(Where); }
	};
	Note(TEXT("the project's settings"));
	TArray<TSharedPtr<FJsonValue>> Actors;
	for (const FDelivery& Each : Facts.ActorDeliveries)
	{
		Actors.Add(MakeShared<FJsonValueObject>(CheckOne(Facts, Each, bHole, bPast, bPersists)));
		Note(Each.Actor);
	}
	if (!Actors.IsEmpty())
	{
		Out->SetArrayField(TEXT("actors"), Actors);
	}
	const FString Network = FString::Printf(TEXT("a %.0f ms round trip, %.0f ms of jitter and up to %d packets lost in a row"), Facts.TargetLatencyMs, Facts.JitterMs, FMath::Max(0, Facts.LossBurst));
	McpFindings::Finding(Problems, TEXT("input_hole"), Holes.Num(),
		FString::Printf(TEXT("Under %s, a player's input can miss the server's tick once the network has been quiet (the fewest inputs per packet and the smallest buffer the engine scales down to): the server guesses it, so the player is corrected and resimulates. holeSchedule is the shortest such delivery; the engine then sends more inputs and lengthens the buffer (ceiling says whether that is enough). Raise np2.Resim.DynamicInputReplicationScaling.MinInputs and np2.Resim.DynamicInputBufferScaling.MinBufferTime (np2.Resim.RedundantInputs and np2.TickOffsetBufferTime where scaling is off)."), *Network), Holes);
	McpFindings::Finding(Problems, TEXT("input_hole_persists"), Persists.Num(),
		FString::Printf(TEXT("Under %s, inputs still miss the server's tick with the inputs per packet and the buffer scaled to their caps (or with scaling off): players keep being corrected for as long as the network stays this bad. ceiling.holeSchedule is the shortest such delivery. Raise np2.Resim.DynamicInputReplicationScaling.MaxInputsPercent or np2.Resim.DynamicInputBufferScaling.MaxBufferTime."), *Network), Persists);
	McpFindings::Finding(Problems, TEXT("rewind_past_history"), Pasts.Num(),
		FString::Printf(TEXT("Under %s, the server's correction for a guessed input can reach the client further back than its %d frames of physics history (the client leads by the input buffer as well as the delay): it cannot rewind to it and snaps. pastHistorySchedule is the shortest such delivery. Raise MaxSupportedLatencyPrediction."),
			*Network, HistoryFrames(Facts)), Pasts);
	return Out;
}
} // namespace McpLagComp
