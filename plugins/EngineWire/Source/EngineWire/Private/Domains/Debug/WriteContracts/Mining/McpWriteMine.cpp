// Copyright (c) 2025 EngineWire Contributors
//
// Mining (McpWriteMine.h): read the trace runs, group the samples by capability and scope, mine each scope whole and
// then split on the request's own conditions (a field sent or not, a flag or a short choice of values), keep a guarded
// contract only where the unguarded one does not hold, suppress what a stronger contract implies or a simpler path to
// the same object already states, and rank.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"

#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#include "Algo/AnyOf.h"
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
FString Identity(const FContract& C)
{
    FString Value;
    if (C.Value.IsValid()) { const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Value); FJsonSerializer::Serialize(C.Value, FString(), W); }
    return FString::Printf(TEXT("%s|%s|%s|%s|%s|%g|%g"), *C.Scope, *C.Kind, *C.Var, *C.Other, *Value, C.A, C.B);
}
} // namespace

namespace Mining
{
bool NotSentCovers(const FString& Guard, const TSharedPtr<FJsonValue>& Value, const FString& Other)
{
    if (Guard.IsEmpty() || !Value.IsValid() || Value->Type != EJson::Null) return false;
    TArray<FString> Fields;
    Guard.ParseIntoArray(Fields, GuardSeparator);
    return Algo::AnyOf(Fields, [&Other](const FString& Field) {
        // The field itself, an element or member of it, or (for a field of a request object: in.tree.slot.anchors#)
        // another field of that object: the guard names one field per object for all of the object's fields.
        FString Bare = Field;
        Bare.RemoveFromEnd(TEXT("#"));
        if (Other == Bare || Other.StartsWith(Bare + TEXT("[")) || Other.StartsWith(Bare + TEXT("."))) return true;
        const auto ObjectOf = [](const FString& Name) { int32 Dot = INDEX_NONE; return Name.FindLastChar(TEXT('.'), Dot) ? Name.Left(Dot) : FString(); };
        const FString Object = ObjectOf(Bare);
        return Object.Contains(TEXT(".")) && Object == ObjectOf(Other);
    });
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
    // Not where the constant holds only while that request value is not sent (the panel fills the canvas when no slot
    // anchors are given): there the relation has nothing to read back and the constant is what the call does.
    if (C.Kind == TEXT("const"))
    {
        return All.ContainsByPredicate([&](const FContract& O) {
            return Same(O) && O.Guard.IsEmpty() && (O.Kind == TEXT("equal") || O.Kind == TEXT("linear")) && O.Other.StartsWith(TEXT("in.")) &&
                   !NotSentCovers(C.Guard, C.GuardValue, O.Other) && !NotSentCovers(C.AndGuard, C.AndGuardValue, O.Other); });
    }
    return false;
}
} // namespace Mining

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
        Mining::Guards(Samples, Conditions);
        for (const TPair<FString, TSharedPtr<FJsonValue>>& Condition : Conditions)
        {
            TArray<const FStoredSample*> Subset;
            for (const FStoredSample* Sample : Samples)
            {
                if (ConditionHolds(Condition.Key, Condition.Value, [Sample](const FString& Name) { return Sample->Get(Name); })) Subset.Add(Sample);
            }
            TArray<FContract> Split;
            MineScope(Pair.Key, Subset, Options.Alpha, Split);
            for (FContract& C : Split)
            {
                const FString Id = Identity(C);
                // A claim the slice already holds to two conditions (Explain) would lose one to a third: not kept.
                if (!Known.Contains(Id) && C.Var != Condition.Key && C.Other != Condition.Key && C.AndGuard.IsEmpty())
                {
                    Known.Add(Id); // the first condition that supports it is the widest: fields first, then values
                    // A claim the slice itself guarded (a constant with exceptions, Explain) holds where both do.
                    C.AndGuard = C.Guard;
                    C.AndGuardValue = C.GuardValue;
                    C.Guard = Condition.Key;
                    C.GuardValue = Condition.Value;
                    Whole.Add(MoveTemp(C));
                }
            }
        }
        const TSet<FString> Aliases = Mining::Aliases(Samples);
        const TBitArray<> Twice = Mining::SameObjectTwice(Whole, Samples);
        TBitArray<> Keep(false, Whole.Num()); // decided over the whole list before any is moved out of it
        for (int32 Index = 0; Index < Whole.Num(); ++Index)
        {
            Keep[Index] = !Twice[Index] && !Mining::Implied(Whole[Index], Whole) && !Aliases.Contains(Whole[Index].Var) && !Mining::SamePackageReference(Whole[Index], Samples);
        }
        for (int32 Index = 0; Index < Whole.Num(); ++Index)
        {
            if (Keep[Index]) Out.Add(MoveTemp(Whole[Index]));
        }
    }
    // When the list is full the claims least likely to hold by coincidence stay, whatever their kind: every kind's
    // chance is the same test (the probability its samples agree at random), so a guarded constant over many calls
    // outranks a read-back two fixtures happen to share. Between equal chances a relation to what the request sent says
    // more of what the call did than a constant over an object's state.
    const auto Tier = [](const FContract& C) { return C.Kind == TEXT("equal") || C.Kind == TEXT("linear") || C.Kind == TEXT("shape") ? 0 : C.Kind == TEXT("const") ? 2 : 1; };
    Out.Sort([&Tier](const FContract& A, const FContract& B) {
        return A.Chance != B.Chance ? A.Chance < B.Chance : Tier(A) != Tier(B) ? Tier(A) < Tier(B) : A.Samples > B.Samples; });
    // Each scope is a program point of its own (the request, each child of a tree): the list is shared among them in
    // turn, so one scope's many restatements per child do not crowd out another's claims.
    if (Out.Num() > Options.MaxPerCapability)
    {
        TMap<FString, TArray<int32>> ByScope;
        for (int32 Index = 0; Index < Out.Num(); ++Index) ByScope.FindOrAdd(Out[Index].Scope).Add(Index);
        ByScope.KeySort(TLess<FString>());
        TBitArray<> Taken(false, Out.Num());
        for (int32 Rank = 0, Count = 0; Count < Options.MaxPerCapability; ++Rank)
        {
            for (const TPair<FString, TArray<int32>>& Scope : ByScope)
            {
                if (Rank < Scope.Value.Num() && Count < Options.MaxPerCapability) { Taken[Scope.Value[Rank]] = true; ++Count; }
            }
        }
        TArray<FContract> Kept;
        for (int32 Index = 0; Index < Out.Num(); ++Index) if (Taken[Index]) Kept.Add(MoveTemp(Out[Index]));
        Out = MoveTemp(Kept);
    }
    TMap<FString, TArray<FString>> Fields;
    for (FContract& C : Out)
    {
        TArray<const FStoredSample*> Samples;
        for (const FStoredSample& Sample : Scopes[C.Scope]) Samples.Add(&Sample);
        if (!Fields.Contains(C.Scope)) Fields.Add(C.Scope, Mining::Categorical(Samples));
        Mining::AssignDomain(Fields[C.Scope], Samples, C);
    }
}

void MineTraces(const FMineOptions& Options, TMap<FString, TArray<FContract>>& Out, FMineReport& Report)
{
    const FString Root = ContractsDir() / TEXT("Traces");
    TMap<FString, FFlat> Classes;
    Mining::LoadClasses(Root / TEXT("classes.jsonl"), Classes);
    TArray<FString> Runs;
    IFileManager::Get().FindFiles(Runs, *(Root / TEXT("*")), false, true);
    Runs.Sort();
    if (!Mining::RunsNamedExist(Runs, Options, Report.Error))
    {
        Report.ErrorCode = TEXT("NOT_FOUND");
        return;
    }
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
            if (!Mining::LoadRun(Run, Root / Run, Classes, Options, HeldOut, HeldOutRead, Report.Error)) break;
            continue;
        }
        if ((Options.Runs.Num() > 0 && !Options.Runs.Contains(Run)) || Options.ExcludeRuns.Contains(Run)) continue;
        Report.Runs.Add(Run);
        if (!Mining::LoadRun(Run, Root / Run, Classes, Options, ByCapability, Report, Report.Error)) break;
    }
    if (!Report.Error.IsEmpty())
    {
        Report.ErrorCode = TEXT("READ_FAILED"); // a part of a run unread could have disproved what the rest supports
        return;
    }
    Mining::DropCensored(ByCapability);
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

const TSharedPtr<FJsonValue>* FStoredSample::Get(const FString& Var) const
{
    if (const TSharedPtr<FJsonValue>* Own = Vars.Find(Var))
    {
        return Own;
    }
    if (!Var.StartsWith(TEXT("@")))
    {
        return nullptr;
    }
    if (Var == SentVar)
    {
        return SentValue.IsValid() ? &SentValue : nullptr;
    }
    if (Var == RepliedVar)
    {
        return RepliedValue.IsValid() ? &RepliedValue : nullptr;
    }
    for (const FStoredObject& Object : Objects)
    {
        if (Var.Len() <= Object.Key.Len() + 1 || !Var.StartsWith(Object.Key, ESearchCase::CaseSensitive) || Var[Object.Key.Len()] != TEXT('/'))
        {
            continue;
        }
        const FString Sub = Var.Mid(Object.Key.Len() + 1);
        if (Sub == TEXT("@path")) return Object.Path.IsEmpty() ? nullptr : &Object.PathValue;
        if (Sub.StartsWith(TEXT("pre/")))
        {
            const FString Before = Sub.Mid(4);
            const TSharedPtr<FJsonValue>* Value = Object.bHasPre ? Object.Pre.Find(Before) : nullptr;
            const TSharedPtr<FJsonValue>* Default = Object.bHasPre && !Value && !Object.PreMasked.Contains(Before) && Object.Defaults ? Object.Defaults->Find(Before) : nullptr;
            return Value ? Value : Default && Default->IsValid() && (Object.bPreAll || (*Default)->Type == EJson::Number) ? Default : nullptr;
        }
        if (const TSharedPtr<FJsonValue>* Value = Object.Set.Find(Sub)) return Value;
        return Object.Missing.Contains(Sub) || !Object.Defaults ? nullptr : Object.Defaults->Find(Sub);
    }
    return nullptr;
}
} // namespace McpWriteContracts
