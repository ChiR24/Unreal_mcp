// Copyright (c) 2025 EngineWire Contributors
//
// The editor's console commands act on its content without a path: TRANSACTION UNDO takes back another team's step,
// ACTOR and SET change actors in any level. A caller held to paths runs only what changes no content: the display
// commands, and console variables to read. A variable it names is every caller's setting, and some name the files,
// programs or hosts the editor then uses (r.DumpGPU.Directory, renderdoc.BinaryPath,
// http.UrlPatternsToMockResponse), so it sets only the display settings an action names (McpConsoleNamedSetting.h).
#pragma once

#include "CoreMinimal.h"
#include "Domains/ConsoleCommand/McpConsoleNamedSetting.h"
#include "Domains/ConsoleCommand/McpConsolePrivate.h"
#include "Domains/ConsoleCommand/McpConsoleReadOnly.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Render/McpViewportStats.h"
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
    // A Stat verb writes or reads a stats file, or switches the stats system for every caller (McpIsStatVerb).
    if (Name.Equals(TEXT("stat"), ESearchCase::IgnoreCase))
    {
        FString Verb = Trimmed.Mid(Gap).TrimStart();
        int32 End = 0;
        while (End < Verb.Len() && !FChar::IsWhitespace(Verb[End]))
        {
            ++End;
        }
        Verb.LeftInline(End);
        if (McpIsStatVerb(Verb))
        {
            return FString::Printf(TEXT("'stat %s' writes or reads a stats file or switches the stats system for every caller, ")
                                   TEXT("and a caller held to paths runs only the stat groups to show. A caller not held to ")
                                   TEXT("paths can run it. Nothing was run."), *Verb);
        }
    }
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
        FString Assigned;
        if (!McpConsoleAssignedVariable(Trimmed, Assigned) || FMcpConsoleNamedSetting::Names(Trimmed))
        {
            return FString();
        }
        return FString::Printf(TEXT("'%s' sets a console variable: every caller's setting, and some name the files, programs or hosts the ")
                               TEXT("editor then uses. A caller held to paths reads them (the name alone) and changes the display through ")
                               TEXT("configure_display and configure_performance. A caller not held to paths can set it. Nothing was run."),
                               *Name);
    }
    return FString::Printf(TEXT("'%s' is not a console variable or a display command (stat, show, viewmode), and a caller held to ")
                           TEXT("paths runs only those: other console commands change the editor's content without its paths. Use ")
                           TEXT("the dedicated tool, which keeps to them. Nothing was run."), *Name);
}

// Why the running caller may not run Command, or an empty string, with the code in OutCode: an app signed in from outside
// this machine (REMOTE_NOT_PERMITTED) or a caller held to paths (PATH_NOT_PERMITTED). Live Coding (LiveCoding,
// LiveCoding.Compile, and LiveCoding.ConsolePath, the program it starts) compiles C++, and Module (Load, Unload, Reload,
// Recompile) loads or compiles native modules: code that runs on this computer and reaches every package and file the
// editor can.
inline FString McpNativeCodeConsoleRefusal(const FString& Command, FString& OutCode)
{
    const bool bRemote = McpCapabilityPrincipal::ActiveRequestIsRemote();
    if (!bRemote && !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return FString();
    }
    // The name up to its first character that is not a letter or digit: LiveCoding.Compile is a LiveCoding command.
    const FString Trimmed = Command.TrimStartAndEnd();
    int32 End = 0;
    while (End < Trimmed.Len() && FChar::IsAlnum(Trimmed[End]))
    {
        ++End;
    }
    const FString Name = Trimmed.Left(End);
    if (!Name.Equals(TEXT("LiveCoding"), ESearchCase::IgnoreCase) && !Name.Equals(TEXT("Module"), ESearchCase::IgnoreCase))
    {
        return FString();
    }
    OutCode = bRemote ? TEXT("REMOTE_NOT_PERMITTED") : TEXT("PATH_NOT_PERMITTED");
    return FString::Printf(TEXT("%s cannot run %s commands: they compile or load native code on this computer. Nothing was run."),
                           bRemote ? TEXT("An app signed in from outside this machine") : TEXT("A caller held to paths"), *Name);
}

// Whether console_command refuses Command before it runs: blocked for security, a read-only variable assigned, a
// command that compiles or loads native code sent by a remote app or a path-limited caller, or a command a path-limited
// caller may not run. A command Command hands on (ServerExec, SendToConsole, SetBind) is held to the same rules. OutWhy
// and OutCode say which.
inline bool McpConsoleRefusal(const FString& Command, FString& OutWhy, FString& OutCode)
{
    if (ConsoleCommandSecurity::IsBlockedCommand(Command))
    {
        OutWhy = TEXT("Command blocked for security");
        OutCode = TEXT("COMMAND_BLOCKED");
    }
    // A command IsBlockedCommand lets through nests at most MAX_FORWARDS forwarders, so this ends.
    for (FString Each = Command, Next; OutCode.IsEmpty(); Each = MoveTemp(Next))
    {
        if (const FString Native = McpNativeCodeConsoleRefusal(Each, OutCode); !Native.IsEmpty())
        {
            OutWhy = Native;
        }
        else if (const FString ReadOnly = McpReadOnlyCvarRefusal(Each); !ReadOnly.IsEmpty())
        {
            OutWhy = ReadOnly;
            OutCode = TEXT("CVAR_READ_ONLY");
        }
        else if (const FString Outside = McpPathLimitedConsoleRefusal(Each); !Outside.IsEmpty())
        {
            OutWhy = Outside;
            OutCode = TEXT("PATH_NOT_PERMITTED");
        }
        else if (!ConsoleCommandSecurity::ForwardedCommand(Each, Next))
        {
            break;
        }
    }
    return !OutCode.IsEmpty();
}
