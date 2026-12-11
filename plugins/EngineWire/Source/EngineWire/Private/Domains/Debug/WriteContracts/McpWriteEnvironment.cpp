// Copyright (c) 2025 EngineWire Contributors
//
// The console settings a traced or checked call runs under (McpWriteObserve.cpp reads them into the call's root scope).

#include "Domains/Debug/WriteContracts/McpWriteCheck.h"
#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"
#include "Domains/ConsoleCommand/McpConsolePrivate.h"

#include "HAL/IConsoleManager.h"

namespace McpWriteContracts
{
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
} // namespace McpWriteContracts
