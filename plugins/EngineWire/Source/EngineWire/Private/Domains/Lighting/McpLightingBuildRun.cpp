#include "Domains/Lighting/McpLightingBuildRun.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "HAL/PlatformTime.h"

namespace McpLightingBuildRun
{
namespace
{
constexpr double ProgressEverySeconds = 5.0;

// What the editor's lighting delegates said about this build. Every field is read and written on the game thread.
struct FRun
{
    FDelegateHandle Succeeded;
    FDelegateHandle Failed;
    FDelegateHandle Kept;
    bool bSucceeded = false;
    bool bFailed = false;
    bool bKept = false;
    bool bCancelRequested = false;
    bool bEnded = false;
    double StartSeconds = 0.0;
    double LastProgressSeconds = 0.0;
    TFunction<void(double)> OnProgress;
    TFunction<void(const FEnded&)> OnEnded;
};

void Unbind(FRun& Run)
{
    FEditorDelegates::OnLightingBuildSucceeded.Remove(Run.Succeeded);
    FEditorDelegates::OnLightingBuildFailed.Remove(Run.Failed);
    FEditorDelegates::OnLightingBuildKept.Remove(Run.Kept);
}

// One editor tick: has the build ended? The editor ticks the build itself (UUnrealEdEngine::Tick), and a build that
// succeeds reports Succeeded then Kept in that one tick, so between ticks the flags are settled. Succeeded without Kept
// while the build still runs is a build waiting for Apply Now (auto-apply off, or Play running): it waits for a person.
bool Tick(const TSharedRef<FRun>& Run)
{
    const double Now = FPlatformTime::Seconds();
    const bool bRunning = GEditor && GEditor->IsLightingBuildCurrentlyRunning();
    const bool bWaitingToApply = bRunning && Run->bSucceeded && !Run->bKept && !Run->bFailed;
    if (bRunning && !bWaitingToApply)
    {
        if (Run->OnProgress && Now - Run->LastProgressSeconds >= ProgressEverySeconds)
        {
            Run->LastProgressSeconds = Now;
            Run->OnProgress(Now - Run->StartSeconds);
        }
        return true;
    }
    Run->bEnded = true;
    Unbind(*Run);
    FEnded Ended;
    Ended.bBuilt = Run->bSucceeded && !Run->bFailed;
    Ended.bApplied = Ended.bBuilt && Run->bKept;
    Ended.bCancelled = Run->bCancelRequested && !Ended.bApplied;
    Ended.Seconds = Now - Run->StartSeconds;
    if (Run->bCancelRequested && GEditor)
    {
        // The flag outlives the build: left set, the next lighting build would stop before it starts.
        GEditor->SetMapBuildCancelled(false);
    }
    TFunction<void(const FEnded&)> OnEnded = MoveTemp(Run->OnEnded);
    if (OnEnded)
    {
        OnEnded(Ended);
    }
    return false;
}
}

TFunction<void()> Start(ELightingBuildQuality Quality, TFunction<void(double Seconds)> OnProgress,
    TFunction<void(const FEnded&)> OnEnded, FString& OutError)
{
    if (!GEditor)
    {
        OutError = TEXT("The editor is not available.");
        return {};
    }
    if (GEditor->IsLightingBuildCurrentlyRunning())
    {
        OutError = TEXT("A lighting build is already running. Wait for it to end, or cancel it, before starting another.");
        return {};
    }
    const TSharedRef<FRun> Run = MakeShared<FRun>();
    Run->OnProgress = MoveTemp(OnProgress);
    Run->OnEnded = MoveTemp(OnEnded);
    Run->StartSeconds = FPlatformTime::Seconds();
    Run->LastProgressSeconds = Run->StartSeconds;
    Run->Succeeded = FEditorDelegates::OnLightingBuildSucceeded.AddLambda([Run]() { Run->bSucceeded = true; });
    Run->Failed = FEditorDelegates::OnLightingBuildFailed.AddLambda([Run]() { Run->bFailed = true; });
    Run->Kept = FEditorDelegates::OnLightingBuildKept.AddLambda([Run]() { Run->bKept = true; });

    // A cancel of an earlier build that never cleared it would stop this one at once.
    GEditor->SetMapBuildCancelled(false);
    FLightingBuildOptions Options;
    Options.QualityLevel = Quality;
    GEditor->BuildLighting(Options);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Tick(Run); }), 0.25f);

    return [Run]()
    {
        // As the build notification's Cancel does while Lightmass runs: the export and Swarm stop on this flag, and the
        // build ends failed with "Lighting build canceled".
        if (!Run->bEnded && GEditor && GEditor->IsLightingBuildCurrentlyRunning())
        {
            Run->bCancelRequested = true;
            GEditor->SetMapBuildCancelled(true);
        }
    };
}
}
