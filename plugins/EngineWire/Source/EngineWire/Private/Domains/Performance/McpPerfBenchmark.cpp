// McpPerfBenchmark.cpp — run_benchmark: every frame timed for a while, what the Event Ticks of the running game's Blueprints took of
// it (type cpu), and what each pass of a frame cost the graphics card (type gpu).

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Performance/Gpu/McpGpuPasses.h"
#include "Domains/Performance/McpPerfPrivate.h"
#include "Domains/Performance/Ticks/McpTickCosts.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Containers/Ticker.h"
#include "RHI.h"
#if __has_include("RenderTimer.h")
#include "RenderTimer.h"
#else
#include "RenderCore.h"
#endif

namespace McpPerformanceHandlers
{
bool HandleBenchmarkAction(const FPerformanceActionContext& Context)
{
    // It answered "completed" with no measurement at all, opened the GPU Visualizer (profilegpu) and wrote a stats
    // file each run. It samples every frame now and reports the times; start_profiling writes the stats file.
    double Duration = 10.0;
    Context.Payload->TryGetNumberField(TEXT("duration"), Duration);
    const double BenchmarkDuration = FMath::Clamp(Duration, 0.5, 600.0);
    FString BenchmarkType = TEXT("all");
    Context.Payload->TryGetStringField(TEXT("type"), BenchmarkType);
    const bool bCpu = BenchmarkType.Equals(TEXT("cpu"), ESearchCase::IgnoreCase) || BenchmarkType.Equals(TEXT("all"), ESearchCase::IgnoreCase);
    const bool bGpu = BenchmarkType.Equals(TEXT("gpu"), ESearchCase::IgnoreCase) || BenchmarkType.Equals(TEXT("all"), ESearchCase::IgnoreCase);
    if (!bCpu && !bGpu)
    {
        Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("type '%s' is not a benchmark type; use cpu, gpu or all."), *BenchmarkType), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const ERequestOrigin ResponseOrigin = Context.ResponseOrigin;
    Context.Bridge.SendProgressUpdate(
        Context.RequestId, 0.0f,
        FString::Printf(TEXT("Benchmark running for %.0fs"), BenchmarkDuration),
        true, ResponseOrigin);

    struct FSamples { double Elapsed = 0.0; int32 Frames = 0; double FrameMs = 0.0; double WorstMs = 0.0; double BestMs = TNumericLimits<double>::Max();
                      double GameMs = 0.0; double RenderMs = 0.0; double GpuMs = 0.0; TUniquePtr<FMcpGpuPasses> Passes; };
    const TSharedRef<FSamples> Samples = MakeShared<FSamples>();
    // In Play it also says which Blueprints' Event Ticks the frame went to.
    const TSharedPtr<FMcpTickCosts> Ticks = bCpu && McpHandlerUtils::GetPlayWorld() ? MakeShared<FMcpTickCosts>() : TSharedPtr<FMcpTickCosts>();
    TWeakObjectPtr<UEngineWireSubsystem> WeakThis(&Context.Bridge);
    // With gpu alone one frame more is taken apart. Its passes can be named after content: a caller held to paths is not told of them.
    const bool bPasses = bGpu && !bCpu && !GUsingNullRHI && !McpCapabilityPrincipal::ActiveRequestIsPathRestricted();
    const FString RequestId = Context.RequestId;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket = Context.RequestingSocket;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
        [WeakThis, RequestingSocket, RequestId, BenchmarkDuration, ResponseOrigin, Samples, Ticks, bCpu, bGpu, bPasses](float DeltaSeconds)
        {
            UEngineWireSubsystem* Subsystem = WeakThis.Get();
            if (!Subsystem)
            {
                return false;
            }
            if (Samples->Passes.IsValid() && !Samples->Passes->IsDone())
            {
                return true;
            }
            // The first tick closes the frame the request arrived in; neither it nor its time is counted (a slow one was longer than a
            // short benchmark, which then ended with no frame).
            const bool bArrival = Samples->Elapsed == 0.0;
            if (!bArrival && !Samples->Passes.IsValid())
            {
                const double Ms = DeltaSeconds * 1000.0;
                ++Samples->Frames;
                Samples->FrameMs += Ms;
                Samples->WorstMs = FMath::Max(Samples->WorstMs, Ms);
                Samples->BestMs = FMath::Min(Samples->BestMs, Ms);
                Samples->GameMs += FPlatformTime::ToMilliseconds(GGameThreadTime);
                Samples->RenderMs += FPlatformTime::ToMilliseconds(GRenderThreadTime);
                Samples->GpuMs += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
            }
            Samples->Elapsed += Samples->Passes.IsValid() ? 0.0f : bArrival ? 1e-4f : FMath::Max(DeltaSeconds, 1e-4f);
            if (Samples->Elapsed < BenchmarkDuration)
            {
                return true;
            }
            if (bPasses && !Samples->Passes.IsValid())
            {
                Samples->Passes = MakeUnique<FMcpGpuPasses>();
                return true;
            }
            const double Frames = FMath::Max(1, Samples->Frames);
            TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
            Resp->SetNumberField(TEXT("duration"), Samples->Elapsed);
            Resp->SetNumberField(TEXT("frames"), Samples->Frames);
            Resp->SetNumberField(TEXT("averageFps"), Samples->FrameMs > 0.0 ? 1000.0 * Samples->Frames / Samples->FrameMs : 0.0);
            if (bCpu)
            {
                Resp->SetNumberField(TEXT("averageFrameMs"), Samples->FrameMs / Frames);
                Resp->SetNumberField(TEXT("worstFrameMs"), Samples->WorstMs);
                Resp->SetNumberField(TEXT("bestFrameMs"), Samples->Frames > 0 ? Samples->BestMs : 0.0);
                Resp->SetNumberField(TEXT("gameThreadMs"), Samples->GameMs / Frames);
                Resp->SetNumberField(TEXT("renderThreadMs"), Samples->RenderMs / Frames);
            }
            if (bGpu)
            {
                Resp->SetNumberField(TEXT("gpuMs"), Samples->GpuMs / Frames);
                // GPU timing off reads 0, which fit_frame_budget refuses; a benchmark still answers, and says so.
                if (Samples->GpuMs <= 0.0)
                {
                    Resp->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray({FString(TEXT(
                        "The GPU's frame time reads 0 here, so gpuMs measured nothing: turn GPU timing on "
                        "(system_control enable_gpu_timing) and call again."))}));
                }
                if (Samples->Passes.IsValid())
                {
                    Samples->Passes->DescribeInto(Resp.ToSharedRef());
                    Samples->Passes.Reset(); // its settings are put back before the reply goes
                }
            }
            // Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal,
            // change watch, undo block, journal), which a reply sent straight from here would skip.
            Subsystem->RunLatentReply(RequestId, TEXT("system_control run_benchmark"), [Subsystem, RequestingSocket, RequestId, ResponseOrigin, Samples, Ticks, Resp]() {
                if (Ticks.IsValid()) { Ticks->DescribeInto(Resp.ToSharedRef(), McpHandlerUtils::GetPlayWorld(), Samples->Frames); } // of its caller's own
                Subsystem->SendAutomationResponse(RequestingSocket, RequestId, true,
                    FString::Printf(TEXT("Benchmark completed: %d frames over %.1fs"), Samples->Frames, Samples->Elapsed),
                    Resp, FString(), ResponseOrigin);
            });
            return false;
        }));
    return true;
}
}
