// Copyright (c) 2025 EngineWire Contributors
//
// Looks (McpLook.h): a view captured until what it shows has stopped changing.
//
// A capture draws the view with a view state of its own, at a held world clock and under the console variables of
// McpLookCaptureScope.h, so two captures of an unchanged, built scene are the same frame. The view is captured again
// until two in a row agree: what the renderer is still building over its first frames (streamed mips, the history of
// a fresh view) shows as a difference and is waited out.
#include "Domains/Inspect/Look/McpLook.h"

#include "HAL/PlatformTime.h"

namespace McpLook
{
FSettledCapture CaptureSettled(UWorld* World, const FView& View, int32 WarmupFrames, double PixelsPerDegree)
{
    FSettledCapture Out;
    // One deadline for every frame of every capture: what is still precaching when it passes is drawn as it stands.
    const double Deadline = FPlatformTime::Seconds() + BuildWaitSeconds;
    bool bBuildCut = false;
    TArray<FLinearColor> Previous = Capture(World, View, WarmupFrames, Deadline, bBuildCut);
    Out.Captures = Previous.Num() > 0 ? 1 : 0;
    while (Previous.Num() > 0 && Out.Captures < MaxSettleCaptures && !bBuildCut)
    {
        TArray<FLinearColor> Next = Capture(World, View, WarmupFrames, Deadline, bBuildCut);
        if (Next.Num() != Previous.Num())
        {
            break;
        }
        ++Out.Captures;
        McpFlip::FResult Between;
        FString Error;
        if (!Compare(Previous, Next, View.Size, View.Source, PixelsPerDegree, McpFlip::ETone::Aces, Between, Error))
        {
            break;
        }
        Out.Residual = Between.Stats.Mean;
        Out.NonFinitePixels = Between.NonFinitePixels;
        Previous = MoveTemp(Next);
        if (Out.Residual <= SettledResidual)
        {
            Out.bSettled = true;
            break;
        }
    }
    if (bBuildCut)
    {
        Out.bSettled = false;
        Out.NotSettledWhy = FString::Printf(TEXT("pipelines the view needs were still being precached after %.0f s, so the frame may miss "
                                                 "what they draw (it was not captured again)"), BuildWaitSeconds);
    }
    Out.Pixels = MoveTemp(Previous);
    return Out;
}
} // namespace McpLook
