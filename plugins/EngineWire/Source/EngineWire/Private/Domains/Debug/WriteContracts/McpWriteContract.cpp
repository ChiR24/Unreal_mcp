// Copyright (c) 2025 EngineWire Contributors
//
// One contract judged over one sample (McpWriteCheck.h). The miner proposes and checks candidates with the same
// function the reply funnel judges a call with, so a contract means one thing whether it is being mined or enforced.

#include "Domains/Debug/WriteContracts/McpWriteCheck.h"

#include "MCP/Execute/Request/McpExecuteVerify.h"

namespace McpWriteContracts
{
namespace
{

const TSharedPtr<FJsonValue>* Find(FGetVar Vars, const FString& Name)
{
    const TSharedPtr<FJsonValue>* Found = Vars(Name);
    return Found && Found->IsValid() ? Found : nullptr;
}

bool GuardHolds(const FContract& Contract, FGetVar Vars)
{
    return ConditionHolds(Contract.Guard, Contract.GuardValue, Vars) && ConditionHolds(Contract.AndGuard, Contract.AndGuardValue, Vars);
}

// The object a variable belongs to is there to read (its @exists is true), or the variable is the @exists itself.
bool ObjectThere(const FString& Var, FGetVar Vars)
{
    const FString Key = ObjectKeyOf(Var);
    if (Key.IsEmpty() || Var == Key + TEXT("/@exists"))
    {
        return true;
    }
    const TSharedPtr<FJsonValue>* Exists = Find(Vars, Key + TEXT("/@exists"));
    bool bExists = false;
    return Exists && (*Exists)->TryGetBool(bExists) && bExists;
}

bool Near(double A, double B)
{
    return FMath::Abs(A - B) <= 1e-4 * FMath::Max(1.0, FMath::Max(FMath::Abs(A), FMath::Abs(B)));
}

FString Show(const TSharedPtr<FJsonValue>& Value)
{
    if (!Value.IsValid() || Value->Type == EJson::Null)
    {
        return TEXT("None");
    }
    FString Text;
    if (Value->TryGetString(Text))
    {
        return Text;
    }
    double Number = 0;
    bool bBool = false;
    return Value->TryGetNumber(Number) ? FString::SanitizeFloat(Number) : Value->TryGetBool(bBool) ? LexToString(bBool) : TEXT("?");
}
} // namespace


bool SameValue(const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B)
{
    if (!A.IsValid() || !B.IsValid())
    {
        return A.IsValid() == B.IsValid();
    }
    if (A->Type != B->Type)
    {
        return false;
    }
    switch (A->Type)
    {
    case EJson::Number: return Near(A->AsNumber(), B->AsNumber());
    case EJson::Boolean: return A->AsBool() == B->AsBool();
    case EJson::String: return A->AsString().Equals(B->AsString(), ESearchCase::CaseSensitive);
    case EJson::Null: return true;
    default: return false;
    }
}

EHolds HoldsWith(const FContract& Contract, FGetVar Vars, TSharedPtr<FJsonValue>* OutActual)
{
    if (!GuardHolds(Contract, Vars) || !InDomain(Contract, Vars) || !ObjectThere(Contract.Var, Vars))
    {
        return EHolds::NotApplicable;
    }
    if (Contract.Kind == TEXT("allNonNull"))
    {
        bool bAny = false;
        for (int32 Index = 0; Index < MaxFamily; ++Index)
        {
            const TSharedPtr<FJsonValue>* Item = Find(Vars, Contract.Var.Replace(TEXT("[*]"), *FString::Printf(TEXT("[%d]"), Index)));
            if (!Item)
            {
                continue;
            }
            bAny = true;
            if ((*Item)->Type == EJson::Null)
            {
                if (OutActual) *OutActual = *Item;
                return EHolds::No;
            }
        }
        return bAny ? EHolds::Yes : EHolds::NotApplicable;
    }
    const TSharedPtr<FJsonValue>* Value = Find(Vars, Contract.Var);
    if (!Value)
    {
        return EHolds::NotApplicable;
    }
    bool bHolds = false;
    if (Contract.Kind == TEXT("const"))
    {
        bHolds = SameValue(*Value, Contract.Value);
    }
    else if (Contract.Kind == TEXT("nonNull"))
    {
        bHolds = (*Value)->Type != EJson::Null;
    }
    else if (Contract.Kind == TEXT("equal"))
    {
        // Any member of the equality set read back holds; none of them there to compare is not a judgement.
        McpExecuteVerify::EMatch Match = McpExecuteVerify::EMatch::Unknown;
        for (int32 Index = -1; Index < Contract.Alternatives.Num() && Match != McpExecuteVerify::EMatch::Same; ++Index)
        {
            const TSharedPtr<FJsonValue>* Other = Find(Vars, Index < 0 ? Contract.Other : Contract.Alternatives[Index]);
            const McpExecuteVerify::EMatch This = Other ? McpExecuteVerify::Compare(*Other, *Value) : McpExecuteVerify::EMatch::Unknown;
            Match = This == McpExecuteVerify::EMatch::Unknown ? Match : This;
        }
        if (Match == McpExecuteVerify::EMatch::Unknown)
        {
            return EHolds::NotApplicable;
        }
        bHolds = Match == McpExecuteVerify::EMatch::Same;
    }
    else if (Contract.Kind == TEXT("shape"))
    {
        TArray<TPair<FString, FString>> Parts;
        for (const FString& Name : Contract.Alternatives)
        {
            const TSharedPtr<FJsonValue>* Part = Find(Vars, Name);
            if (!Part) return EHolds::NotApplicable; // a request value it is written over was not sent
            ShapeParts(Name, *Part, Parts);
        }
        FString Path;
        bHolds = (*Value)->TryGetString(Path) && ShapeOf(Path, MoveTemp(Parts)) == Contract.Value->AsString();
    }
    else if (Contract.Kind == TEXT("linear"))
    {
        const TSharedPtr<FJsonValue>* Other = Find(Vars, Contract.Other);
        double X = 0, Y = 0;
        if (!Other || !(*Other)->TryGetNumber(X) || !(*Value)->TryGetNumber(Y))
        {
            return EHolds::NotApplicable;
        }
        bHolds = Near(Y, Contract.A * X + Contract.B);
    }
    if (!bHolds && OutActual)
    {
        *OutActual = *Value;
    }
    return bHolds ? EHolds::Yes : EHolds::No;
}

EHolds Holds(const FContract& Contract, const FFlat& Vars, TSharedPtr<FJsonValue>* OutActual)
{
    return HoldsWith(Contract, [&Vars](const FString& Name) { return Vars.Find(Name); }, OutActual);
}

TSharedPtr<FJsonObject> ContractToJson(const FContract& Contract)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("scope"), Contract.Scope);
    Out->SetStringField(TEXT("kind"), Contract.Kind);
    Out->SetStringField(TEXT("var"), Contract.Var);
    if (!Contract.Other.IsEmpty()) Out->SetStringField(TEXT("other"), Contract.Other);
    if (Contract.Value.IsValid()) Out->SetField(TEXT("value"), Contract.Value);
    if (Contract.Kind == TEXT("linear"))
    {
        Out->SetNumberField(TEXT("a"), Contract.A);
        Out->SetNumberField(TEXT("b"), Contract.B);
    }
    if (!Contract.Guard.IsEmpty()) Out->SetStringField(TEXT("guard"), Contract.Guard);
    if (Contract.GuardValue.IsValid()) Out->SetField(TEXT("guardValue"), Contract.GuardValue);
    if (!Contract.AndGuard.IsEmpty()) Out->SetStringField(TEXT("andGuard"), Contract.AndGuard);
    if (Contract.AndGuardValue.IsValid()) Out->SetField(TEXT("andGuardValue"), Contract.AndGuardValue);
    DomainToJson(Contract, Out);
    Out->SetNumberField(TEXT("samples"), Contract.Samples);
    Out->SetNumberField(TEXT("chance"), Contract.Chance);
    return Out;
}

bool ContractFromJson(const TSharedPtr<FJsonObject>& Object, FContract& Out)
{
    if (!Object.IsValid() || !Object->TryGetStringField(TEXT("kind"), Out.Kind) || !Object->TryGetStringField(TEXT("var"), Out.Var))
    {
        return false;
    }
    Object->TryGetStringField(TEXT("scope"), Out.Scope);
    Object->TryGetStringField(TEXT("other"), Out.Other);
    Object->TryGetStringField(TEXT("guard"), Out.Guard);
    Out.Value = Object->TryGetField(TEXT("value"));
    Out.GuardValue = Object->TryGetField(TEXT("guardValue"));
    Object->TryGetStringField(TEXT("andGuard"), Out.AndGuard);
    Out.AndGuardValue = Object->TryGetField(TEXT("andGuardValue"));
    Object->TryGetNumberField(TEXT("a"), Out.A);
    Object->TryGetNumberField(TEXT("b"), Out.B);
    Object->TryGetNumberField(TEXT("samples"), Out.Samples);
    Object->TryGetNumberField(TEXT("chance"), Out.Chance);
    DomainFromJson(Object, Out);
    static const TSet<FString> Kinds = {TEXT("equal"), TEXT("const"), TEXT("nonNull"), TEXT("allNonNull"), TEXT("linear"), TEXT("shape")};
    return Kinds.Contains(Out.Kind) && ((Out.Kind != TEXT("const") && Out.Kind != TEXT("shape")) || Out.Value.IsValid()) &&
           ((Out.Kind != TEXT("equal") && Out.Kind != TEXT("linear")) || !Out.Other.IsEmpty());
}

FString DescribeContract(const FContract& Contract)
{
    FString What;
    if (Contract.Kind == TEXT("equal"))
    {
        TArray<FString> Set = {Contract.Other};
        Set.Append(Contract.Alternatives);
        What = FString::Printf(TEXT("%s reads back %s"), *Contract.Var, *FString::Join(Set, TEXT(" or ")));
    }
    else if (Contract.Kind == TEXT("const")) What = FString::Printf(TEXT("%s reads %s"), *Contract.Var, *Show(Contract.Value));
    else if (Contract.Kind == TEXT("nonNull")) What = FString::Printf(TEXT("%s names an object"), *Contract.Var);
    else if (Contract.Kind == TEXT("shape")) What = FString::Printf(TEXT("%s has the path shape %s"), *Contract.Var, *Show(Contract.Value));
    else if (Contract.Kind == TEXT("allNonNull")) What = FString::Printf(TEXT("every %s names an object"), *Contract.Var);
    else What = FString::Printf(TEXT("%s = %s * %s + %s"), *Contract.Var, *FString::SanitizeFloat(Contract.A), *Contract.Other, *FString::SanitizeFloat(Contract.B));
    const auto When = [](const FString& Var, const TSharedPtr<FJsonValue>& Value) {
        return !Value.IsValid() ? FString::Printf(TEXT("%s is sent"), *Var)
             : Value->Type == EJson::Null ? (Var.Contains(GuardSeparator) ? FString::Printf(TEXT("none of %s is sent"), *Var) : FString::Printf(TEXT("%s is not sent"), *Var))
             : FString::Printf(TEXT("%s is %s"), *Var, *Show(Value));
    };
    if (!Contract.Guard.IsEmpty()) What += TEXT(" when ") + When(Contract.Guard, Contract.GuardValue);
    if (!Contract.AndGuard.IsEmpty()) What += TEXT(" and ") + When(Contract.AndGuard, Contract.AndGuardValue);
    if (!Contract.Scope.IsEmpty())
    {
        What += FString::Printf(TEXT(", for each %s"), *Contract.Scope);
    }
    return What;
}
} // namespace McpWriteContracts
