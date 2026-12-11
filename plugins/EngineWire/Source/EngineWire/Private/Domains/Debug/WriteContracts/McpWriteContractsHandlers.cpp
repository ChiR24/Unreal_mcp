// Copyright (c) 2025 EngineWire Contributors
//
// system_control mine_write_contracts, list_write_contracts and snapshot_objects (McpWriteContractsHandlers.h).

#include "Domains/Debug/WriteContracts/McpWriteContractsHandlers.h"

#include "Algo/AllOf.h"
#include "Async/Async.h"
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
namespace
{
constexpr int32 MaxSnapshotObjects = 64;
constexpr int32 MaxDifferences = 100;

TArray<FString> Strings(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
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

bool IsSnapshotName(const FString& Name)
{
    return !Name.IsEmpty() && Name.Len() <= 64 && Algo::AllOf(Name, [](TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('-') || C == TEXT('_'); });
}

// A reference into the session's transient package names a different object after every start: no difference.
bool SessionOnly(const TSharedPtr<FJsonValue>& Value)
{
    FString Text;
    return Value.IsValid() && Value->TryGetString(Text) && Text.StartsWith(TEXT("/Engine/Transient"));
}

void Compare(const TSharedPtr<FJsonObject>& Then, const TSharedRef<FJsonObject>& Now, TArray<TSharedPtr<FJsonValue>>& Out, int32& OutCount)
{
    for (const auto& Object : Then->Values)
    {
        const TSharedPtr<FJsonObject>* NowObject = nullptr;
        const TSharedPtr<FJsonObject> ThenVars = Object.Value->AsObject()->GetObjectField(TEXT("vars"));
        TSharedPtr<FJsonObject> NowVars;
        if (Now->TryGetObjectField(Object.Key, NowObject) && NowObject) NowVars = (*NowObject)->GetObjectField(TEXT("vars"));
        for (const auto& Var : ThenVars->Values)
        {
            const TSharedPtr<FJsonValue> After = NowVars.IsValid() ? NowVars->TryGetField(Var.Key) : nullptr;
            if ((After.IsValid() && SameValue(Var.Value, After)) || (SessionOnly(Var.Value) && SessionOnly(After)))
            {
                continue;
            }
            ++OutCount;
            if (Out.Num() < MaxDifferences)
            {
                TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetStringField(TEXT("object"), Object.Key);
                Row->SetStringField(TEXT("variable"), Var.Key);
                Row->SetField(TEXT("before"), Var.Value);
                Row->SetField(TEXT("after"), After.IsValid() ? After : MakeShared<FJsonValueString>(NowVars.IsValid() ? TEXT("<missing>") : TEXT("<object not found>")));
                Out.Add(MakeShared<FJsonValueObject>(Row));
            }
        }
    }
}
} // namespace

bool HandleMine(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FMineOptions Options;
    Options.Runs = Strings(Payload, TEXT("runs"));
    Options.ExcludeRuns = Strings(Payload, TEXT("excludeRuns"));
    Options.Capabilities = Strings(Payload, TEXT("capabilities"));
    Options.EvaluateRuns = Strings(Payload, TEXT("evaluateRuns"));
    if (Payload.IsValid()) Payload->TryGetNumberField(TEXT("alpha"), Options.Alpha);
    if (Payload.IsValid()) Payload->TryGetNumberField(TEXT("maxPerCapability"), Options.MaxPerCapability);
    Options.MaxPerCapability = FMath::Clamp(Options.MaxPerCapability, 1, 4096);
    bool bDryRun = false;
    if (Payload.IsValid()) Payload->TryGetBoolField(TEXT("dryRun"), bDryRun);
    TWeakObjectPtr<UEngineWireSubsystem> Weak(&Subsystem);
    // A mine over every trace can outlast a request's lifetime; a registered stop keeps it answering past it, and a
    // cancel ends it between runs and capabilities with nothing written.
    Options.Stop = MakeShared<std::atomic<bool>>(false);
    Subsystem.RegisterAutomationRequestCancellation(RequestId, [Stop = Options.Stop]() { Stop->store(true); });
    // A thread of its own: the mine can take an hour, and a task-graph worker held that long is one the editor lacks.
    Async(EAsyncExecution::Thread, [Weak, RequestId, Socket, Options, bDryRun]() {
        TMap<FString, TArray<FContract>> Mined;
        FMineReport Report;
        MineTraces(Options, Mined, Report);
        const bool bStopped = Options.Stop->load();
        FString Error;
        const FString Path = ProjectContractsFile();
        const bool bWritten = bStopped || bDryRun || WriteContractsFile(Path, Mined, Report, Error);
        AsyncTask(ENamedThreads::GameThread, [Weak, RequestId, Socket, Report, Path, bWritten, bDryRun, bStopped, Error]() {
            UEngineWireSubsystem* Bridge = Weak.Get();
            if (!Bridge) return;
            Bridge->ClearAutomationRequestCancellation(RequestId);
            // Back on the game thread after the dispatch ended: the reload and the reply run inside the request's brackets
            // again (principal, change watch, undo block, journal), which a reply sent straight from here would skip.
            Bridge->RunLatentReply(RequestId, TEXT("system_control mine_write_contracts"), [Bridge, RequestId, Socket, Report, Path, bWritten, bDryRun, bStopped, Error]() {
                if (bStopped)
                {
                    Bridge->SendAutomationError(Socket, RequestId, TEXT("The mine was cancelled; nothing was written."), TEXT("CANCELLED"));
                    return;
                }
                if (!bWritten)
                {
                    Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("WRITE_FAILED"));
                    return;
                }
                if (!bDryRun) ReloadContracts();
                TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
                Data->SetNumberField(TEXT("observations"), Report.Lines);
                Data->SetNumberField(TEXT("samples"), Report.Samples);
                Data->SetNumberField(TEXT("capabilities"), Report.Capabilities);
                Data->SetNumberField(TEXT("contracts"), Report.Contracts);
                TSharedRef<FJsonObject> Kinds = MakeShared<FJsonObject>();
                for (const auto& Pair : Report.ByKind) Kinds->SetNumberField(Pair.Key, Pair.Value);
                Data->SetObjectField(TEXT("byKind"), Kinds);
                TArray<TSharedPtr<FJsonValue>> Runs;
                for (const FString& Run : Report.Runs) Runs.Add(MakeShared<FJsonValueString>(Run));
                Data->SetArrayField(TEXT("runs"), Runs);
                if (!bDryRun) Data->SetStringField(TEXT("path"), Path);
                FString Judged;
                const FEvaluation& Eval = Report.Evaluation;
                if (Eval.Runs.Num() > 0)
                {
                    Data->SetObjectField(TEXT("evaluation"), EvaluationToJson(Eval));
                    Judged = FString::Printf(TEXT(" Held out %s: %d of %d call(s) break a contract."), *FString::Join(Eval.Runs, TEXT(", ")),
                                             Eval.FlaggedCalls, Eval.Calls);
                }
                Bridge->SendAutomationResponse(Socket, RequestId, true,
                    FString::Printf(TEXT("%d contract(s) mined for %d capabilities from %d observed call(s)%s.%s"), Report.Contracts,
                        Report.Capabilities, Report.Lines, bDryRun ? TEXT(" (dry run: nothing written)") : TEXT(""), *Judged),
                    Data);
            });
        });
    });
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

bool HandleSnapshot(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TArray<FString> Names = Strings(Payload, TEXT("objects"));
    FString Name, CompareWith;
    if (Payload.IsValid()) Payload->TryGetStringField(TEXT("name"), Name);
    if (Payload.IsValid()) Payload->TryGetStringField(TEXT("compareWith"), CompareWith);
    if (Names.Num() == 0 || Names.Num() > MaxSnapshotObjects || !IsSnapshotName(Name) || (!CompareWith.IsEmpty() && !IsSnapshotName(CompareWith)))
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("snapshot_objects needs objects (1 to 64 asset paths or actor names) and a name (letters, digits, - and _; compareWith the same)."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    TSharedRef<FJsonObject> Objects = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> NotFound;
    int32 Values = 0;
    for (const FString& ObjectName : Names)
    {
        UObject* Object = ResolveName(ObjectName, {}); // binds only what the caller's paths reach
        if (!Object && ObjectName.StartsWith(TEXT("/")) && McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(ObjectName)))
        {
            Object = LoadObject<UObject>(nullptr, *ObjectName, nullptr, LOAD_NoWarn | LOAD_Quiet); // after a restart nothing is loaded yet
        }
        if (!Object || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object))
        {
            NotFound.Add(MakeShared<FJsonValueString>(ObjectName));
            continue;
        }
        FFlat Flat;
        FlattenObject(Object, Flat, 4000, true);
        Values += Flat.Num();
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("path"), Object->GetPathName());
        Row->SetObjectField(TEXT("vars"), FlatToObject(Flat));
        Objects->SetObjectField(ObjectName, Row);
    }
    const FString Dir = ContractsDir() / TEXT("Snapshots");
    TSharedRef<FJsonObject> Snapshot = MakeShared<FJsonObject>();
    Snapshot->SetStringField(TEXT("name"), Name);
    Snapshot->SetObjectField(TEXT("objects"), Objects);
    FString Text;
    FJsonSerializer::Serialize(Snapshot, TJsonWriterFactory<>::Create(&Text));
    if (!FFileHelper::SaveStringToFile(Text, *(Dir / Name + TEXT(".json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Could not write %s."), *(Dir / Name + TEXT(".json"))), TEXT("WRITE_FAILED"));
        return true;
    }
    TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
    Data->SetNumberField(TEXT("objects"), Objects->Values.Num());
    Data->SetNumberField(TEXT("values"), Values);
    Data->SetArrayField(TEXT("notFound"), NotFound);
    Data->SetStringField(TEXT("path"), Dir / Name + TEXT(".json"));
    FString Message = FString::Printf(TEXT("Snapshot %s: %d object(s), %d saved value(s)."), *Name, Objects->Values.Num(), Values);
    if (!CompareWith.IsEmpty())
    {
        FString ThenText;
        TSharedPtr<FJsonObject> Then;
        if (!FFileHelper::LoadFileToString(ThenText, *(Dir / CompareWith + TEXT(".json"))) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ThenText), Then) || !Then.IsValid() || !Then->HasTypedField<EJson::Object>(TEXT("objects")))
        {
            Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No snapshot named %s to compare with."), *CompareWith), TEXT("NOT_FOUND"));
            return true;
        }
        // The earlier snapshot may be another caller's: its values are read only where this caller's paths reach.
        for (const auto& Row : Then->GetObjectField(TEXT("objects"))->Values)
        {
            const TSharedPtr<FJsonObject> Stored = Row.Value.IsValid() ? Row.Value->AsObject() : nullptr;
            FString Path;
            if (!Stored.IsValid() || !Stored->TryGetStringField(TEXT("path"), Path) ||
                !McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(Path)))
            {
                Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Snapshot %s holds objects outside the paths this caller may read."), *CompareWith), TEXT("PATH_NOT_PERMITTED"));
                return true;
            }
        }
        TArray<TSharedPtr<FJsonValue>> Differences;
        int32 Count = 0;
        Compare(Then->GetObjectField(TEXT("objects")), Objects, Differences, Count);
        Data->SetArrayField(TEXT("differences"), Differences);
        Data->SetNumberField(TEXT("differenceCount"), Count);
        Data->SetBoolField(TEXT("unchanged"), Count == 0);
        Message += Count == 0 ? FString::Printf(TEXT(" Same as %s."), *CompareWith)
                              : FString::Printf(TEXT(" %d value(s) differ from %s."), Count, *CompareWith);
    }
    Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Data);
    return true;
}
} // namespace McpWriteContracts
