// Copyright (c) 2025 EngineWire Contributors
//
// configure_display's quality, resolution and fullscreen, and control_editor's set_viewport_resolution, change a display
// setting through console_command by a console variable they name themselves: a quality group, r.SetRes,
// r.FullScreenMode. A caller held to paths sets no console variable it names (McpConsoleRefusal.h), since those are every
// caller's settings and some name the files, programs or hosts the editor uses. The command such an action runs is
// named here while it runs, so the caller may change that display setting.
#pragma once

#include "CoreMinimal.h"

class FMcpConsoleNamedSetting
{
public:
    explicit FMcpConsoleNamedSetting(const FString& InCommand)
        : Command(InCommand.TrimStartAndEnd())
        , Outer(Top())
    {
        Top() = this;
    }
    ~FMcpConsoleNamedSetting()
    {
        Top() = Outer;
    }
    FMcpConsoleNamedSetting(const FMcpConsoleNamedSetting&) = delete;
    FMcpConsoleNamedSetting& operator=(const FMcpConsoleNamedSetting&) = delete;

    // Whether InCommand is, word for word, the command a running action named itself.
    static bool Names(const FString& InCommand)
    {
        const FString Trimmed = InCommand.TrimStartAndEnd();
        for (const FMcpConsoleNamedSetting* Each = Top(); Each; Each = Each->Outer)
        {
            if (Each->Command.Equals(Trimmed, ESearchCase::CaseSensitive))
            {
                return true;
            }
        }
        return false;
    }

private:
    // Console commands run on the game thread.
    static const FMcpConsoleNamedSetting*& Top()
    {
        static const FMcpConsoleNamedSetting* Current = nullptr;
        return Current;
    }

    const FString Command;
    const FMcpConsoleNamedSetting* const Outer;
};
