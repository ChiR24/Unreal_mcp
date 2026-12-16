// Copyright (c) 2025 EngineWire Contributors
//
// system_control mine_write_contracts and list_write_contracts (McpWriteContractsHandlers.h); snapshot_objects is in
// McpWriteSnapshot.cpp.

#include "Domains/Debug/WriteContracts/McpWriteContractsHandlers.h"

#include "Domains/Debug/WriteContracts/McpWriteContracts.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "EngineWireWriteContractsSettings.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpWriteContracts
{
TArray<FString> PayloadStrings(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
    TArray<FString> Out;
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    if (Payload.IsValid() && Payload->TryGetArrayField(Field, Items) && Items)
    {
        for (const TSharedPtr<FJsonValue>& Item : *Items)
        {
            FString Text;
            if (Item.IsValid() && Item->TryGetString(Text) && !Text.IsEmpty()) Out.AddUnique(Text);
        }
    }
    return Out;
}

bool HandleMine(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FMineOptions Options;
    Options.Runs = PayloadStrings(Payload, TEXT("runs"));
    Options.ExcludeRuns = PayloadStrings(Payload, TEXT("excludeRuns"));
    Options.Capabilities = PayloadStrings(Payload, TEXT("capabilities"));
    Options.EvaluateRuns = PayloadStrings(Payload, TEXT("evaluateRuns"));
    if (Payload.IsValid()) Payload->TryGetNumberField(TEXT("alpha"), Options.Alpha);
    if (Payload.IsValid()) Payload->TryGetNumberField(TEXT("maxPerCapability"), Options.MaxPerCapability);
    Options.MaxPerCapability = FMath::Clamp(Options.MaxPerCapability, 1, 4096);
    bool bDryRun = false;
    if (Payload.IsValid()) Payload->TryGetBoolField(TEXT("dryRun"), bDryRun);
    TWeakObjectPtr<UEngineWireSubsystem> Weak(&Subsystem);
    // A mine over every trace can outlast a request's lifetime; a registered stop keeps it answering past it, and a
    // cancel ends it between runs and capabilities with nothing written.
    Options.Stop = MakeShared<std::atomic<bool>>(false);
    const bool bLaunched = LaunchMine(Options.Stop, [Weak, RequestId, Socket, Options, bDryRun]() -> TFunction<void()> {
        TMap<FString, TArray<FContract>> Mined;
        FMineReport Report;
        MineTraces(Options, Mined, Report);
        const bool bStopped = Options.Stop->load();
        FString Error = Report.Error;
        const FString Code = Report.ErrorCode.IsEmpty() ? FString(TEXT("WRITE_FAILED")) : Report.ErrorCode;
        const FString Path = ProjectContractsFile();
        const bool bWritten = bStopped || (Error.IsEmpty() && (bDryRun || WriteContractsFile(Path, Mined, Report, Options.Capabilities, Error)));
        return [Weak, RequestId, Socket, Report, Path, bWritten, bDryRun, bStopped, Error, Code]() {
            UEngineWireSubsystem* Bridge = Weak.Get();
            if (!Bridge) return;
            Bridge->ClearAutomationRequestCancellation(RequestId);
            // Back on the game thread after the dispatch ended: the reload and the reply run inside the request's brackets
            // again (principal, change watch, undo block, journal), which a reply sent straight from here would skip.
            Bridge->RunLatentReply(RequestId, TEXT("system_control mine_write_contracts"), [Bridge, RequestId, Socket, Report, Path, bWritten, bDryRun, bStopped, Error, Code]() {
                if (bStopped)
                {
                    Bridge->SendAutomationError(Socket, RequestId, TEXT("The mine was cancelled; nothing was written."), TEXT("CANCELLED"));
                    return;
                }
                if (!bWritten)
                {
                    Bridge->SendAutomationError(Socket, RequestId, Error, Code);
                    return;
                }
                if (!bDryRun) ReloadContracts();
                TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
                MineReportToJson(Report, Data);
                if (!bDryRun) Data->SetStringField(TEXT("path"), Path);
                const FEvaluation& Eval = Report.Evaluation;
                const FString Judged = Eval.Runs.Num() == 0 ? FString() : FString::Printf(TEXT(" Held out %s: %d of %d call(s) break a contract."),
                                                                                       *FString::Join(Eval.Runs, TEXT(", ")), Eval.FlaggedCalls, Eval.Calls);
                const FString Kept = Report.KeptCapabilities == 0 ? FString() : FString::Printf(TEXT(" The contracts of %d other capabilities were kept."), Report.KeptCapabilities);
                Bridge->SendAutomationResponse(Socket, RequestId, true,
                    FString::Printf(TEXT("%d contract(s) mined for %d capabilities from %d observed call(s)%s.%s%s"), Report.Contracts,
                        Report.Capabilities, Report.Lines, bDryRun ? TEXT(" (dry run: nothing written)") : TEXT(""), *Kept, *Judged),
                    Data);
            });
        };
    });
    if (!bLaunched)
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("Another mine is running; try again when it has answered."), TEXT("MINE_RUNNING"));
        return true;
    }
    Subsystem.RegisterAutomationRequestCancellation(RequestId, [Stop = Options.Stop]() { Stop->store(true); });
    return true;
}

bool HandleList(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FString Capability;
    if (Payload.IsValid()) Payload->TryGetStringField(TEXT("capability"), Capability);
    TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
    const UEngineWireWriteContractsSettings* Settings = GetDefault<UEngineWireWriteContractsSettings>();
    Data->SetBoolField(TEXT("tracesOn"), TracesOn());
    Data->SetBoolField(TEXT("checking"), !Settings || Settings->bCheckWriteContracts);
    FString Message;
    if (!Capability.IsEmpty())
    {
        TArray<TSharedPtr<FJsonValue>> Rows;
        for (const FContract& Contract : ContractsOf(Capability))
        {
            TSharedPtr<FJsonObject> Row = ContractToJson(Contract);
            Row->SetStringField(TEXT("states"), DescribeContract(Contract));
            Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        Data->SetArrayField(TEXT("contracts"), Rows);
        Message = FString::Printf(TEXT("%s has %d mined contract(s)."), *Capability, Rows.Num());
    }
    else
    {
        TMap<FString, int32> Counts;
        ContractCounts(Counts);
        Counts.ValueSort([](int32 A, int32 B) { return A > B; });
        TSharedRef<FJsonObject> Rows = MakeShared<FJsonObject>();
        int32 Total = 0;
        for (const auto& Pair : Counts)
        {
            Rows->SetNumberField(Pair.Key, Pair.Value);
            Total += Pair.Value;
        }
        Data->SetObjectField(TEXT("capabilities"), Rows);
        Message = FString::Printf(TEXT("%d mined contract(s) over %d capabilities."), Total, Counts.Num());
    }
    Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Data);
    return true;
}

} // namespace McpWriteContracts
