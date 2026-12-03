// Copyright (c) 2025 EngineWire Contributors
//
// The observer (McpWriteContracts.h): a write call is registered at the gateway, its named objects are read before the
// handler runs and again in the reply funnel, and the change journal adds what the request itself touched and saved.

#include "Domains/Debug/WriteContracts/McpWriteContracts.h"

#include "Core/Journal/McpChangeJournal.h"
#include "Domains/Debug/WriteContracts/McpWriteCheck.h"
#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"
#include "EngineWireWriteContractsSettings.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/ScopeLock.h"

namespace McpWriteContracts
{
namespace
{
struct FRegistered
{
    FString Capability;
    bool bWrite = false;
    bool bVerify = true;
};

struct FPending
{
    FString Capability;
    bool bCheck = false;
    bool bTrace = false;
    TSharedPtr<FJsonObject> Payload;
    TArray<FScope> Scopes;
};

FCriticalSection GRegisteredLock;
TMap<FString, FRegistered> GRegistered;
TMap<FString, FPending> GPending;
constexpr int32 MaxHeld = 256;

void KeepNumbers(FFlat& Flat)
{
    for (auto It = Flat.CreateIterator(); It; ++It)
    {
        // Counts and amounts, and the references that were None: a list under one held nothing (ConditionHolds).
        if (!It.Value().IsValid() || (It.Value()->Type != EJson::Number && It.Value()->Type != EJson::Null))
        {
            It.RemoveCurrent();
        }
    }
}

// The settings the call runs under that a choice made them (a sky rig's lights are made movable only where dynamic global
// illumination is on): a console variable the project's settings, an ini file, the command line or the console set. One
// left at its engine default, or set by scalability, a device profile or code, is the engine's own and left out.
void ReadEnvironment(FFlat& Vars)
{
    TArray<TPair<FString, FString>> Set;
    IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda([&Set](const TCHAR* Name, IConsoleObject* Object)
    {
        IConsoleVariable* Variable = Object ? Object->AsVariable() : nullptr;
        const uint32 By = Variable ? (uint32(Variable->GetFlags()) & uint32(ECVF_SetByMask)) : 0u;
        if (By == uint32(ECVF_SetByProjectSetting) || By == uint32(ECVF_SetBySystemSettingsIni) || By == uint32(ECVF_SetByConsoleVariablesIni) ||
            By == uint32(ECVF_SetByCommandline) || By == uint32(ECVF_SetByConsole))
        {
            Set.Emplace(Name, Variable->GetString());
        }
    }));
    for (const TPair<FString, FString>& Pair : Set)
    {
        Vars.Add(EnvPrefix + Pair.Key, MakeShared<FJsonValueString>(Pair.Value));
    }
    Vars.Add(EnvRead, MakeShared<FJsonValueNumber>(Set.Num())); // read: a setting it lacks was left to the engine
}

// The objects a scope's names bind (each key whose value could name one), read before the call when bReadPre. A traced
// call keeps every value before (a value every call found already there is the object's, not the write's); a checked
// one keeps the numbers its relations read.
void Bind(FScope& Scope, const TArray<UObject*>& Within, bool bReadPre, bool bAllPre)
{
    for (const auto& Pair : Scope.In)
    {
        FString Name;
        if (!Pair.Value.IsValid() || !Pair.Value->TryGetString(Name) || !CouldName(Name) || Scope.Bound.Num() >= 12)
        {
            continue;
        }
        FBound& Bound = Scope.Bound.AddDefaulted_GetRef();
        Bound.Key = TEXT("@") + Pair.Key;
        Bound.Value = Name;
        UObject* Object = ResolveName(Name, Within);
        if (Object && (Object->IsA<UWorld>() || Object->IsA<ULevel>() || Object->IsA<UPackage>()))
        {
            Object = nullptr; // where the call's objects live, not one of them (ReadAfter)
        }
        Bound.Object = Object;
        Bound.bExisted = Object != nullptr;
        if (Object && bReadPre)
        {
            FlattenObject(Object, Bound.Pre);
            if (!bAllPre) KeepNumbers(Bound.Pre); // a relation to the state before is a count or an amount (post = pre + k)
        }
    }
}

TArray<UObject*> ObjectsOf(const TArray<FObjectRead>& Reads)
{
    TArray<UObject*> Out;
    for (const FObjectRead& Read : Reads)
    {
        if (UObject* Object = Read.Object.Get())
        {
            Out.AddUnique(Object);
        }
    }
    return Out;
}

// One object read after the call under Key, or @exists false when Name now names nothing.
void ReadAfter(FScopeRead& Read, const FString& Key, const FString& Name, const TArray<UObject*>& Within, const FBound* Before)
{
    UObject* Object = ResolveName(Name, Within);
    Read.Vars.Add(Key + TEXT("/@exists"), MakeShared<FJsonValueBoolean>(Object != nullptr));
    // An object an earlier name of the scope already read (an asset the request and the reply both name) is read once,
    // under the first name: its contracts are that name's.
    // A level or a package is where the call's objects live, not one of them: its actors and assets are read as named.
    if (!Object || Object->IsA<UWorld>() || Object->IsA<ULevel>() || Object->IsA<UPackage>() ||
        Read.Objects.ContainsByPredicate([Object](const FObjectRead& R) { return R.Object.Get() == Object; }))
    {
        return;
    }
    FObjectRead& Out = Read.Objects.AddDefaulted_GetRef();
    Out.Key = Key;
    Out.Object = Object;
    FlattenObject(Object, Out.Post);
    if (Before && Before->Object.Get() == Object)
    {
        Out.Pre = Before->Pre;
        Out.PreClass = Object->GetClass();
    }
}

void ReadScope(const FScope& Scope, const TArray<UObject*>& Within, const TSharedPtr<FJsonObject>& Reply, FScopeRead& Read)
{
    Read.Path = Scope.Path;
    Read.Vars = Scope.In;
    TArray<TPair<FString, FString>> Names;
    for (const FBound& Bound : Scope.Bound)
    {
        Names.Emplace(Bound.Key, Bound.Value);
    }
    if (Reply.IsValid()) // the root: what the reply names too (the asset or actor it made)
    {
        FFlat Out;
        FlattenJson(Reply, TEXT("out."), Out, 200);
        for (const auto& Pair : Out)
        {
            FString Name;
            if (Names.Num() < 16 && Pair.Value.IsValid() && Pair.Value->TryGetString(Name) && CouldName(Name))
            {
                Names.Emplace(TEXT("@") + Pair.Key, Name);
            }
        }
        Read.Vars.Append(Out);
    }
    // The root's names that name no asset or actor are looked for inside the ones that do (a widget tree's own name,
    // inside the widget the request names), as an element's names are.
    TArray<UObject*> Inside = Within;
    for (const TPair<FString, FString>& Name : Within.Num() == 0 ? Names : TArray<TPair<FString, FString>>())
    {
        if (UObject* Object = ResolveName(Name.Value, {}); Object && !Object->IsA<UWorld>() && !Object->IsA<ULevel>() && !Object->IsA<UPackage>())
        {
            Inside.AddUnique(Object);
        }
    }
    for (const TPair<FString, FString>& Name : Names)
    {
        const FBound* Before = Scope.Bound.FindByPredicate([&Name](const FBound& B) { return B.Key == Name.Key; });
        ReadAfter(Read, Name.Key, Name.Value, Inside, Before);
    }
}
} // namespace

bool TracesOn()
{
    const FString Env = FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_WRITE_TRACES"));
    if (!Env.IsEmpty())
    {
        return Env == TEXT("1");
    }
    const UEngineWireWriteContractsSettings* Settings = GetDefault<UEngineWireWriteContractsSettings>();
    return Settings && Settings->bRecordWriteTraces;
}

void Register(const FString& RequestId, const FString& Capability, bool bWrite, bool bVerify)
{
    FScopeLock Lock(&GRegisteredLock);
    if (GRegistered.Num() >= MaxHeld)
    {
        GRegistered.Reset(); // calls that never reached the game thread
    }
    GRegistered.Add(RequestId, FRegistered{Capability, bWrite, bVerify});
}

void Begin(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
    FRegistered Registered;
    {
        FScopeLock Lock(&GRegisteredLock);
        if (!GRegistered.RemoveAndCopyValue(RequestId, Registered) || !Registered.bWrite)
        {
            return;
        }
    }
    const UEngineWireWriteContractsSettings* Settings = GetDefault<UEngineWireWriteContractsSettings>();
    FPending Pending;
    Pending.Capability = Registered.Capability;
    Pending.bTrace = TracesOn();
    Pending.bCheck = Registered.bVerify && (!Settings || Settings->bCheckWriteContracts) && HasContracts(Registered.Capability);
    if (!Pending.bTrace && !Pending.bCheck)
    {
        return;
    }
    Pending.Payload = Payload;
    CollectScopes(Payload, Pending.Scopes);
    const bool bReadPre = Pending.bTrace || NeedsPre(Registered.Capability);
    Bind(Pending.Scopes[0], {}, bReadPre, Pending.bTrace);
    TArray<UObject*> Within;
    for (const FBound& Bound : Pending.Scopes[0].Bound)
    {
        if (UObject* Object = Bound.Object.Get())
        {
            Within.AddUnique(Object);
        }
    }
    // A root name no asset or actor answers to is looked for inside those that do (ReadScope reads it the same way).
    for (FBound& Bound : Pending.Scopes[0].Bound)
    {
        UObject* Object = Bound.Object.Get() ? nullptr : ResolveName(Bound.Value, Within);
        if (!Object || Object->IsA<UWorld>() || Object->IsA<ULevel>() || Object->IsA<UPackage>()) continue;
        Bound.Object = Object;
        Bound.bExisted = true;
        if (bReadPre)
        {
            FlattenObject(Object, Bound.Pre);
            if (!Pending.bTrace) KeepNumbers(Bound.Pre);
        }
    }
    for (int32 Index = 1; Index < Pending.Scopes.Num(); ++Index)
    {
        Bind(Pending.Scopes[Index], Within, bReadPre, Pending.bTrace);
    }
    ReadEnvironment(Pending.Scopes[0].In); // after the names are bound: a setting's value names no object of the call
    if (GPending.Num() >= MaxHeld)
    {
        GPending.Reset(); // replies that never came
    }
    GPending.Add(RequestId, MoveTemp(Pending));
}

bool End(const FString& RequestId, TSharedPtr<FJsonObject>& InOutResult, FString& OutMessage)
{
    FPending Pending;
    if (!GPending.RemoveAndCopyValue(RequestId, Pending))
    {
        return true;
    }
    TArray<McpChangeJournal::FRequestTouch> Touches;
    McpChangeJournal::TouchedBy(RequestId, Touches);
    TArray<FScopeRead> Reads;
    FScopeRead& Root = Reads.AddDefaulted_GetRef();
    ReadScope(Pending.Scopes[0], {}, InOutResult.IsValid() ? InOutResult : MakeShared<FJsonObject>(), Root);
    AddTouchCounts(Touches, Pending.Payload, InOutResult, Root);
    const TArray<UObject*> Within = ObjectsOf(Root.Objects);
    for (int32 Index = 1; Index < Pending.Scopes.Num(); ++Index)
    {
        ReadScope(Pending.Scopes[Index], Within, nullptr, Reads.AddDefaulted_GetRef());
    }
    if (Pending.bTrace)
    {
        WriteTrace(Pending.Capability, Reads);
    }
    if (!Pending.bCheck)
    {
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Violations;
    if (!Judge(Pending.Capability, Reads, Violations, OutMessage))
    {
        if (!InOutResult.IsValid())
        {
            InOutResult = MakeShared<FJsonObject>();
        }
        InOutResult->SetArrayField(TEXT("contractViolations"), Violations);
        return false;
    }
    return true;
}

void Forget(const FString& RequestId)
{
    GPending.Remove(RequestId);
}
} // namespace McpWriteContracts
