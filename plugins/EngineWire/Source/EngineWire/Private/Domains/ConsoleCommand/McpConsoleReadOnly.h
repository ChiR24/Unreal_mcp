// Copyright (c) 2025 EngineWire Contributors
//
// A console command that assigns a read-only console variable (r.AllowStaticLighting 0) is "handled" by the console,
// which only prints "is read only!" and changes nothing: console_command and set_cvar answered success. This names it
// before it runs, so the call is refused with the way such a variable does change.
#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

// The console variable Command gives a value, or nullptr, with its name in OutName. The console sets one whenever text
// follows its name, unless that text is ? once the quotes around it and the leading = of an ini line are dropped (its
// help): "r.Foo ?x" and "r.Foo \"\"" set it. Its name alone, or with ?, reads it.
inline IConsoleVariable* McpConsoleAssignedVariable(const FString& Command, FString& OutName)
{
    // The name ends at the first whitespace of any kind, as the console splits it (a tab-separated assignment ran).
    const FString Trimmed = Command.TrimStartAndEnd();
    int32 Gap = INDEX_NONE;
    for (int32 Index = 0; Index < Trimmed.Len() && Gap == INDEX_NONE; ++Index)
    {
        Gap = FChar::IsWhitespace(Trimmed[Index]) ? Index : INDEX_NONE;
    }
    OutName = Gap == INDEX_NONE ? Trimmed : Trimmed.Left(Gap);
    if (Gap == INDEX_NONE)
    {
        return nullptr;
    }
    FString Value = Trimmed.Mid(Gap).TrimStartAndEnd();
    if (Value.Len() >= 2)
    {
        if (Value[0] == TEXT('"') && Value[Value.Len() - 1] == TEXT('"'))
        {
            Value.MidInline(1, Value.Len() - 2);
        }
        if (Value.Len() > 0 && Value[0] == TEXT('='))
        {
            Value.MidInline(1);
        }
    }
    return Value == TEXT("?") ? nullptr : IConsoleManager::Get().FindConsoleVariable(*OutName);
}

// Why Command cannot be run as written, or an empty string. Reading a variable (its name alone, or with ?) still runs.
inline FString McpReadOnlyCvarRefusal(const FString& Command)
{
    FString Name;
    const IConsoleVariable* Variable = McpConsoleAssignedVariable(Command, Name);
    if (!Variable || !Variable->TestFlags(ECVF_ReadOnly))
    {
        return FString();
    }
    return FString::Printf(TEXT("%s is read only while the editor runs (it is %s): it takes its value at startup. Set it as a project ")
                           TEXT("setting (configure_rendering, or set_project_setting on the settings class that owns it), then restart the ")
                           TEXT("editor (control_editor restart_editor)."), *Name, *Variable->GetString());
}
