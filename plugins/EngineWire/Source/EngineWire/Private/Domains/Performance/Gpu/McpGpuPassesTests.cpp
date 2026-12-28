// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/Gpu/McpGpuPasses.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "RHI.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGpuPassesTest, "EngineWire.Performance.GpuPasses", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What each pass of a frame costs the graphics card is read out of the engine's own lines, in the form of UE 5.6 and later and in the
// one before, and a benchmark of the graphics card alone brings it.
bool FMcpGpuPassesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const TArray<FMcpGpuPass> Now = FMcpGpuPasses::Read({TEXT("GPU Profile for Frame 11002 - Graphics pipeline 0 - GPU 0"), TEXT("    - Frame Time                    : 16.91ms"),
        TEXT("100.0% 16.91ms + 0.20 Wait   <root>"), TEXT("   99.4% 16.80ms   Scene"), TEXT("       7.0%  1.19ms   Light Attenuation ShadowMask  "), TEXT("    0.0%  0.00ms   3 Other Children")});
    TestEqual(TEXT("the passes alone are read"), Now.Num(), 4);
    if (Now.Num() == 4)
    {
        TestTrue(TEXT("what is waited for counts to the pass"), Now[0].Name == TEXT("<root>") && FMath::IsNearlyEqual(Now[0].Ms, 17.11, 1e-6) && Now[0].Depth == 0);
        TestTrue(TEXT("one inside another is one deeper"), Now[1].Name == TEXT("Scene") && Now[1].Depth == 1 && Now[1].Percent == 99.4);
        TestTrue(TEXT("a small share, padded, is as deep as it is"), Now[2].Name == TEXT("Light Attenuation ShadowMask") && Now[2].Depth == 2 && Now[2].Ms == 1.19);
    }
    const TArray<FMcpGpuPass> Older = FMcpGpuPasses::Read({TEXT("Perf marker hierarchy, total GPU time 12.34ms"), TEXT("100.0%12.34ms   FRAME 1234 draws 5678 prims 9101 verts "),
        TEXT("   45.2% 5.58ms   BasePass 210 draws 30 prims 90 verts "), TEXT("       2.1% 0.26ms   HZB 1 dispatch 8 groups ")});
    TestTrue(TEXT("the older form, without its draws"), Older.Num() == 3 && Older[0].Name == TEXT("FRAME") && Older[1].Name == TEXT("BasePass") && Older[1].Depth == 1 && Older[2].Name == TEXT("HZB"));

    if (!McpRequireIsolatedTest(*this)) return false;
    const IConsoleVariable* const Window = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ProfileGPU.ShowUI"));
    const FString Shown = Window ? Window->GetString() : FString();
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Start(TEXT(R"((let b (system_control.profile_performance :control "benchmark" :type "gpu" :duration 0.5))
(return (list (> b.frames 0) (len (try b.gpuPasses (list))) (len (try b.warnings (list))))))"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Window, Shown, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 40.0)
        {
            return false;
        }
        TestTrue(TEXT("the benchmark answers"), Daily->IsDone());
        TArray<FString> Said;
        Daily->Finish().ParseIntoArrayWS(Said);
        if (Daily->bOff)
        {
            return true;
        }
        TestTrue(TEXT("with its frames"), Said.Num() == 3 && Said[0] == TEXT("1"));
        TestTrue(FString::Printf(TEXT("and the passes of one where there is a graphics API, 40 at most (%s)"), *FString::Join(Said, TEXT(" "))),
                 Said.Num() == 3 && (GUsingNullRHI ? Said[1] == TEXT("0") : FCString::Atoi(*Said[1]) > 3 && FCString::Atoi(*Said[1]) <= 40));
        TestTrue(TEXT("the profiler's window is as it was"), !Window || Window->GetString() == Shown);
        return true;
    }));
    return true;
}
#endif
