// Copyright (c) 2025 EngineWire Contributors
//
// A contract's observed domain (McpWriteCheck.h): a likely invariant is a claim about the requests it was observed on.
// A capability that does several things by a choice field (edit: add_node or set_pin, kind: sky_sphere or fog) holds
// different postconditions for each; a request outside the choices its runs made is not judged by them. And the
// conditions a guard is made of (ConditionHolds): a field sent, sent as a value, or not sent.

#include "Domains/Debug/WriteContracts/McpWriteCheck.h"

namespace McpWriteContracts
{
namespace
{
const TSharedPtr<FJsonValue>* Found(FGetVar Vars, const FString& Name)
{
    const TSharedPtr<FJsonValue>* Value = Vars(Name);
    return Value && Value->IsValid() ? Value : nullptr;
}

// A list counted before the call under an object reference that read None before held nothing (a widget tree with no
// root yet holds no slots). Only a None read says so: a list under a struct, or under a value never read, says nothing.
bool EmptyBecauseAbsent(const FString& Var, FGetVar Vars)
{
    const int32 Pre = Var.Find(TEXT("/pre/"));
    int32 Dot = INDEX_NONE;
    if (Pre == INDEX_NONE || !Var.EndsWith(TEXT("#")) || !Var.FindLastChar(TEXT('.'), Dot) || Dot < Pre) return false;
    const TSharedPtr<FJsonValue>* Owner = Found(Vars, Var.Left(Dot));
    return Owner && (*Owner)->Type == EJson::Null;
}

} // namespace

TArray<FString> GuardNames(const FString& Var)
{
    TArray<FString> Names;
    Var.ParseIntoArray(Names, GuardSeparator);
    return Names;
}

bool ConditionHolds(const FString& Var, const TSharedPtr<FJsonValue>& Value, FGetVar Vars)
{
    if (Var.IsEmpty()) return true;
    if (Value.IsValid() && Value->Type == EJson::Null && Var.Contains(GuardSeparator))
    {
        for (const FString& Name : GuardNames(Var)) if (!ConditionHolds(Name, Value, Vars)) return false;
        return true;
    }
    const TSharedPtr<FJsonValue>* Sent = Found(Vars, Var);
    const bool bSent = Sent && (*Sent)->Type != EJson::Null;
    if (!Value.IsValid()) return bSent;
    if (Value->Type == EJson::Null) return !bSent;
    if (bSent) return SameValue(*Sent, Value);
    return Value->Type == EJson::Number && Value->AsNumber() == 0 && EmptyBecauseAbsent(Var, Vars);
}

TSharedRef<FJsonValue> SentOf(const TMap<FString, TSharedPtr<FJsonValue>>& Vars)
{
    TSet<FString> Names;
    for (const auto& Pair : Vars)
    {
        const bool bRoot = Pair.Key.StartsWith(TEXT("root.in."));
        if ((!bRoot && !Pair.Key.StartsWith(TEXT("in."))) || !Pair.Value.IsValid() || Pair.Value->Type == EJson::Null) continue;
        const int32 Start = bRoot ? 8 : 3;
        int32 End = Start;
        while (End < Pair.Key.Len() && Pair.Key[End] != TEXT('.') && Pair.Key[End] != TEXT('[') && Pair.Key[End] != TEXT('#')) ++End;
        Names.Add(Pair.Key.Left(End));
    }
    TArray<FString> Sorted = Names.Array();
    Sorted.Sort();
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Name : Sorted) Out.Add(MakeShared<FJsonValueString>(Name));
    return MakeShared<FJsonValueArray>(Out);
}

// The reply's envelope (its ledger, receipt, undo handle, the editor details) is the funnel's, not the handler's branch.
// The journal counts AddTouchCounts writes at the root: all of them zero is a call that changed nothing.
TSharedRef<FJsonValue> RepliedOf(const TMap<FString, TSharedPtr<FJsonValue>>& Vars)
{
    static const TCHAR* const Envelope[] = {TEXT("out.success"), TEXT("out.ledger"), TEXT("out.receipt"), TEXT("out.undo"),
                                            TEXT("out.details"), TEXT("out.task"), TEXT("out.contractViolations")};
    static const TCHAR* const Journal[] = {TEXT("@touch/added#"), TEXT("@touch/addedAssets#"), TEXT("@touch/modified#"),
                                           TEXT("@touch/deleted#"), TEXT("@touch/saved#")};
    TSet<FString> Names;
    for (const auto& Pair : Vars)
    {
        if (!Pair.Key.StartsWith(TEXT("out.")) || !Pair.Value.IsValid()) continue;
        int32 End = 4;
        while (End < Pair.Key.Len() && Pair.Key[End] != TEXT('.') && Pair.Key[End] != TEXT('[') && Pair.Key[End] != TEXT('#')) ++End;
        const FString Name = Pair.Key.Left(End);
        bool bEnvelope = false;
        for (const TCHAR* Prefix : Envelope) bEnvelope |= Name.StartsWith(Prefix);
        if (bEnvelope) continue;
        // A flag answered at the top (alreadyExisted, reusedExisting, created) names the branch the handler took: the
        // same field at its other value is another answer. Deeper flags are items of what it made, not its branch.
        bool bFlag = false;
        const bool bTopFlag = End == Pair.Key.Len() && Pair.Value->Type == EJson::Boolean && Pair.Value->TryGetBool(bFlag);
        Names.Add(bTopFlag ? Name + (bFlag ? TEXT("=true") : TEXT("=false")) : Name);
    }
    int32 Counted = 0, Touched = 0;
    for (const TCHAR* Count : Journal)
    {
        const TSharedPtr<FJsonValue>* Value = Vars.Find(Count);
        double Number = 0;
        if (!Value || !Value->IsValid() || !(*Value)->TryGetNumber(Number)) continue;
        ++Counted;
        Touched += FMath::IsNearlyZero(Number) ? 0 : 1;
    }
    if (Counted > 0 && Touched == 0) Names.Add(QuietReply);
    TArray<FString> Sorted = Names.Array();
    Sorted.Sort();
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Name : Sorted) Out.Add(MakeShared<FJsonValueString>(Name));
    return MakeShared<FJsonValueArray>(Out);
}

void ObserveReplied(const TSharedPtr<FJsonValue>* Shape, FContract& Contract)
{
    const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
    if (!Shape || !Shape->IsValid() || !(*Shape)->TryGetArray(List) || !List) return;
    Contract.bReplied = true;
    for (const TSharedPtr<FJsonValue>& Name : *List) Contract.Replied.AddUnique(Name->AsString());
    Contract.Replied.Sort();
}

bool InDomain(const FContract& Contract, FGetVar Vars)
{
    // A reply none of the supporting runs gave (the create that found the asset there, the stop with nothing running, a
    // journal with nothing in it) is another branch of the handler: whatever kind the claim is, its runs never saw it.
    const TSharedPtr<FJsonValue>* Replied = Contract.bReplied ? Vars(RepliedVar) : nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Answered = nullptr;
    // Only the branch markers count: a top-level flag at a value the runs never answered, or a journal with nothing in it.
    // A field the reply never carried before is not a branch: a newer build adds fields to a reply whose writes the
    // contract still describes, and a call judged nowhere because its reply grew would hide the very regressions mined for.
    const auto Branch = [](const FString& Name) { return Name.Contains(TEXT("=")) || Name == QuietReply; };
    if (Replied && Replied->IsValid() && (*Replied)->TryGetArray(Answered) && Answered &&
        Answered->ContainsByPredicate([&Contract, &Branch](const TSharedPtr<FJsonValue>& Name) {
            return Branch(Name->AsString()) && !Contract.Replied.Contains(Name->AsString()); }))
    {
        return false;
    }
    const bool bRelation = Contract.Kind == TEXT("equal") || Contract.Kind == TEXT("linear") || Contract.Kind == TEXT("shape");
    const TSharedPtr<FJsonValue>* Shape = Contract.bSent && !bRelation ? Vars(SentVar) : nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (Shape && Shape->IsValid() && (*Shape)->TryGetArray(Names) && Names &&
        Names->ContainsByPredicate([&Contract](const TSharedPtr<FJsonValue>& Name) { return !Contract.Sent.Contains(Name->AsString()); }))
    {
        return false;
    }
    for (const TPair<FString, TArray<TSharedPtr<FJsonValue>>>& Field : Contract.Domain)
    {
        const TSharedPtr<FJsonValue>* Sent = Vars(Field.Key);
        const TSharedPtr<FJsonValue> Value = Sent && Sent->IsValid() && (*Sent)->Type != EJson::Null ? *Sent : MakeShared<FJsonValueNull>();
        if (!Field.Value.ContainsByPredicate([&Value](const TSharedPtr<FJsonValue>& Seen) { return SameValue(Seen, Value); }))
        {
            return false;
        }
    }
    return true;
}

void DomainToJson(const FContract& Contract, const TSharedPtr<FJsonObject>& Out)
{
    if (Contract.Alternatives.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& Name : Contract.Alternatives) Names.Add(MakeShared<FJsonValueString>(Name));
        Out->SetArrayField(TEXT("alternatives"), Names);
    }
    if (Contract.Domain.Num() > 0)
    {
        TSharedPtr<FJsonObject> Domain = MakeShared<FJsonObject>();
        for (const TPair<FString, TArray<TSharedPtr<FJsonValue>>>& Field : Contract.Domain) Domain->SetArrayField(Field.Key, Field.Value);
        Out->SetObjectField(TEXT("domain"), Domain);
    }
    if (Contract.bSent)
    {
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& Name : Contract.Sent) Names.Add(MakeShared<FJsonValueString>(Name));
        Out->SetArrayField(TEXT("sent"), Names);
    }
    if (Contract.bReplied)
    {
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& Name : Contract.Replied) Names.Add(MakeShared<FJsonValueString>(Name));
        Out->SetArrayField(TEXT("replied"), Names);
    }
}

void DomainFromJson(const TSharedPtr<FJsonObject>& Object, FContract& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (Object->TryGetArrayField(TEXT("alternatives"), Names) && Names)
    {
        for (const TSharedPtr<FJsonValue>& Name : *Names) Out.Alternatives.Add(Name->AsString());
    }
    const TSharedPtr<FJsonObject>* Domain = nullptr;
    if (Object->TryGetObjectField(TEXT("domain"), Domain) && Domain)
    {
        for (const auto& Pair : (*Domain)->Values)
        {
            const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
            if (Pair.Value.IsValid() && Pair.Value->TryGetArray(Values) && Values) Out.Domain.Emplace(FString(*Pair.Key), *Values);
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* Sent = nullptr;
    Out.bSent = Object->TryGetArrayField(TEXT("sent"), Sent) && Sent;
    for (const TSharedPtr<FJsonValue>& Name : Out.bSent ? *Sent : TArray<TSharedPtr<FJsonValue>>()) Out.Sent.Add(Name->AsString());
    // A file mined before reply shapes were kept has none: its claims judge every reply, as they did.
    const TArray<TSharedPtr<FJsonValue>>* Replied = nullptr;
    Out.bReplied = Object->TryGetArrayField(TEXT("replied"), Replied) && Replied;
    for (const TSharedPtr<FJsonValue>& Name : Out.bReplied ? *Replied : TArray<TSharedPtr<FJsonValue>>()) Out.Replied.Add(Name->AsString());
}
} // namespace McpWriteContracts
