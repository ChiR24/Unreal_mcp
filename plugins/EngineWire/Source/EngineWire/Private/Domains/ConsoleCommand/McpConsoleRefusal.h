// Copyright (c) 2025 EngineWire Contributors
//
// The editor's console commands act on its content without a path: TRANSACTION UNDO takes back another team's step,
// ACTOR and SET change actors in any level. A caller held to paths runs only what changes no content: console variables
// (read or set) and the display commands.
#pragma once

#include "CoreMinimal.h"
#include "Domains/ConsoleCommand/McpConsolePrivate.h"
#include "Domains/ConsoleCommand/McpConsoleReadOnly.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/IConsoleManager.h"

// Why the running caller may not run Command, or an empty string.
inline FString McpPathLimitedConsoleRefusal(const FString& Command)
{
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return FString();
    }
    // The name ends at the first whitespace of any kind, as the console splits it.
    const FString Trimmed = Command.TrimStartAndEnd();
    int32 Gap = 0;
    while (Gap < Trimmed.Len() && !FChar::IsWhitespace(Trimmed[Gap]))
    {
        ++Gap;
    }
    const FString Name = Trimmed.Left(Gap);
    static const TCHAR* const Display[] = {TEXT("stat"), TEXT("show"), TEXT("viewmode")};
    for (const TCHAR* Each : Display)
    {
        if (Name.Equals(Each, ESearchCase::IgnoreCase))
        {
            return FString();
        }
    }
    if (IConsoleManager::Get().FindConsoleVariable(*Name))
    {
        return FString();
    }
    return FString::Printf(TEXT("'%s' is not a console variable or a display command (stat, show, viewmode), and a caller held to ")
                           TEXT("paths runs only those: other console commands change the editor's content without its paths. Use ")
                           TEXT("the dedicated tool, which keeps to them. Nothing was run."), *Name);
}

// Whether console_command refuses Command before it runs: blocked for security, a read-only variable assigned, or a
// command a path-limited caller may not run. OutWhy and OutCode say which.
inline bool McpConsoleRefusal(const FString& Command, FString& OutWhy, FString& OutCode)
{
    if (ConsoleCommandSecurity::IsBlockedCommand(Command))
    {
        OutWhy = TEXT("Command blocked for security");
        OutCode = TEXT("COMMAND_BLOCKED");
    }
    else if (const FString ReadOnly = McpReadOnlyCvarRefusal(Command); !ReadOnly.IsEmpty())
    {
        OutWhy = ReadOnly;
        OutCode = TEXT("CVAR_READ_ONLY");
    }
    else if (const FString Outside = McpPathLimitedConsoleRefusal(Command); !Outside.IsEmpty())
    {
        OutWhy = Outside;
        OutCode = TEXT("PATH_NOT_PERMITTED");
    }
    return !OutCode.IsEmpty();
}
