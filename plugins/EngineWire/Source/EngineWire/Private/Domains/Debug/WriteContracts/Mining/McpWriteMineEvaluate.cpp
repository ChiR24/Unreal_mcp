// Copyright (c) 2025 EngineWire Contributors
//
// Held-out judging (McpWriteMine.h): the runs left out of the mining are judged with what was mined, sample by sample,
// as the reply funnel judges a live call. A clean run gives the false-alarm rate, a broken build's run what is caught.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Serialization/JsonSerializer.h"

namespace McpWriteContracts
{
namespace Mining
{
// Judges every held-out sample with its capability's contracts of its scope; a call is flagged when any of its scopes
// breaks one, as the reply funnel turns that call into CONTRACT_VIOLATED. A contract counts each call it fails once, however
// many of the call's scopes fail it and whatever other contracts the call fails.
void Evaluate(const TMap<FString, FScopes>& HeldOut, const TMap<FString, TArray<FContract>>& Mined, FEvaluation& Out)
{
    TMap<FString, int32> FiredAt; // capability + contract text -> index in Out.Fired
    TSet<TPair<int32, int32>> FiredCalls; // index in Out.Fired, call
    for (const auto& Capability : HeldOut)
    {
        const TArray<FContract>* Contracts = Mined.Find(Capability.Key);
        TSet<int32> Calls, Flagged;
        TMap<int32, FString> RunOf;
        for (const auto& Scope : Capability.Value)
        {
            for (const FStoredSample& Sample : Scope.Value)
            {
                Calls.Add(Sample.Call);
                RunOf.Add(Sample.Call, Sample.Run);
                for (int32 Index = 0; Contracts && Index < Contracts->Num(); ++Index)
                {
                    const FContract& Contract = (*Contracts)[Index];
                    TSharedPtr<FJsonValue> Actual;
                    if (Contract.Scope != Scope.Key ||
                        HoldsWith(Contract, [&Sample](const FString& Name) { return Sample.Get(Name); }, &Actual) != EHolds::No)
                    {
                        continue;
                    }
                    Flagged.Add(Sample.Call);
                    const FString States = DescribeContract(Contract);
                    const FString Id = Capability.Key + TEXT("\n") + States;
                    int32* At = FiredAt.Find(Id);
                    if (!At)
                    {
                        At = &FiredAt.Add(Id, Out.Fired.Num());
                        FEvaluation::FFired& Fired = Out.Fired.AddDefaulted_GetRef();
                        Fired.Capability = Capability.Key;
                        Fired.States = States;
                    }
                    FEvaluation::FFired& Fired = Out.Fired[*At];
                    bool bCounted = false;
                    FiredCalls.Add(TPair<int32, int32>(*At, Sample.Call), &bCounted);
                    Fired.Calls += bCounted ? 0 : 1;
                    FString Shown;
                    if (Actual.IsValid()) FJsonSerializer::Serialize(Actual, FString(), TJsonWriterFactory<>::Create(&Shown));
                    if (Fired.Examples.Num() < 3)
                    {
                        Fired.Examples.Add(FString::Printf(TEXT("%s call %d: read %s"), *Sample.Run, Sample.Call, Shown.IsEmpty() ? TEXT("nothing") : *Shown));
                    }
                }
            }
        }
        for (const int32 Call : Contracts ? Calls : TSet<int32>())
        {
            TPair<int32, int32>& Run = Out.ByRun.FindOrAdd(RunOf[Call]);
            ++Run.Key;
            Run.Value += Flagged.Contains(Call) ? 1 : 0;
        }
        if (!Contracts)
        {
            Out.Unjudged += Calls.Num();
            continue;
        }
        Out.Calls += Calls.Num();
        Out.FlaggedCalls += Flagged.Num();
        Out.ByCapability.Add(Capability.Key, TPair<int32, int32>(Calls.Num(), Flagged.Num()));
    }
    Out.Fired.Sort([](const FEvaluation::FFired& A, const FEvaluation::FFired& B) { return A.Calls > B.Calls; });
}
} // namespace Mining

TSharedRef<FJsonObject> EvaluationToJson(const FEvaluation& Eval)
{
    TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
    Json->SetArrayField(TEXT("runs"), McpHandlerUtils::ToJsonStringArray(Eval.Runs));
    Json->SetNumberField(TEXT("calls"), Eval.Calls);
    Json->SetNumberField(TEXT("flaggedCalls"), Eval.FlaggedCalls);
    Json->SetNumberField(TEXT("flaggedRate"), Eval.Calls > 0 ? static_cast<double>(Eval.FlaggedCalls) / Eval.Calls : 0.0);
    Json->SetNumberField(TEXT("unjudgedCalls"), Eval.Unjudged);
    TSharedRef<FJsonObject> By = MakeShared<FJsonObject>();
    for (const auto& Pair : Eval.ByCapability)
    {
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("calls"), Pair.Value.Key);
        Row->SetNumberField(TEXT("flagged"), Pair.Value.Value);
        By->SetObjectField(Pair.Key, Row);
    }
    Json->SetObjectField(TEXT("byCapability"), By);
    TSharedRef<FJsonObject> Runs = MakeShared<FJsonObject>();
    for (const auto& Pair : Eval.ByRun)
    {
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("calls"), Pair.Value.Key);
        Row->SetNumberField(TEXT("flagged"), Pair.Value.Value);
        Runs->SetObjectField(Pair.Key, Row);
    }
    Json->SetObjectField(TEXT("byRun"), Runs);
    TArray<TSharedPtr<FJsonValue>> Fired;
    for (int32 Index = 0; Index < Eval.Fired.Num() && Index < 50; ++Index)
    {
        const FEvaluation::FFired& F = Eval.Fired[Index];
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("capability"), F.Capability);
        Row->SetStringField(TEXT("states"), F.States);
        Row->SetNumberField(TEXT("calls"), F.Calls);
        Row->SetArrayField(TEXT("examples"), McpHandlerUtils::ToJsonStringArray(F.Examples));
        Fired.Add(MakeShared<FJsonValueObject>(Row));
    }
    Json->SetArrayField(TEXT("fired"), Fired);
    return Json;
}

void MineReportToJson(const FMineReport& Report, const TSharedPtr<FJsonObject>& Out)
{
    Out->SetNumberField(TEXT("observations"), Report.Lines);
    Out->SetNumberField(TEXT("samples"), Report.Samples);
    Out->SetNumberField(TEXT("capabilities"), Report.Capabilities);
    Out->SetNumberField(TEXT("contracts"), Report.Contracts);
    if (Report.KeptCapabilities > 0) Out->SetNumberField(TEXT("keptCapabilities"), Report.KeptCapabilities);
    TSharedRef<FJsonObject> Kinds = MakeShared<FJsonObject>();
    for (const auto& Pair : Report.ByKind) Kinds->SetNumberField(Pair.Key, Pair.Value);
    Out->SetObjectField(TEXT("byKind"), Kinds);
    Out->SetArrayField(TEXT("runs"), McpHandlerUtils::ToJsonStringArray(Report.Runs));
    if (Report.Evaluation.Runs.Num() > 0) Out->SetObjectField(TEXT("evaluation"), EvaluationToJson(Report.Evaluation));
}
} // namespace McpWriteContracts
