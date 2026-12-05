// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Insights/Triage/McpTriage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTriageTest, "EngineWire.Insights.Triage",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTriageTest::RunTest(const FString&)
{
    using namespace McpTriage;
    // Frames 1..100 ms: nearest-rank percentiles, and the hitches over twice the 50 ms median.
    TArray<double> Ms;
    for (int32 Value = 1; Value <= 100; ++Value)
    {
        Ms.Add(Value);
    }
    FFrameStats Stats = FrameStats(Ms, 0.0);
    TestEqual(TEXT("p50"), Stats.P50Ms, 50.0);
    TestEqual(TEXT("p95"), Stats.P95Ms, 95.0);
    TestEqual(TEXT("p99"), Stats.P99Ms, 99.0);
    TestEqual(TEXT("mean"), Stats.MeanMs, 50.5);
    TestEqual(TEXT("no frame over 100"), Stats.Hitches.Num(), 0);
    TestEqual(TEXT("over 90"), FrameStats(Ms, 90.0).Hitches.Num(), 10);

    // A frame of 10 s: Tick 0-10 holds Physics 1-4 (which holds Physics again, 2-3) and Render 5-9.
    const TArray<FSpan> Spans = {{0.0, 10.0, 0, 1}, {1.0, 4.0, 1, 2}, {2.0, 3.0, 2, 2}, {5.0, 9.0, 1, 3}, {10.0, 12.0, 0, 3}};
    const TMap<uint32, FTimerTime> Times = TimerTimes(Spans);
    TestEqual(TEXT("tick exclusive"), Times[1].Exclusive, 3.0);
    TestEqual(TEXT("tick inclusive"), Times[1].Inclusive, 10.0);
    TestEqual(TEXT("physics exclusive"), Times[2].Exclusive, 3.0);
    TestEqual(TEXT("physics inclusive once"), Times[2].Inclusive, 3.0);
    TestEqual(TEXT("physics ran twice"), Times[2].Count, 2);
    TestEqual(TEXT("render, nested then outermost"), Times[3].Exclusive, 6.0);

    // A Linux crash and a Windows ensure as the engine logs them.
    const TArray<FString> Log = {
        TEXT("[2026.11.23-10.00.00:000][100]LogWorld: Display: ticking"),
        TEXT("[2026.11.23-10.00.01:000][101]LogCore: Error: === Critical error: ==="),
        TEXT("[2026.11.23-10.00.01:000][101]LogCore: Error: Assertion failed: Index >= 0 [File:Runtime/Core/Public/Containers/Array.h] [Line: 771]"),
        TEXT("[2026.11.23-10.00.01:000][101]LogCore: Error: "),
        TEXT("[2026.11.23-10.00.01:000][101]LogCore: Error: [Callstack] 0x00007f0000000001 libUnrealEditor-Core.so!FDebug::CheckVerifyFailedImpl2(char const*, char16_t const*, int) [/UE/Engine/Source/Runtime/Core/Private/Misc/AssertionMacros.cpp:741]"),
        TEXT("[2026.11.23-10.00.01:000][101]LogCore: Error: [Callstack] 0x00007f0000000002 libUnrealEditor-MyGame.so!UInventory::Take(int) [/Project/Source/MyGame/Inventory.cpp:42]"),
        TEXT("[2026.11.23-10.00.01:000][101]LogCore: Error: [Callstack] 0x00007f0000000003 libUnrealEditor-MyGame.so!APlayerPawn::Tick(float) [/Project/Source/MyGame/PlayerPawn.cpp:88]"),
        TEXT("[2026.11.23-10.00.01:000][101]LogCore: Error: [Callstack] 0x00007f0000000004 libUnrealEditor-Engine.so!AActor::TickActor(float, ELevelTick, FActorTickFunction&) [/UE/Engine/Source/Runtime/Engine/Private/Actor.cpp:1500]"),
        TEXT("[2026.11.23-10.00.01:000][101]LogExit: Executing StaticShutdownAfterError"),
        TEXT("[2026.11.23-10.00.02:000][102]LogOutputDevice: Error: Ensure condition failed: Health > 0 [File:D:\\Project\\Source\\MyGame\\Health.cpp] [Line: 12]"),
        TEXT("[2026.11.23-10.00.02:000][102]LogOutputDevice: Error: Stack: "),
        TEXT("[2026.11.23-10.00.02:000][102]LogOutputDevice: Error: [Callstack] 0x00007ff600000001 UnrealEditor-MyGame.dll!UHealth::Damage() [D:\\Project\\Source\\MyGame\\Health.cpp:12]"),
        TEXT("[2026.11.23-10.00.02:000][102]LogOutputDevice: Error: [Callstack] 0x00007ff600000002 UnrealEditor-CoreUObject.dll!UnknownFunction []"),
    };
    const TArray<FCrash> Crashes = ParseLog(Log, TEXT("test.log"));
    TestEqual(TEXT("two blocks"), Crashes.Num(), 2);
    if (Crashes.Num() == 2)
    {
        TestEqual(TEXT("an assert"), Crashes[0].Kind, FString(TEXT("assert")));
        TestTrue(TEXT("its message"), Crashes[0].Message.StartsWith(TEXT("Assertion failed: Index >= 0")));
        TestEqual(TEXT("four frames"), Crashes[0].Frames.Num(), 4);
        TestEqual(TEXT("time"), Crashes[0].Time, FString(TEXT("2026.11.23-10.00.01:000")));
        TestEqual(TEXT("frame file"), Crashes[0].Frames[1].File, FString(TEXT("/Project/Source/MyGame/Inventory.cpp")));
        TestEqual(TEXT("frame line"), Crashes[0].Frames[1].Line, 42);
        TestEqual(TEXT("signature skips the assert machinery"), Signature(Crashes[0], 2),
                  FString(TEXT("UnrealEditor-MyGame!UInventory::Take(int) < UnrealEditor-MyGame!APlayerPawn::Tick(float)")));
        TestEqual(TEXT("an ensure"), Crashes[1].Kind, FString(TEXT("ensure")));
        TestEqual(TEXT("windows file with a drive"), Crashes[1].Frames[0].File, FString(TEXT("D:\\Project\\Source\\MyGame\\Health.cpp")));
        TestEqual(TEXT("a frame with no symbols keeps its module"), Signature(Crashes[1]), FString(TEXT("UnrealEditor-MyGame!UHealth::Damage() < UnrealEditor-CoreUObject!?")));
    }

    // A fatal error's callstack as Linux writes it: bare lines with no log head, offsets that move from build to build.
    const TArray<FString> Fatal = {
        TEXT("[2026.11.23-06.54.38:442][502]LogCore: === Critical error: ==="),
        TEXT("Unhandled Exception: SIGSEGV: invalid attempt to write memory at address 0x0000000000000003"),
        TEXT(""),
        TEXT("[2026.11.23-06.54.38:442][502]LogCore: Fatal error: [File:./Runtime/CoreUObject/Private/Serialization/AsyncPackageLoader.cpp] [Line: 597] "),
        TEXT("Requesting async load when async loading is not allowed (after shutdown)."),
        TEXT("0x00007fbb3a1b23ad libUnrealEditor-CoreUObject.so!_Z16LoadPackageAsyncRK12FPackagePath(+0x8c)"),
        TEXT("0x00007fbb3a6de1e3 libUnrealEditor-CoreUObject.so!UnknownFunction(0xade1e2)"),
        TEXT("0x00007fb9ba50a148 libUnrealEditor-EaseCurveTool.so!UnknownFunction(0x15b147)"),
        TEXT("[2026.11.23-06.54.39:000][503]LogExit: Executing StaticShutdownAfterError"),
        TEXT("Ensure condition failed: VertexColorMaterial [File:ModelingComponentsModule.cpp] [Line: 27]"),
    };
    const TArray<FCrash> Bare = ParseLog(Fatal, TEXT("fatal.log"));
    TestEqual(TEXT("a crash and an ensure"), Bare.Num(), 2);
    if (Bare.Num() == 2)
    {
        TestEqual(TEXT("the bare frames are read"), Bare[0].Frames.Num(), 3);
        TestEqual(TEXT("the signature drops offsets"), Signature(Bare[0], 2), FString(TEXT("UnrealEditor-CoreUObject!_Z16LoadPackageAsyncRK12FPackagePath < UnrealEditor-CoreUObject!?")));
        TestEqual(TEXT("an ensure logged over two lines takes the first line's time"), Bare[1].Time, FString(TEXT("2026.11.23-06.54.39:000")));
    }
    return true;
}
#endif
