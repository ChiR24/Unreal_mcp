// Copyright (c) 2025 EngineWire Contributors
//
// Mining (McpWriteMine.h): read the trace runs, group the samples by capability and scope, mine each scope whole and
// then split on the request's own conditions (a field sent or not, a flag or a short choice of values), keep a guarded
// contract only where the unguarded one does not hold, suppress what a stronger contract implies or a simpler path to
// the same object already states, and rank.

#include "Domains/Debug/WriteContracts/McpWriteMine.h"

#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpWriteContracts
{
namespace
{
constexpr int32 MaxGuards = 24;
constexpr int32 MaxGuardValues = 4;

FString Identity(const FContract& C)
{
    FString Value;
    if (C.Value.IsValid()) { const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Value); FJsonSerializer::Serialize(C.Value, FString(), W); }
    return FString::Printf(TEXT("%s|%s|%s|%s|%s|%g|%g"), *C.Scope, *C.Kind, *C.Var, *C.Other, *Value, C.A, C.B);
}

// The request's own conditions over a scope's samples: each field some samples send and others do not, and each field
// with two to four values (a flag, a short choice).
void Guards(const TArray<const FStoredSample*>& Samples, TArray<TPair<FString, TSharedPtr<FJsonValue>>>& Out)
{
    TMap<FString, int32> Present;
    TMap<FString, TMap<FString, TSharedPtr<FJsonValue>>> Values;
    for (const FStoredSample* Sample : Samples)
    {
        for (const auto& Pair : Sample->Vars)
        {
            if (!Pair.Key.StartsWith(TEXT("in.")) || !Pair.Value.IsValid()) continue;
            Present.FindOrAdd(Pair.Key)++;
            FString Text;
            bool bBool = false;
            if (Pair.Value->TryGetString(Text) || Pair.Value->TryGetBool(bBool))
            {
                Values.FindOrAdd(Pair.Key).Add(Text.IsEmpty() ? LexToString(bBool) : Text, Pair.Value);
            }
        }
    }
    for (const auto& Pair : Present)
    {
        if (Pair.Value < Samples.Num() && Out.Num() < MaxGuards) Out.Emplace(Pair.Key, nullptr);
    }
    for (const auto& Pair : Values)
    {
        if (Pair.Value.Num() < 2 || Pair.Value.Num() > MaxGuardValues) continue;
        for (const auto& Value : Pair.Value)
        {
            if (Out.Num() < MaxGuards) Out.Emplace(Pair.Key, Value.Value);
        }
    }
}

bool Implied(const FContract& C, const TArray<FContract>& All)
{
    const auto Same = [&C](const FContract& O) { return &O != &C && O.Var == C.Var && O.Scope == C.Scope; };
    // A non-null is implied by a constant or a read-back of the same variable.
    if (C.Kind == TEXT("nonNull"))
    {
        return All.ContainsByPredicate([&](const FContract& O) { return Same(O) && (O.Kind == TEXT("const") || O.Kind == TEXT("equal")); });
    }
    // y = 1 * x + 0 is the read-back y = x.
    if (C.Kind == TEXT("linear") && C.A == 1 && C.B == 0)
    {
        return All.ContainsByPredicate([&](const FContract& O) { return Same(O) && O.Kind == TEXT("equal") && O.Other == C.Other && O.Guard == C.Guard; });
    }
    // A constant over a value that reads a request value back (unguarded) is that request value's constancy over the
    // calls that held it (every coloured button sent one child), not something the call keeps: the relation says it.
    if (C.Kind == TEXT("const"))
    {
        return All.ContainsByPredicate([&](const FContract& O) {
            return Same(O) && O.Guard.IsEmpty() && (O.Kind == TEXT("equal") || O.Kind == TEXT("linear")) && O.Other.StartsWith(TEXT("in.")); });
    }
    return false;
}

void MineCapability(const Mining::FScopes& Scopes, const FMineOptions& Options, TArray<FContract>& Out)
{
    for (const auto& Pair : Scopes)
    {
        TArray<const FStoredSample*> Samples;
        for (const FStoredSample& Sample : Pair.Value) Samples.Add(&Sample);
        TArray<FContract> Whole;
        MineScope(Pair.Key, Samples, Options.Alpha, Whole);
        TSet<FString> Known;
        for (const FContract& C : Whole) Known.Add(Identity(C));
        TArray<TPair<FString, TSharedPtr<FJsonValue>>> Conditions;
        Guards(Samples, Conditions);
        for (const TPair<FString, TSharedPtr<FJsonValue>>& Condition : Conditions)
        {
            TArray<const FStoredSample*> Subset;
            for (const FStoredSample* Sample : Samples)
            {
                const TSharedPtr<FJsonValue>* Value = Sample->Get(Condition.Key);
                if (Value && (!Condition.Value.IsValid() || SameValue(*Value, Condition.Value))) Subset.Add(Sample);
            }
            TArray<FContract> Split;
            MineScope(Pair.Key, Subset, Options.Alpha, Split);
            for (FContract& C : Split)
            {
                const FString Id = Identity(C);
                if (!Known.Contains(Id) && C.Var != Condition.Key && C.Other != Condition.Key)
                {
                    Known.Add(Id); // the first condition that supports it is the widest: fields first, then values
                    C.Guard = Condition.Key;
                    C.GuardValue = Condition.Value;
                    Whole.Add(MoveTemp(C));
                }
            }
        }
        const TSet<FString> Aliases = Mining::Aliases(Samples);
        TBitArray<> Keep(false, Whole.Num()); // decided over the whole list before any is moved out of it
        for (int32 Index = 0; Index < Whole.Num(); ++Index) Keep[Index] = !Implied(Whole[Index], Whole) && !Aliases.Contains(Whole[Index].Var);
        for (int32 Index = 0; Index < Whole.Num(); ++Index)
        {
            if (Keep[Index]) Out.Add(MoveTemp(Whole[Index]));
        }
    }
    // A relation to what the request sent says what the call did; a constant over an object's state is the weakest
    // evidence of the call's own effect. When the list is full, the relations stay first.
    const auto Tier = [](const FContract& C) { return C.Kind == TEXT("equal") || C.Kind == TEXT("linear") || C.Kind == TEXT("shape") ? 0 : C.Kind == TEXT("const") ? 2 : 1; };
    Out.Sort([&Tier](const FContract& A, const FContract& B) {
        return Tier(A) != Tier(B) ? Tier(A) < Tier(B) : A.Chance != B.Chance ? A.Chance < B.Chance : A.Samples > B.Samples; });
    if (Out.Num() > Options.MaxPerCapability) Out.SetNum(Options.MaxPerCapability);
    TMap<FString, TArray<FString>> Fields;
    for (FContract& C : Out)
    {
        TArray<const FStoredSample*> Samples;
        for (const FStoredSample& Sample : Scopes[C.Scope]) Samples.Add(&Sample);
        if (!Fields.Contains(C.Scope)) Fields.Add(C.Scope, Mining::Categorical(Samples));
        Mining::AssignDomain(Fields[C.Scope], Samples, C);
    }
}
} // namespace

void MineTraces(const FMineOptions& Options, TMap<FString, TArray<FContract>>& Out, FMineReport& Report)
{
    const FString Root = ContractsDir() / TEXT("Traces");
    TMap<FString, FFlat> Classes;
    Mining::LoadClasses(Root / TEXT("classes.jsonl"), Classes);
    TArray<FString> Runs;
    IFileManager::Get().FindFiles(Runs, *(Root / TEXT("*")), false, true);
    Runs.Sort();
    TMap<FString, Mining::FScopes> ByCapability;
    TMap<FString, Mining::FScopes> HeldOut;
    FMineReport HeldOutRead;
    const auto Stopped = [&Options]() { return Options.Stop.IsValid() && Options.Stop->load(); };
    for (const FString& Run : Runs)
    {
        if (Stopped()) return;
        if (Options.EvaluateRuns.Contains(Run))
        {
            Report.Evaluation.Runs.Add(Run);
            Mining::LoadRun(Run, Root / Run, Classes, Options, HeldOut, HeldOutRead);
            continue;
        }
        if ((Options.Runs.Num() > 0 && !Options.Runs.Contains(Run)) || Options.ExcludeRuns.Contains(Run)) continue;
        Report.Runs.Add(Run);
        Mining::LoadRun(Run, Root / Run, Classes, Options, ByCapability, Report);
    }
    Mining::DropCensoredFrames(ByCapability);
    // Capabilities are mined apart from each other (Daikon's program points are independent), one per worker.
    TArray<const TPair<FString, Mining::FScopes>*> Work;
    for (const auto& Pair : ByCapability) Work.Add(&Pair);
    TArray<TArray<FContract>> Mined;
    Mined.SetNum(Work.Num());
    ParallelFor(Work.Num(), [&Work, &Mined, &Options, &Stopped](int32 Index) {
        if (!Stopped()) MineCapability(Work[Index]->Value, Options, Mined[Index]);
    }, EParallelForFlags::BackgroundPriority); // the editor's own work comes first
    if (Stopped()) return;
    for (int32 Index = 0; Index < Work.Num(); ++Index)
    {
        TArray<FContract>& Contracts = Mined[Index];
        if (Contracts.Num() == 0) continue;
        ++Report.Capabilities;
        Report.Contracts += Contracts.Num();
        for (const FContract& C : Contracts) Report.ByKind.FindOrAdd(C.Kind)++;
        Out.Add(Work[Index]->Key, MoveTemp(Contracts));
    }
    Mining::Evaluate(HeldOut, Out, Report.Evaluation);
}

bool WriteContractsFile(const FString& Path, const TMap<FString, TArray<FContract>>& Contracts, const FMineReport& Report, FString& OutError)
{
    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("version"), 1);
    TSharedRef<FJsonObject> Mined = MakeShared<FJsonObject>();
    Mined->SetNumberField(TEXT("observations"), Report.Lines);
    Mined->SetNumberField(TEXT("samples"), Report.Samples);
    TArray<TSharedPtr<FJsonValue>> Runs;
    for (const FString& Run : Report.Runs) Runs.Add(MakeShared<FJsonValueString>(Run));
    Mined->SetArrayField(TEXT("runs"), Runs);
    Mined->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
    Root->SetObjectField(TEXT("minedFrom"), Mined);
    TSharedRef<FJsonObject> Capabilities = MakeShared<FJsonObject>();
    TArray<FString> Names;
    Contracts.GetKeys(Names);
    Names.Sort();
    for (const FString& Name : Names)
    {
        TArray<TSharedPtr<FJsonValue>> List;
        for (const FContract& C : Contracts[Name]) List.Add(MakeShared<FJsonValueObject>(ContractToJson(C)));
        Capabilities->SetArrayField(Name, List);
    }
    Root->SetObjectField(TEXT("capabilities"), Capabilities);
    FString Text;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
    if (!FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        OutError = FString::Printf(TEXT("Could not write %s."), *Path);
        return false;
    }
    return true;
}
} // namespace McpWriteContracts
