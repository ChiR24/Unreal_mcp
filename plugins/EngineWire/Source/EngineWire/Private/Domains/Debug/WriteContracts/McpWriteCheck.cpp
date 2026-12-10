// Copyright (c) 2025 EngineWire Contributors
//
// The contracts each capability has and the judgement of one call against them (McpWriteCheck.h).

#include "Domains/Debug/WriteContracts/McpWriteCheck.h"

#include "Core/Module/McpOwnPlugin.h"
#include "Domains/Debug/WriteContracts/McpWriteContracts.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpWriteContracts
{
namespace
{
constexpr int32 MaxViolations = 8;

struct FStore
{
    bool bLoaded = false;
    TMap<FString, TArray<FContract>> ByCapability;
};

FStore& Store()
{
    static FStore Instance;
    return Instance;
}

// {"capabilities": {capability: [contract, ...]}}; a capability the file names replaces what an earlier file gave it.
void LoadFile(const FString& Path, TMap<FString, TArray<FContract>>& Into)
{
    FString Text;
    TSharedPtr<FJsonObject> Root;
    const TSharedPtr<FJsonObject>* Capabilities = nullptr;
    if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) ||
        !Root.IsValid() || !Root->TryGetObjectField(TEXT("capabilities"), Capabilities) || !Capabilities)
    {
        return;
    }
    for (const auto& Pair : (*Capabilities)->Values)
    {
        TArray<FContract>& List = Into.FindOrAdd(FString(*Pair.Key));
        List.Reset();
        const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
        if (!Pair.Value.IsValid() || !Pair.Value->TryGetArray(Items) || !Items)
        {
            continue;
        }
        for (const TSharedPtr<FJsonValue>& Item : *Items)
        {
            FContract Contract;
            if (Item.IsValid() && Item->Type == EJson::Object && ContractFromJson(Item->AsObject(), Contract))
            {
                List.Add(MoveTemp(Contract));
            }
        }
    }
}

const FStore& Loaded()
{
    FStore& State = Store();
    if (!State.bLoaded)
    {
        State.bLoaded = true;
        State.ByCapability.Reset();
        if (const TSharedPtr<IPlugin> Plugin = McpOwnPlugin())
        {
            LoadFile(Plugin->GetBaseDir() / TEXT("Resources") / TEXT("WriteContracts") / TEXT("contracts.json"), State.ByCapability);
        }
        LoadFile(ProjectContractsFile(), State.ByCapability);
    }
    return State;
}

TSharedPtr<FJsonValue> VarOr(const FFlat& Vars, const FString& Name)
{
    const TSharedPtr<FJsonValue>* Found = Vars.Find(Name);
    return Found ? *Found : TSharedPtr<FJsonValue>();
}

FString Shown(const TSharedPtr<FJsonValue>& Value)
{
    FString Text;
    if (!Value.IsValid() || Value->Type == EJson::Null) return TEXT("None");
    if (Value->TryGetString(Text)) return TEXT("'") + Text + TEXT("'");
    double Number = 0;
    bool bBool = false;
    return Value->TryGetNumber(Number) ? FString::SanitizeFloat(Number) : Value->TryGetBool(bBool) ? LexToString(bBool) : TEXT("a value");
}
} // namespace

FString ProjectContractsFile()
{
    return ContractsDir() / TEXT("contracts.json");
}

void ReloadContracts()
{
    Store().bLoaded = false;
}

const TArray<FContract>& ContractsOf(const FString& Capability)
{
    static const TArray<FContract> None;
    const TArray<FContract>* Found = Loaded().ByCapability.Find(Capability);
    return Found ? *Found : None;
}

bool HasContracts(const FString& Capability)
{
    return ContractsOf(Capability).Num() > 0;
}

bool NeedsPre(const FString& Capability)
{
    return ContractsOf(Capability).ContainsByPredicate(
        [](const FContract& C) { return C.Var.Contains(TEXT("/pre/")) || C.Other.Contains(TEXT("/pre/")) || C.Guard.Contains(TEXT("/pre/")) || C.AndGuard.Contains(TEXT("/pre/")); });
}

void ContractCounts(TMap<FString, int32>& OutCounts)
{
    for (const auto& Pair : Loaded().ByCapability)
    {
        if (Pair.Value.Num() > 0)
        {
            OutCounts.Add(Pair.Key, Pair.Value.Num());
        }
    }
}

bool Judge(const FString& Capability, const TArray<FScopeRead>& Scopes, TArray<TSharedPtr<FJsonValue>>& OutViolations, FString& OutMessage)
{
    const TArray<FContract>& Contracts = ContractsOf(Capability);
    TArray<FFlat> Samples;
    Samples.SetNum(Scopes.Num());
    TSharedPtr<FJsonValue> Replied; // the root's reply, each element's branch too (as the miner reads a trace)
    for (int32 Index = 0; Index < Scopes.Num(); ++Index)
    {
        SampleOf(Scopes[Index], Samples[Index]);
        if (Index == 0) Replied = RepliedOf(Samples[Index]);
        for (const auto& Pair : Index > 0 ? Scopes[0].Vars : FFlat())
        {
            if (Pair.Key.StartsWith(TEXT("in."))) Samples[Index].Add(TEXT("root.") + Pair.Key, Pair.Value); // what an element's shape may name
        }
        Samples[Index].Add(SentVar, SentOf(Samples[Index]));
        Samples[Index].Add(RepliedVar, Replied);
    }
    for (const FContract& Contract : Contracts)
    {
        for (int32 Index = 0; Index < Scopes.Num() && OutViolations.Num() < MaxViolations; ++Index)
        {
            TSharedPtr<FJsonValue> Actual;
            if (Scopes[Index].Path != Contract.Scope || Holds(Contract, Samples[Index], &Actual) != EHolds::No)
            {
                continue;
            }
            const FString Key = ObjectKeyOf(Contract.Var);
            const TSharedPtr<FJsonValue> Names = Key.IsEmpty() ? nullptr : VarOr(Samples[Index], Key.Mid(1));
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("contract"), DescribeContract(Contract));
            Row->SetStringField(TEXT("variable"), Contract.Var);
            if (Names.IsValid()) Row->SetField(TEXT("object"), Names);
            if (!Contract.Scope.IsEmpty()) Row->SetStringField(TEXT("scope"), Contract.Scope);
            Row->SetField(TEXT("actual"), Actual.IsValid() ? Actual : MakeShared<FJsonValueNull>());
            if (!Contract.Other.IsEmpty()) Row->SetField(TEXT("sent"), VarOr(Samples[Index], Contract.Other));
            if (Contract.Value.IsValid()) Row->SetField(TEXT("expected"), Contract.Value);
            Row->SetNumberField(TEXT("observedRuns"), Contract.Samples);
            if (OutViolations.Num() == 0)
            {
                OutMessage = FString::Printf(
                    TEXT("%s answered success, but its write did not take: %s held in all %d observed runs of it, and here %s reads %s%s. "
                         "The call changed the editor all the same (its undo steps are listed); fix the cause rather than resending it as it is."),
                    *Capability, *DescribeContract(Contract), Contract.Samples, *Contract.Var, *Shown(Actual),
                    Names.IsValid() ? *FString::Printf(TEXT(" on %s"), *Shown(Names)) : TEXT(""));
            }
            OutViolations.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    return OutViolations.Num() == 0;
}
} // namespace McpWriteContracts
