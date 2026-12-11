// Copyright (c) 2025 EngineWire Contributors
//
// The console settings a traced or checked call runs under (McpWriteObserve.cpp reads them into the call's root scope),
// and the JSON it is given and answers, read as variables (FlattenJson).

#include "Domains/Debug/WriteContracts/McpWriteCheck.h"
#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"
#include "Domains/ConsoleCommand/McpConsolePrivate.h"

#include "HAL/IConsoleManager.h"

namespace McpWriteContracts
{
namespace
{
constexpr int32 MaxJsonItems = 16; // a list's leading values read
} // namespace

// The settings the call runs under that a choice made them (a sky rig's lights are made movable only where dynamic global
// illumination is on): a console variable the project's settings, an ini file, the command line or the console set. One
// left at its engine default, or set by scalability, a device profile or code, is the engine's own and left out. One whose
// name reads like a credential is left out too, as get_console_variables withholds it: a trace would keep it on disk.
void ReadEnvironment(FFlat& Vars)
{
    TArray<TPair<FString, FString>> Set;
    IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda([&Set](const TCHAR* Name, IConsoleObject* Object)
    {
        IConsoleVariable* Variable = Object ? Object->AsVariable() : nullptr;
        const uint32 By = Variable ? (uint32(Variable->GetFlags()) & uint32(ECVF_SetByMask)) : 0u;
        if ((By == uint32(ECVF_SetByProjectSetting) || By == uint32(ECVF_SetBySystemSettingsIni) || By == uint32(ECVF_SetByConsoleVariablesIni) ||
            By == uint32(ECVF_SetByCommandline) || By == uint32(ECVF_SetByConsole))
            && !McpConsoleVariables::NamesACredential(Name))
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

void FlattenJson(const TSharedPtr<FJsonObject>& Object, const FString& Prefix, FFlat& Out, int32 MaxValues)
{
    if (!Object.IsValid())
    {
        return;
    }
    for (const auto& Pair : Object->Values)
    {
        // mcp-cap: bound (a trace keeps at most MaxValues variables of a request or reply; no reply lists them)
        if (Out.Num() >= MaxValues || !Pair.Value.IsValid())
        {
            break;
        }
        const FString Name = Prefix + FString(*Pair.Key);
        switch (Pair.Value->Type)
        {
        case EJson::Object:
            if (Prefix.Len() < 200)
            {
                FlattenJson(Pair.Value->AsObject(), Name + TEXT("."), Out, MaxValues);
            }
            break;
        case EJson::Array:
        {
            const TArray<TSharedPtr<FJsonValue>>& Items = Pair.Value->AsArray();
            Out.Add(Name + TEXT("#"), MakeShared<FJsonValueNumber>(Items.Num()));
            for (int32 Index = 0; Index < Items.Num() && Index < MaxJsonItems; ++Index)
            {
                if (Items[Index].IsValid() && Items[Index]->Type != EJson::Object && Items[Index]->Type != EJson::Array)
                {
                    Out.Add(FString::Printf(TEXT("%s[%d]"), *Name, Index), Items[Index]);
                }
            }
            break;
        }
        case EJson::None:
            break;
        default:
            Out.Add(Name, Pair.Value);
        }
    }
}
} // namespace McpWriteContracts
