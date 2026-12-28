#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Performance/McpPerfPrivate.h"
#include "Foundation/Render/McpConsoleVariableWrite.h"
#include "Foundation/Render/McpViewportStats.h"

#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "RHI.h"
#if __has_include("RenderTimer.h")
#include "RenderTimer.h"
#else
#include "RenderCore.h"
#endif
#include "HAL/IConsoleManager.h"
#include "UnrealClient.h"
#if __has_include("ViewportClient.h")
#include "ViewportClient.h"
#endif

#include "Editor/UnrealEd/Public/Editor.h"

namespace McpPerformanceHandlers
{
namespace
{
// 'stat X' only toggles, so enabled:false used to switch an overlay ON when it was off. Read the
// viewport's state (engine stats and stat groups both report through IsStatEnabled) and exec only
// when it differs, which gives set semantics.
bool SetStatOverlay(const FPerformanceActionContext& Context, const FString& Stat, bool bEnabled)
{
    // Read where a Stat command lands, the running game's viewport during Play: the level viewport read here was the
    // wrong one then, so a second show hid the overlay and a hide could show it.
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        return true;
    }
    const bool bWasEnabled = McpIsStatShown(Stat);
    if (bWasEnabled != bEnabled)
    {
        GEngine->Exec(World, *FString::Printf(TEXT("stat %s"), *Stat));
    }
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetBoolField(TEXT("enabled"), bEnabled);
    Resp->SetBoolField(TEXT("changed"), bWasEnabled != bEnabled);
    Context.Bridge.SendAutomationResponse(Context.RequestingSocket, Context.RequestId, true,
        FString::Printf(TEXT("Stat '%s' %s"), *Stat, bEnabled ? TEXT("shown") : TEXT("hidden")), Resp);
    return true;
}
bool IsValidStatCategory(const FString& Category)
{
    for (int32 Index = 0; Index < Category.Len(); ++Index)
    {
        const TCHAR Character = Category[Index];
        if (!FChar::IsAlnum(Character) && Character != TEXT('_'))
        {
            return false;
        }
    }
    // A verb of the Stat command acts instead of drawing: startfile writes a stats file, stopfile ends whichever capture runs.
    return !McpIsStatVerb(Category);
}
}

bool HandleProfilingAction(const FPerformanceActionContext& Context)
{
    if (HandleMemoryReportAction(Context))
    {
        return true;
    }

    if (Context.Lower == TEXT("read_profile"))
    {
        return HandleReadCsvProfile(Context);
    }
    // format csv runs the CSV profiler (a plain table per frame under Saved/Profiling/CSV, which read_profile summarizes)
    // instead of the stats file nothing here reads.
    // A stop with no format stops what the last start ran (a CSV capture was left running by a bare stop_profiling), while
    // that capture runs: once a stop or the start's duration ended it, a bare stop is the stats file again.
    static bool bLastStartCsv = false;
    FString Format;
    const bool bCsv = Context.Payload->TryGetStringField(TEXT("format"), Format) && !Format.IsEmpty()
        ? Format.Equals(TEXT("csv"), ESearchCase::IgnoreCase)
        : Context.Lower == TEXT("stop_profiling") && bLastStartCsv;
    if (!GEditor && (Context.Lower == TEXT("start_profiling") || Context.Lower == TEXT("stop_profiling")))
    {
        Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId, TEXT("Profiling runs in the editor, and none is running."), TEXT("NO_EDITOR"));
        return true;
    }
    if ((Context.Lower == TEXT("start_profiling") || Context.Lower == TEXT("stop_profiling")) && !McpHandlerUtils::GetEditorWorld())
    {
        Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        return true;
    }
    const TCHAR* const StopCommand = bCsv ? TEXT("csvprofile stop") : TEXT("stat stopfile");
    if (Context.Lower == TEXT("start_profiling"))
    {
        double Duration = 0.0;
        Context.Payload->TryGetNumberField(TEXT("duration"), Duration);
        GEngine->Exec(McpHandlerUtils::GetEditorWorld(), bCsv ? TEXT("csvprofile start") : TEXT("stat startfile"));
        bLastStartCsv = bCsv;
        if (Duration > 0.0)
        {
            // duration used to be ignored; stop the capture after it instead of leaving it running.
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([StopCommand, bCsv](float)
            {
                if (bCsv)
                {
                    bLastStartCsv = false;
                }
                if (GEngine && GEditor && McpHandlerUtils::GetEditorWorld())
                {
                    GEngine->Exec(McpHandlerUtils::GetEditorWorld(), StopCommand);
                }
                return false;
            }), static_cast<float>(Duration));
        }
        Context.Bridge.SendAutomationResponse(
            Context.RequestingSocket, Context.RequestId, true,
            Duration > 0.0 ? FString::Printf(TEXT("Profiling started; it stops after %.0fs"), Duration)
                           : FString(bCsv ? TEXT("CSV profile started; stop it with stop_profiling format csv") : TEXT("Profiling started; stop it with stop_profiling")), nullptr);
        return true;
    }

    if (Context.Lower == TEXT("stop_profiling"))
    {
        GEngine->Exec(McpHandlerUtils::GetEditorWorld(), StopCommand);
        if (bCsv)
        {
            bLastStartCsv = false;
        }
        Context.Bridge.SendAutomationResponse(
            Context.RequestingSocket, Context.RequestId, true,
            bCsv ? TEXT("CSV profile stopped; read_profile summarizes it once the file is written") : TEXT("Profiling stopped"), nullptr);
        return true;
    }

    if (Context.Lower == TEXT("show_fps"))
    {
        bool bEnabled = true;
        Context.Payload->TryGetBoolField(TEXT("enabled"), bEnabled);
        return SetStatOverlay(Context, TEXT("FPS"), bEnabled);
    }

    if (Context.Lower == TEXT("show_stats"))
    {
        FString Category;
        if (!Context.Payload->TryGetStringField(TEXT("category"), Category) ||
            Category.IsEmpty())
        {
            Context.Bridge.SendAutomationError(
                Context.RequestingSocket, Context.RequestId,
                TEXT("Category required. Pass a stat name such as unit, units, "
                     "fps, gpu, gfx, engine, game, threading, or any other "
                     "'stat <name>' console category."),
                TEXT("INVALID_ARGUMENT"));
            return true;
        }

        if (!IsValidStatCategory(Category))
        {
            Context.Bridge.SendAutomationError(
                Context.RequestingSocket, Context.RequestId,
                TEXT("Invalid stat category: one stat group's name (letters, digits and underscores), not a stats command ")
                TEXT("such as startfile, stopfile or a dump (start_profiling records a stats file)."),
                TEXT("INVALID_CATEGORY"));
            return true;
        }

        bool bEnabled = true;
        Context.Payload->TryGetBoolField(TEXT("enabled"), bEnabled);
        return SetStatOverlay(Context, Category, bEnabled);
    }
    if (Context.Lower == TEXT("run_benchmark"))
    {
        return HandleBenchmarkAction(Context);
    }

    if (Context.Lower == TEXT("enable_gpu_timing"))
    {
        bool bEnabled = true;
        Context.Payload->TryGetBoolField(TEXT("enabled"), bEnabled);

        // Set as the console does and read back; a code-priority Set lost to any console set without a word. The variable
        // gates GPU timing up to UE 5.7; UE 5.8 times the GPU always and has none.
        IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GPUStatsEnabled"));
        const FString NotTaken = CVar ? McpSetConsoleVariable(*CVar, bEnabled ? TEXT("1") : TEXT("0")) : FString();
        if (!NotTaken.IsEmpty())
        {
            Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId,
                FString::Printf(TEXT("r.GPUStatsEnabled %s; GPU timing was not changed."), *NotTaken), TEXT("CVAR_UNAVAILABLE"));
            return true;
        }
        // "stat gpu" toggles: run while the overlay was already up it hid it, and enabled false never hid it.
        if (UWorld* World = McpHandlerUtils::GetEditorWorld(); World && McpIsStatShown(TEXT("GPU")) != bEnabled)
        {
            GEngine->Exec(World, TEXT("stat gpu"));
        }

        TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
        Resp->SetBoolField(TEXT("enabled"), bEnabled);
        Resp->SetBoolField(TEXT("overlayShown"), McpIsStatShown(TEXT("GPU")));
        Context.Bridge.SendAutomationResponse(
            Context.RequestingSocket, Context.RequestId, true,
            FString::Printf(TEXT("GPU timing %s"),
                            bEnabled ? TEXT("enabled") : TEXT("disabled")),
            Resp);
        return true;
    }

    return false;
}
}
