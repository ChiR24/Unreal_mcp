// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"
#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

#include "AudioDefines.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
// A grid of Size cells of 100 cm at the origin, every cell Fill.
McpAcousticRooms::FGrid MakeGrid(const FIntVector& Size, McpAcousticRooms::ECell Fill)
{
    McpAcousticRooms::FGrid Grid;
    Grid.Frame = FTransform::Identity;
    Grid.Cell = 100.0;
    Grid.Size = Size;
    Grid.Cells.Init(Fill, Size.X * Size.Y * Size.Z);
    return Grid;
}

// What a compile's hop to a worker and back was seen to do (McpAudioOnWorkerThenGame).
struct FHopSeen
{
    std::atomic<bool> bThen{false};   // the game-thread step ran there, after the work
    std::atomic<int32> LetGo{0};      // the run: 0 held, 1 let go on the game thread, 2 on another thread
    std::atomic<bool> bMayEnd{false}; // the worker may end now (FHopWork)
};

// Stands for a compile's run, which holds its sounds and waves: its end says on which thread it was let go.
struct FHopRun
{
    TSharedPtr<FHopSeen, ESPMode::ThreadSafe> Seen;
    bool bWorkedOff = false;
    ~FHopRun() { Seen->LetGo = IsInGameThread() ? 1 : 2; }
};

// The worker's step. Its end holds the worker back, with all that the worker still keeps, until the test lets it end: a
// worker that ends after the game-thread step, every time.
struct FHopWork
{
    TSharedPtr<FHopSeen, ESPMode::ThreadSafe> Seen;
    explicit FHopWork(const TSharedRef<FHopSeen, ESPMode::ThreadSafe>& InSeen) : Seen(InSeen) {}
    FHopWork(FHopWork&&) = default;
    void operator()(FHopRun& Run) const { Run.bWorkedOff = !IsInGameThread(); }
    ~FHopWork()
    {
        const double Until = FPlatformTime::Seconds() + 10.0;
        while (Seen.IsValid() && !Seen->bMayEnd.load() && FPlatformTime::Seconds() < Until) // none: moved from
        {
            FPlatformProcess::Sleep(0.001f);
        }
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSoundscapeCountsTest, "EngineWire.Audio.Soundscape.Counts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpSoundscapeCountsTest::RunTest(const FString& Parameters)
{
    using namespace McpSoundscape;
    // The listeners a share asks for, the program's target and the judge's bound: share 0.9 of ten lets one leak.
    TestEqual(TEXT("0.9 of 10"), RequiredCount(0.9, 10), 9);
    TestEqual(TEXT("0.89 of 10"), RequiredCount(0.89, 10), 9);
    TestEqual(TEXT("1 of 7"), RequiredCount(1.0, 7), 7);
    TestEqual(TEXT("0 of 5"), RequiredCount(0.0, 5), 0);
    // Units toward the safe side: eight voices at 0.12462 of the floor sum to 0.99696 of it, which must not reach it.
    int64 Low = 0, High = 0;
    for (int32 V = 0; V < 8; ++V)
    {
        Low += Units(0.12462, 1.0, false, int64(Scale));
        High += Units(0.12462, 1.0, true, int64(Scale) * 100);
    }
    TestTrue(TEXT("eight voices just under the floor do not reach it"), Low < int64(Scale));
    TestTrue(TEXT("their sum from above is no less than the exact one"), double(High) >= 8 * 0.12462 * Scale);
    TestEqual(TEXT("a term past its cap is the cap"), Units(5.0, 1.0, true, int64(Scale) + 1), int64(Scale) + 1);
    // Numbers are refused outside their range, and before they are converted.
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetNumberField(TEXT("big"), 2147483648.0);
    Payload->SetNumberField(TEXT("half"), 1.5);
    Payload->SetStringField(TEXT("word"), TEXT("5"));
    double Value = 7.0;
    FString Error;
    TestFalse(TEXT("past int32"), ReadNumber(Payload, TEXT("big"), double(MIN_int32), double(MAX_int32), true, Value, Error));
    TestFalse(TEXT("not whole"), ReadNumber(Payload, TEXT("half"), 0.0, 8.0, true, Value, Error));
    TestFalse(TEXT("not a number"), ReadNumber(Payload, TEXT("word"), 0.0, 8.0, false, Value, Error));
    TestTrue(TEXT("absent keeps the default"), ReadNumber(Payload, TEXT("none"), 0.0, 8.0, false, Value, Error) && Value == 7.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSoundscapeFilterTest, "EngineWire.Audio.Soundscape.LowPass", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpSoundscapeFilterTest::RunTest(const FString& Parameters)
{
    using namespace McpSoundscape;
    TestEqual(TEXT("a zero cutoff passes nothing"), LowPassShare(nullptr, 48000.0, 0.0), 0.0);
    TestEqual(TEXT("the mixer's bypass passes all"), LowPassShare(nullptr, 48000.0, double(MAX_FILTER_FREQUENCY)), 1.0);
    // A spectrum whose power sits next to DC, at a cutoff next to zero: finite, and within [0, 1].
    TArray<double> Spectrum;
    Spectrum.Init(0.0, 2049);
    Spectrum[1] = 1.0;
    for (const double Cutoff : {1e-12, 1e-6, 1.0, 1000.0})
    {
        const double Share = LowPassShare(&Spectrum, 48000.0, Cutoff);
        TestTrue(FString::Printf(TEXT("finite at %g Hz"), Cutoff), FMath::IsFinite(Share) && Share >= 0.0 && Share <= 1.0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSoundscapeAirTest, "EngineWire.Audio.Soundscape.Air", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpSoundscapeAirTest::RunTest(const FString& Parameters)
{
    using namespace McpSoundscape;
    using McpAcousticRooms::ECell;
    // A listener 170 cm over a floor under a 200 cm ceiling of 100 cm cells stands in the floor's second air cell: the
    // ceiling over it does not turn it away.
    {
        McpAcousticRooms::FGrid Grid = MakeGrid(FIntVector(1, 1, 5), ECell::Air);
        Grid.Cells[Grid.Index(0, 0, 0)] = ECell::Solid;
        Grid.Cells[Grid.Index(0, 0, 3)] = ECell::Solid;
        TArray<int32> Cells;
        const TArray<FVector> Points = Standing(Grid, 170.0, 1, &Cells);
        TestEqual(TEXT("one listener under the ceiling"), Points.Num(), 1);
        TestTrue(TEXT("in the cell it stands in"), Cells.Num() == 1 && Cells[0] == Grid.Index(0, 0, 2));
    }
    // Two air cells that meet only at a corner, walled on both other sides: the anchor's near field does not cross the
    // corner, by a seed or by a step.
    {
        McpAcousticRooms::FGrid Grid = MakeGrid(FIntVector(2, 2, 1), ECell::Air);
        Grid.Cells[Grid.Index(1, 0, 0)] = ECell::Solid;
        Grid.Cells[Grid.Index(0, 1, 0)] = ECell::Solid;
        const TArray<FBox> Boxes = {FBox(FVector(40.0, 40.0, 40.0), FVector(60.0, 60.0, 60.0))};
        TArray<float> Near;
        FString Error;
        TestTrue(TEXT("near field read"), NearField(Grid, Boxes, 1000.0, Near, Error));
        TestEqual(TEXT("the anchor's own cell"), Near[Grid.Index(0, 0, 0)], 0.f);
        TestEqual(TEXT("past the solid corner, not near"), Near[Grid.Index(1, 1, 0)], MAX_flt);
    }
    // A room walled off from the region's edge by a wall one cell thick at the edge is inside; one whose air meets the
    // outside air at the edge is open.
    {
        McpAcousticRooms::FGrid Grid = MakeGrid(FIntVector(5, 5, 3), ECell::Solid);
        McpAcousticRooms::FSegmentation Rooms;
        Rooms.Label.Init(INDEX_NONE, Grid.Cells.Num());
        Rooms.Rooms.SetNum(2);
        Grid.Cells[Grid.Index(1, 2, 1)] = ECell::Air; // room 0, its wall on the edge at x 0
        Rooms.Label[Grid.Index(1, 2, 1)] = 0;
        Grid.Cells[Grid.Index(3, 2, 1)] = ECell::Air; // room 1, the outside air on the edge at x 4 beside it
        Rooms.Label[Grid.Index(3, 2, 1)] = 1;
        Grid.Cells[Grid.Index(4, 2, 1)] = ECell::Outside;
        const TArray<bool> Open = OpenRooms(Grid, Rooms);
        TestTrue(TEXT("the sealed room is not open"), Open.Num() == 2 && !Open[0]);
        TestTrue(TEXT("the room on the outside air is open"), Open.Num() == 2 && Open[1]);
    }
    return true;
}

// A compile solves or reads on a worker and answers on the game thread: the worker hands its hold on the run on to the
// game-thread step, so the run, with its holds on sounds and waves, is let go on the game thread even when the worker
// itself ends last.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAudioWorkerHopTest, "EngineWire.Audio.Soundscape.WorkerHop", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpAudioWorkerHopTest::RunTest(const FString& Parameters)
{
    const TSharedRef<FHopSeen, ESPMode::ThreadSafe> Seen = MakeShared<FHopSeen, ESPMode::ThreadSafe>();
    TSharedPtr<FHopRun, ESPMode::ThreadSafe> Run = MakeShared<FHopRun, ESPMode::ThreadSafe>();
    Run->Seen = Seen;
    McpAudioHandlers::McpAudioOnWorkerThenGame(Run.ToSharedRef(), FHopWork(Seen),
                                               [Seen](const TSharedRef<FHopRun, ESPMode::ThreadSafe>& R) { Seen->bThen = IsInGameThread() && R->bWorkedOff; })
        .Wait();
    TestTrue(TEXT("the work ran on a worker"), Run->bWorkedOff);
    TestEqual(TEXT("its work done, the worker holds nothing of the run: only this test and the game-thread step do"), Run.GetSharedReferenceCount(), 2);
    Run.Reset(); // the handler's own holds end first, as they do once it returned
    TestEqual(TEXT("the run is still held for the game-thread step"), Seen->LetGo.load(), 0);
    for (const double Until = FPlatformTime::Seconds() + 5.0; !Seen->bThen.load() && FPlatformTime::Seconds() < Until;)
    {
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
    }
    TestTrue(TEXT("the game-thread step ran there, after the work"), Seen->bThen.load());
    TestEqual(TEXT("and let the run go on the game thread, with the worker not ended yet"), Seen->LetGo.load(), 1);
    Seen->bMayEnd = true;
    return true;
}

#if MCP_HAS_SWEETENERS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSweetenerHeldWavesTest, "EngineWire.Audio.Sweeteners.HeldWaves", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpSweetenerHeldWavesTest::RunTest(const FString& Parameters)
{
    // A compile's one-shots are held from the call to its write, which names them only as the waves proven: one
    // reimported, or deleted, once the renders ended refuses the write, and the hold never dangles.
    USoundWave* Wave = NewObject<USoundWave>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), USoundWave::StaticClass(), TEXT("SW_SweetenerHeld")), RF_Transient);
    McpSweeteners::FSpec Spec;
    Spec.Sounds.AddDefaulted_GetRef().Wave = Wave;
    TArray<McpSweetenerSteps::FHeldWave> Held = McpSweetenerSteps::HoldWaves(Spec);
    McpSweetenerSteps::Proven(Held);
    FString Error, Code;
    TestTrue(TEXT("the wave proven is written"), McpSweetenerSteps::SameWaves(Held, Error, Code));
    Wave->CompressedDataGuid = FGuid::NewGuid(); // what a reimport does to it
    TestFalse(TEXT("a wave reimported since refuses the write"), McpSweetenerSteps::SameWaves(Held, Error, Code));
    TestEqual(TEXT("as a proof that no longer describes it"), Code, FString(TEXT("RENDER_FAILED")));
    McpSweetenerSteps::Proven(Held);
    Wave->MarkAsGarbage();
    TestFalse(TEXT("a wave deleted since refuses the write"), McpSweetenerSteps::SameWaves(Held, Error, Code));
    TestEqual(TEXT("as not found"), Code, FString(TEXT("ASSET_NOT_FOUND")));
    TestTrue(TEXT("the hold still names the wave it held"), Held[0].Wave.Get() == Wave);
    return true;
}
#endif
#endif
