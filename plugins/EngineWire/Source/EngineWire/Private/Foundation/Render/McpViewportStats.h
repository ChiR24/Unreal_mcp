#pragma once

#include "CoreMinimal.h"
#include "Editor.h"
#include "Engine/GameViewportClient.h"
#include "LevelEditorViewport.h"

// Whether a stat is on screen in the viewport a Stat command lands on (UnrealEdSrv.cpp): the running game's, else the
// level viewport used last. Stat commands toggle, so a "show" checks this first or it hides a stat that is already up.
inline bool McpIsStatShown(const FString& Stat)
{
    if (GEditor && GEditor->GameViewport && !GEditor->GameViewport->IsSimulateInEditorViewport())
    {
        return GEditor->GameViewport->IsStatEnabled(Stat);
    }
    const FLevelEditorViewportClient* Client =
        GLastKeyLevelEditingViewportClient ? GLastKeyLevelEditingViewportClient : GCurrentLevelEditingViewportClient;
    return Client && Client->IsRealtime() && Client->ShouldShowStats() && Client->IsStatEnabled(Stat);
}

// Whether Name is one of the Stat command's own verbs (the engine's StatsCommand.cpp), which act instead of showing a stat
// group: a file capture (startfile, stopfile and their raw forms) writes a stats file outside content and stops whichever
// capture runs, testfile reads one, the dumps log every stat, testdisable and toggledebug switch the stats system for every
// caller, namedmarker marks the capture. Matched by prefix. group (group none, group enable X) switches which groups are
// collected for every caller; it is matched as the whole word, so a stat group whose name starts with it still shows.
inline bool McpIsStatVerb(const FString& Name)
{
    for (const TCHAR* Verb : {TEXT("startfile"), TEXT("stopfile"), TEXT("testfile"), TEXT("testdisable"), TEXT("dump"),
                              TEXT("toggledebug"), TEXT("namedmarker")})
    {
        if (Name.StartsWith(Verb, ESearchCase::IgnoreCase))
        {
            return true;
        }
    }
    return Name.Equals(TEXT("group"), ESearchCase::IgnoreCase);
}
