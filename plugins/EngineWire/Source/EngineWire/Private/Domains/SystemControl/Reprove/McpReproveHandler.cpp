// Copyright (c) 2025 EngineWire Contributors
//
// system_control reprove (McpReprove.h). Each caller's audits keep their last run (the journal's sequence then, the
// files' fingerprint, the findings); a reprove runs again only those a change since touched and answers each with the
// findings that are new and the ones that went. Kept in memory: an editor restart runs everything once again. An audit
// that answers on a later tick is collected by the caller's next reprove, timed to when its reply came; one that has not
// answered within MaxAwaitSeconds never will (its handler failed without a reply, or its socket went) and is failed.

#include "Domains/SystemControl/Reprove/McpReprove.h"
#include "Domains/SystemControl/Reprove/McpReproveStore.h"

#include "Algo/AnyOf.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpReprove
{
namespace
{
constexpr int32 MaxRowsShown = 50;
constexpr double MaxAwaitSeconds = 30.0 * 60.0;

struct FPending
{
	FString Identity;
	FString Key;
	FAuditRun Run;
	uint64 Seq = 0;
	FString Print;
	TArray<FString> Before;
	bool bBefore = false;
};

TMap<FString, FPending>& Pending()
{
	static TMap<FString, FPending> All;
	return All;
}

TArray<TSharedPtr<FJsonValue>> RowsJson(const TArray<FString>& Rows)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (int32 At = 0; At < Rows.Num() && At < MaxRowsShown; ++At)
	{
		TSharedPtr<FJsonValue> Row;
		Out.Add(FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Rows[At]), Row) && Row.IsValid() ? Row : MakeShared<FJsonValueString>(Rows[At]));
	}
	return Out;
}

// What the run found that the one before did not, and what it no longer finds (each row counted as often as it occurs).
void Compare(const TArray<FString>& Before, const TArray<FString>& Now, TSharedPtr<FJsonObject>& Out)
{
	TArray<FString> Left = Before, Added;
	for (const FString& Row : Now)
	{
		if (Left.RemoveSingle(Row) == 0)
		{
			Added.Add(Row);
		}
	}
	Out->SetNumberField(TEXT("newCount"), Added.Num());
	Out->SetNumberField(TEXT("resolvedCount"), Left.Num());
	Out->SetArrayField(TEXT("new"), RowsJson(Added));
	Out->SetArrayField(TEXT("resolved"), RowsJson(Left));
}

// A finished run: its row in the reply, and its baseline when it succeeded.
TSharedPtr<FJsonObject> Finish(FPending& Done)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("capability"), Done.Run.Capability);
	Out->SetNumberField(TEXT("ms"), FMath::RoundToDouble(Done.Run.Ms * 10.0) / 10.0);
	if (!Done.Run.bSuccess)
	{
		Out->SetStringField(TEXT("status"), TEXT("failed"));
		Out->SetStringField(TEXT("errorCode"), Done.Run.ErrorCode);
		Out->SetStringField(TEXT("error"), Done.Run.Message);
		return Out;
	}
	const TArray<FString> Rows = Findings(Done.Run.Result);
	Out->SetStringField(TEXT("status"), TEXT("reran"));
	Out->SetNumberField(TEXT("findings"), Rows.Num());
	if (Done.bBefore)
	{
		Compare(Done.Before, Rows, Out);
	}
	FBaseline& Base = Baselines().FindOrAdd(Done.Identity).FindOrAdd(Done.Key);
	Base.Capability = Done.Run.Capability;
	Base.Params = Done.Run.Params;
	Base.Seq = Done.Seq;
	Base.Print = Done.Print;
	Base.Rows = Rows;
	Base.Ms = Done.Run.Ms;
	return Out;
}

TSharedPtr<FJsonObject> Row(const FString& Capability, const TCHAR* Status, const FString& Why)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("capability"), Capability);
	Out->SetStringField(TEXT("status"), Status);
	Out->SetStringField(TEXT("why"), Why);
	return Out;
}

} // namespace

bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FMcpCapabilityPrincipal Principal;
	if (!McpPrequeueGate::FindRequestPrincipal(RequestId, Principal))
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("reprove runs audits as its caller, and this request has no caller on record."), TEXT("NO_PRINCIPAL"));
		return true;
	}
	bool bForce = false;
	if (Payload.IsValid())
	{
		Payload->TryGetBoolField(TEXT("force"), bForce);
	}
	TArray<TSharedPtr<FJsonValue>> Rows;
	int32 Reran = 0, Reused = 0, Deferred = 0, Failed = 0;
	double MsRun = 0, MsSaved = 0;
	// Audits an earlier reprove left answering on a later tick: collected once they answered, failed once they cannot.
	TSet<FString> Done;
	for (auto It = Pending().CreateIterator(); It; ++It)
	{
		FPending& Waiting = It.Value();
		if (Waiting.Identity != Principal.Identity)
		{
			continue;
		}
		TSharedPtr<FJsonObject> Out;
		if (Collect(It.Key(), Waiting.Run))
		{
			Out = Finish(Waiting);
			Out->SetStringField(TEXT("why"), TEXT("collected: it answered after the reprove that started it"));
			(Waiting.Run.bSuccess ? Reran : Failed)++;
		}
		else if (FPlatformTime::Seconds() - Waiting.Run.StartSeconds > MaxAwaitSeconds)
		{
			// Given up: a reply it still sends ends the call then, unread, and its caller with it (kept till then for
			// the work it does on the way).
			if (FMcpResponseCaptureRegistry::Get().Abandon(It.Key()))
			{
				McpPrequeueGate::ForgetRequestPrincipal(It.Key());
			}
			Out = Row(Waiting.Run.Capability, TEXT("failed"), TEXT("it was deferred and never answered"));
			Out->SetStringField(TEXT("errorCode"), TEXT("NO_REPLY"));
			Out->SetStringField(TEXT("error"), FString::Printf(TEXT("no reply within %.0f minutes of the reprove that started it; the next reprove runs it again"), MaxAwaitSeconds / 60.0));
			Done.Add(Waiting.Key);
			++Failed;
		}
		else
		{
			continue;
		}
		Out->SetObjectField(TEXT("params"), Waiting.Run.Params);
		Rows.Add(MakeShared<FJsonValueObject>(Out));
		It.RemoveCurrent();
	}
	TMap<uint64, FChangeSet> ChangesFrom;
	FReach Reach;
	const TArray<FWanted> Calls = Wanted(Principal.Identity, Payload);
	for (int32 At = 0; At < Calls.Num(); ++At)
	{
		FPending Run;
		Run.Identity = Principal.Identity;
		Run.Run.Capability = Calls[At].Capability;
		Run.Run.Params = Calls[At].Params;
		const FString Refused = Prepare(Subsystem, Principal, Run.Run);
		Run.Key = Run.Run.Capability + TEXT("|") + Canonical(Run.Run.Params);
		const bool bAwaited = Algo::AnyOf(Pending(), [&](const TPair<FString, FPending>& Each) { return Each.Value.Identity == Run.Identity && Each.Value.Key == Run.Key; });
		if (Done.Contains(Run.Key))
		{
			continue;
		}
		Done.Add(Run.Key);
		if (bAwaited)
		{
			TSharedPtr<FJsonObject> Out = Row(Run.Run.Capability, TEXT("deferred"), TEXT("an earlier reprove started it and it has not answered yet; the next reprove collects it"));
			Out->SetObjectField(TEXT("params"), Calls[At].Params);
			Rows.Add(MakeShared<FJsonValueObject>(Out));
			++Deferred;
			continue;
		}
		if (!Refused.IsEmpty())
		{
			TSharedPtr<FJsonObject> Out = Row(Run.Run.Capability, TEXT("failed"), TEXT("refused before it ran"));
			Out->SetStringField(TEXT("errorCode"), Run.Run.ErrorCode);
			Out->SetStringField(TEXT("error"), Refused);
			Out->SetObjectField(TEXT("params"), Run.Run.Params);
			Rows.Add(MakeShared<FJsonValueObject>(Out));
			++Failed;
			continue;
		}
		const FFootprint& Footprint = *FindFootprint(Run.Run.Action);
		const TMap<FString, FBaseline>* Mine = Baselines().Find(Principal.Identity);
		const FBaseline* Base = Mine ? Mine->Find(Run.Key) : nullptr;
		Run.Print = FilesPrint(Footprint);
		FString Why = bForce ? FString(TEXT("force")) : Base ? FString() : FString(TEXT("no earlier reprove of it to compare with"));
		if (Why.IsEmpty())
		{
			if (!ChangesFrom.Contains(Base->Seq))
			{
				ChangesSince(Base->Seq, ChangesFrom.Add(Base->Seq), Principal.AllowedPathPrefixes);
			}
			Why = Touched(Footprint, Run.Run.Params, ChangesFrom[Base->Seq], Reach);
			if (Why.IsEmpty() && Base->Print != Run.Print)
			{
				Why = FString::Printf(TEXT("files it reads changed (%s)"), *FString::Join(Footprint.Files, TEXT(", ")));
			}
		}
		if (Why.IsEmpty())
		{
			TSharedPtr<FJsonObject> Out = Row(Run.Run.Capability, TEXT("reused"), TEXT("no change since its last run touched what it reads"));
			Out->SetNumberField(TEXT("findings"), Base->Rows.Num());
			Out->SetObjectField(TEXT("params"), Run.Run.Params);
			Rows.Add(MakeShared<FJsonValueObject>(Out));
			MsSaved += Base->Ms;
			++Reused;
			continue;
		}
		Run.bBefore = Base != nullptr || Calls[At].bBefore;
		Run.Before = Base ? Base->Rows : Calls[At].Before;
		Run.Seq = McpChangeJournal::JournalState().Seq;
		// From here a held caller's reach keeps which of its own rows a full journal drops (ChangesSince's bLost).
		McpChangeJournal::DroppedFor(Principal.AllowedPathPrefixes);
		const FString StepId = FString::Printf(TEXT("%s#audit%d"), *RequestId, At + 1);
		Dispatch(Subsystem, Principal, StepId, Socket, Run.Run);
		TSharedPtr<FJsonObject> Out;
		if (Run.Run.bPending)
		{
			Out = Row(Run.Run.Capability, TEXT("deferred"), Why + TEXT("; it answers on a later tick, and the next reprove collects it"));
			Pending().Add(StepId, MoveTemp(Run));
			++Deferred;
		}
		else
		{
			Out = Finish(Run);
			Out->SetStringField(TEXT("why"), Why);
			MsRun += Run.Run.Ms;
			(Run.Run.bSuccess ? Reran : Failed)++;
		}
		Out->SetObjectField(TEXT("params"), Calls[At].Params);
		Rows.Add(MakeShared<FJsonValueObject>(Out));
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetArrayField(TEXT("audits"), Rows);
	Out->SetNumberField(TEXT("reran"), Reran);
	Out->SetNumberField(TEXT("reused"), Reused);
	Out->SetNumberField(TEXT("deferred"), Deferred);
	Out->SetNumberField(TEXT("failed"), Failed);
	Out->SetNumberField(TEXT("msRun"), FMath::RoundToDouble(MsRun));
	Out->SetNumberField(TEXT("msSaved"), FMath::RoundToDouble(MsSaved));
	// The change number counts every caller's changes: a caller held to paths is not told it.
	if (!Principal.IsPathRestricted())
	{
		Out->SetNumberField(TEXT("journalSeq"), static_cast<double>(McpChangeJournal::JournalState().Seq));
	}
	const FString Message = Rows.IsEmpty() ? FString(TEXT("No audits to reprove: name them in audits, or run one first."))
		: FString::Printf(TEXT("%d audit(s) run again, %d reused, %d deferred, %d failed."), Reran, Reused, Deferred, Failed);
	Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Out);
	return true;
}
} // namespace McpReprove
