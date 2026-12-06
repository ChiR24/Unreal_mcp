// Copyright (c) 2025 EngineWire Contributors
//
// A console command that assigns a read-only console variable (r.AllowStaticLighting 0) is "handled" by the console,
// which only prints "is read only!" and changes nothing: console_command and set_cvar answered success. This names it
// before it runs, so the call is refused with the way such a variable does change.
#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

// Why Command cannot be run as written, or an empty string. Reading a variable (its name alone, or with ?) still runs.
inline FString McpReadOnlyCvarRefusal(const FString& Command)
{
    // The name ends at the first whitespace of any kind, as the console splits it (a tab-separated assignment ran).
    const FString Trimmed = Command.TrimStartAndEnd();
    int32 Gap = INDEX_NONE;
    for (int32 Index = 0; Index < Trimmed.Len() && Gap == INDEX_NONE; ++Index)
    {
        Gap = FChar::IsWhitespace(Trimmed[Index]) ? Index : INDEX_NONE;
    }
    const FString Name = Gap == INDEX_NONE ? Trimmed : Trimmed.Left(Gap);
    const FString Value = Gap == INDEX_NONE ? FString() : Trimmed.Mid(Gap).TrimStartAndEnd();
    if (Value.IsEmpty() || Value.StartsWith(TEXT("?")))
    {
        return FString();
    }
    const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name);
    if (!Variable || !Variable->TestFlags(ECVF_ReadOnly))
    {
        return FString();
    }
    return FString::Printf(TEXT("%s is read only while the editor runs (it is %s): it takes its value at startup. Set it as a project ")
                           TEXT("setting (configure_rendering, or set_project_setting on the settings class that owns it), then restart the ")
                           TEXT("editor (control_editor restart_editor)."), *Name, *Variable->GetString());
}
