// Copyright (c) 2025 EngineWire Contributors
// The probe world against Recast itself: a wall across a floor with one gap in it, walked through or not, for the
// level's agent and for a finer one. PassableGap must be wide enough wherever the gap falls on the nav mesh's cells.
// Ground given as triangles, with the agent's steepest slope. The worlds probes are built in (McpNavProbeWorld.cpp).
// A build from a worker waits for the editor's asset compiles (McpAnytime::OnGameThreadSettled).
#include "Domains/Navigation/McpNavProbe.h"
#include "Domains/Navigation/McpNavProbeWorld.h"

#include "AI/NavigationSystemBase.h"
#include "AssetCompilingManager.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#if __has_include("IAssetCompilingManager.h") // the per-type manager, declared in a header of its own in later engines
#include "IAssetCompilingManager.h"
#define MCP_NAVPROBE_HAS_ASSET_MANAGER_INTERFACE 1
#else
#define MCP_NAVPROBE_HAS_ASSET_MANAGER_INTERFACE 0
#endif
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNavProbeGapTest, "EngineWire.Navigation.Probe.Gap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Whether a person walks from one side of a wall at x = 0 to the other through a gap Gap wide starting at y = From.
bool Walks(McpNavProbe::FProbe& Probe, const TArray<int32>& Wall, double From, double Gap, FString& Why)
{
    Probe.Move(Wall[0], FTransform(FVector(0.0, From - 300.0, 100.0)));
    Probe.Move(Wall[1], FTransform(FVector(0.0, From + Gap + 300.0, 100.0)));
    if (!Probe.Build(Why)) return false;
    return Probe.Path(FVector(-200.0, 0.0, 40.0), FVector(200.0, 0.0, 40.0), FVector(50.0, 50.0, 200.0)).bReached;
}
} // namespace

bool FMcpNavProbeGapTest::RunTest(const FString& Parameters)
{
    McpNavProbe::FAgent Level = McpNavProbe::LevelAgent(nullptr);
    McpNavProbe::FAgent Fine = Level;
    Fine.CellSize = 5.0;
    Fine.CellHeight = 5.0;
    for (const McpNavProbe::FAgent& Agent : {Level, Fine})
    {
        McpNavProbe::FProbe Probe;
        FString Why;
        if (!TestTrue(TEXT("the probe world begins"), Probe.Begin(FBox(FVector(-300.0, -300.0, 0.0), FVector(300.0, 300.0, 250.0)), Agent, Why)))
        {
            AddError(Why);
            return false;
        }
        const TArray<int32> Wall{Probe.AddBox(FVector::ZeroVector, FVector(10.0, 300.0, 100.0), 0.0), Probe.AddBox(FVector::ZeroVector, FVector(10.0, 300.0, 100.0), 0.0)};
        const double Need = McpNavProbe::PassableGap(Agent);
        double Widest = 0.0; // the widest gap no path went through, over where it fell on the cells
        for (int32 Shift = 0; Shift < 4; ++Shift)
        {
            const double From = -60.0 + Shift * 0.27 * Agent.CellSize;
            TestTrue(FString::Printf(TEXT("radius %.0f on %.0f cm cells walks a %.0f cm gap at %.1f"), Agent.Radius, Agent.CellSize, Need, From),
                     Walks(Probe, Wall, From, Need, Why));
            double Lo = 0.0, Hi = Need; // Lo is not walked through, Hi is
            while (Hi - Lo > 1.0)
            {
                const double Mid = 0.5 * (Lo + Hi);
                (Walks(Probe, Wall, From, Mid, Why) ? Hi : Lo) = Mid;
            }
            Widest = FMath::Max(Widest, Lo);
        }
        AddInfo(FString::Printf(TEXT("radius %.0f on %.0f cm cells: no path through %.0f cm, PassableGap %.0f cm"), Agent.Radius, Agent.CellSize, Widest, Need));
        TestTrue(TEXT("PassableGap is within a cell of the widest gap no path goes through"), Widest >= Need - Agent.CellSize);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNavProbeSurfaceTest, "EngineWire.Navigation.Probe.Surface", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Ground given as triangles: two terraces joined by a ramp, walked up when the ramp is under the agent's steepest slope
// and not when it is over it; and nothing is walked where no surface was given.
bool FMcpNavProbeSurfaceTest::RunTest(const FString& Parameters)
{
    McpNavProbe::FAgent Agent = McpNavProbe::LevelAgent(nullptr);
    Agent.MaxSlopeDeg = 30.0;
    for (const double Ramp : {20.0, 40.0})
    {
        const double Rise = 400.0 * FMath::Tan(FMath::DegreesToRadians(Ramp));
        TArray<FVector> Vertices;
        for (const double X : {-600.0, -200.0, 200.0, 600.0})
        {
            for (const double Y : {-300.0, 300.0})
            {
                Vertices.Add(FVector(X, Y, X <= -200.0 ? 0.0 : Rise));
            }
        }
        TArray<int32> Triangles;
        for (int32 Strip = 0; Strip < 3; ++Strip)
        {
            const int32 A = 2 * Strip, B = A + 2, C = A + 3, D = A + 1; // counter-clockwise seen from above
            Triangles.Append({A, B, C, A, C, D});
        }
        McpNavProbe::FProbe Probe;
        FString Why;
        if (!TestTrue(TEXT("the probe world begins"), Probe.Begin(FBox(FVector(-700.0, -400.0, -1000.0), FVector(700.0, 400.0, Rise + 300.0)), Agent, Why)) ||
            !TestTrue(TEXT("the ground is a surface"), Probe.AddSurface(Vertices, Triangles) != INDEX_NONE) || !TestTrue(TEXT("it builds"), Probe.Build(Why)))
        {
            AddError(Why);
            return false;
        }
        const FVector Extent(50.0, 50.0, 150.0);
        TestTrue(FString::Printf(TEXT("the lower terrace is walkable (%.0f deg ramp)"), Ramp), Probe.OnMesh(FVector(-400.0, 0.0, 40.0), Extent));
        TestTrue(FString::Printf(TEXT("the upper terrace is walkable (%.0f deg ramp)"), Ramp), Probe.OnMesh(FVector(400.0, 0.0, Rise + 40.0), Extent));
        const McpNavProbe::FReach Up = Probe.Path(FVector(-400.0, 0.0, 40.0), FVector(400.0, 0.0, Rise + 40.0), Extent);
        TestEqual(FString::Printf(TEXT("a %.0f deg ramp under a 30 deg agent (%s)"), Ramp, *Up.Reason), Up.bReached, Ramp < 30.0);
        TestFalse(TEXT("no nav mesh off the surface"), Probe.OnMesh(FVector(0.0, 380.0, Rise + 40.0), FVector(10.0, 10.0, 50.0)));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNavProbeWorldTest, "EngineWire.Navigation.Probe.World", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A probe's world is an editor world (navigation's world subsystems are made for those) with no scene and no undo; closed,
// it keeps nothing of its probe (no actor or navigation system) and the next probe has it; two probes at once have two.
// A wall a probe built does not stand in the next probe's nav mesh.
bool FMcpNavProbeWorldTest::RunTest(const FString &Parameters)
{
    UWorld *First = McpNavProbe::OpenWorld();
    if (!TestNotNull(TEXT("a probe world opens"), First)) return false;
    TestEqual(TEXT("it is an editor world"), static_cast<int32>(First->WorldType.GetValue()), static_cast<int32>(EWorldType::Editor));
    TestTrue(TEXT("it is initialised"), First->bIsWorldInitialized);
    TestTrue(TEXT("it has a world context of its own"), GEngine->GetWorldContextFromWorld(First) != nullptr);
    TestTrue(TEXT("the editor's world is still the level"), GEditor->GetEditorWorldContext().World() != First);
    TestFalse(TEXT("it never enters an undo step"), First->HasAnyFlags(RF_Transactional) || First->PersistentLevel->HasAnyFlags(RF_Transactional));
    TestTrue(TEXT("it is in the transient package (a map load unloads every other package holding a world)"), First->GetOutermost() == GetTransientPackage());
    TestNull(TEXT("it has no render scene"), First->Scene);
    const int32 Made = First->PersistentLevel->Actors.Num();
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient;
    const AActor *Added = First->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
    FNavigationSystem::AddNavigationSystemToWorld(*First, FNavigationSystemRunMode::EditorMode, nullptr, true);
    UWorld *Second = McpNavProbe::OpenWorld();
    TestTrue(TEXT("two probes at once have two worlds"), Second != nullptr && Second != First);
    McpNavProbe::CloseWorld(First);
    TestTrue(TEXT("a closed world keeps its world context (a map load counts an editor world without one as leaked)"), GEngine->GetWorldContextFromWorld(First) != nullptr);
    TestTrue(TEXT("and is kept"), IsValid(First) && First->bIsWorldInitialized);
    TestFalse(TEXT("without the actors its probe added"), IsValid(Added));
    TestEqual(TEXT("or their slots in its level's list"), First->PersistentLevel->Actors.Num(), Made);
    TestNull(TEXT("or its probe's navigation system"), First->GetNavigationSystem());
    McpNavProbe::CloseWorld(Second);
    UWorld *Next = McpNavProbe::OpenWorld();
    UWorld *After = McpNavProbe::OpenWorld();
    TestTrue(TEXT("the next probes have the kept worlds"), Next == Second && After == First);
    McpNavProbe::CloseWorld(Next);
    McpNavProbe::CloseWorld(After);
    const FBox Bounds(FVector(-300.0, -300.0, 0.0), FVector(300.0, 300.0, 250.0));
    for (const bool bWall : {true, false})
    {
        McpNavProbe::FProbe Probe;
        FString Why;
        if (!TestTrue(TEXT("the probe begins"), Probe.Begin(Bounds, McpNavProbe::LevelAgent(nullptr), Why)))
        {
            AddError(Why);
            return false;
        }
        if (bWall) Probe.AddBox(FVector(0.0, 0.0, 100.0), FVector(10.0, 400.0, 100.0), 0.0);
        TestTrue(TEXT("the probe builds"), Probe.Build(Why));
        const bool bWalks = Probe.Path(FVector(-200.0, 0.0, 40.0), FVector(200.0, 0.0, 40.0), FVector(50.0, 50.0, 200.0)).bReached;
        TestEqual(bWall ? TEXT("no one walks through a wall") : TEXT("the next probe in that world has no wall"), bWalks, !bWall);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNavProbePolysInTest, "EngineWire.Navigation.Probe.PolysIn", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A block standing in a corner of the floor: the floor walked round it is an L, and a polygon of the L can have bounds over
// the block's footprint. No walked polygon covers that footprint, so none is found in it; the open floor has some.
bool FMcpNavProbePolysInTest::RunTest(const FString &Parameters)
{
    McpNavProbe::FProbe Probe;
    FString Why;
    if (!TestTrue(TEXT("the probe begins"), Probe.Begin(FBox(FVector(-400.0, -400.0, 0.0), FVector(400.0, 400.0, 350.0)), McpNavProbe::LevelAgent(nullptr), Why)))
    {
        AddError(Why);
        return false;
    }
    Probe.AddBox(FVector(-200.0, -200.0, 150.0), FVector(200.0, 200.0, 150.0), 0.0);
    if (!TestTrue(TEXT("the probe builds"), Probe.Build(Why))) return false;
    const TSet<uint64> Walked = Probe.Reachable({FVector(200.0, 200.0, 40.0)}, FVector(60.0, 60.0, 120.0));
    TestTrue(TEXT("the open floor is walked"), Probe.PolysIn(FBox(FVector(100.0, 100.0, -30.0), FVector(300.0, 300.0, 60.0)), Walked).Num() > 0);
    TestEqual(TEXT("no walked polygon is under the block"), Probe.PolysIn(FBox(FVector(-350.0, -350.0, -30.0), FVector(-50.0, -50.0, 60.0)), Walked).Num(), 0);
    return true;
}

#if MCP_NAVPROBE_HAS_ASSET_MANAGER_INTERFACE
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNavProbeSettledTest, "EngineWire.Navigation.Probe.Settled", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// An asset compile the test holds: running until the engine's tick has processed it Ticks times, or until something
// finishes it at once, as a nav mesh build does (bForced).
struct FHeldCompile final : IAssetCompilingManager
{
    int32 Left = 0;
    int32 Ticks = 0;
    bool bForced = false;
    FName GetAssetTypeName() const override { return TEXT("McpNavProbe.HeldCompile"); }
    FTextFormat GetAssetNameFormat() const override { return FTextFormat(); }
    TArrayView<FName> GetDependentTypeNames() const override { return TArrayView<FName>(); }
    int32 GetNumRemainingAssets() const override { return Left; }
    void FinishAllCompilation() override
    {
        bForced = bForced || Left > 0;
        Left = 0;
    }
    void Shutdown() override {}

protected:
    using IAssetCompilingManager::ProcessAsyncTasks;
    void ProcessAsyncTasks(bool) override
    {
        if (Left > 0 && --Ticks <= 0) Left = 0;
    }
};
} // namespace

// A probe built from a worker while an asset compile runs. Ticked, the compile is finished by the editor's tick and the
// build runs after, never finishing it itself; held past the wait's bound, the build runs and the engine finishes it on
// the game thread (ANavigationData::RebuildAll), as every build did before it waited.
bool FMcpNavProbeSettledTest::RunTest(const FString &Parameters)
{
    McpNavProbe::FProbe Probe;
    FString Why;
    if (!TestTrue(TEXT("the probe begins"), Probe.Begin(FBox(FVector(-300.0, -300.0, 0.0), FVector(300.0, 300.0, 250.0)), McpNavProbe::LevelAgent(nullptr), Why)))
    {
        AddError(Why);
        return false;
    }
    const bool bIdle = FAssetCompilingManager::Get().GetNumRemainingAssets() == 0;
    FHeldCompile Held;
    FAssetCompilingManager::Get().RegisterManager(&Held);
    ON_SCOPE_EXIT { FAssetCompilingManager::Get().UnregisterManager(&Held); };
    for (const bool bTicked : {true, false})
    {
        Held.Left = 1;
        Held.Ticks = 3;
        Held.bForced = false;
        const double Bound = bTicked ? 10.0 : 0.25, Began = FPlatformTime::Seconds();
        double RanAt = 0.0;
        int32 LeftAtBuild = -1;
        bool bBuilt = false;
        McpAnytime::FMeter Meter;
        TFuture<bool> Hop = Async(EAsyncExecution::Thread, [&]() {
            const McpAnytime::FMeterScope Scope(Meter);
            return McpAnytime::OnGameThreadSettled([&]() {
                RanAt = FPlatformTime::Seconds();
                LeftAtBuild = Held.Left;
                bBuilt = Probe.Build(Why);
            }, Bound);
        });
        // The game thread's frame as a hop sees it: its task queue, then the engine's asset compile tick when ticked. It
        // runs until the worker is done, which holds this frame's locals.
        while (!Hop.IsReady())
        {
            FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
            if (bTicked) FAssetCompilingManager::Get().ProcessAsyncTasks(true);
            FPlatformProcess::Sleep(0.001f);
        }
        TestTrue(TEXT("the build hop is taken"), Hop.Get() && bBuilt);
        TestEqual(TEXT("one hop metered: the looks at the compiles are not the caller's hops"), Meter.Hops, 1);
        if (bTicked)
        {
            TestEqual(TEXT("the build runs once the editor's tick has finished the compile"), LeftAtBuild, 0);
            TestFalse(TEXT("and never finishes it on the game thread itself"), Held.bForced);
            if (bIdle) TestTrue(TEXT("it runs when the compile ends, well before the bound"), RanAt - Began < 0.5 * Bound);
            continue;
        }
        TestTrue(TEXT("held, the build waits out the bound"), RanAt - Began >= Bound && Meter.SettleMs >= 1000.0 * Bound - 1.0);
        TestEqual(TEXT("then runs with the compile still running"), LeftAtBuild, 1);
        TestTrue(TEXT("which the nav mesh build finishes on the game thread"), Held.bForced);
    }
    return true;
}

#endif // MCP_NAVPROBE_HAS_ASSET_MANAGER_INTERFACE

#endif
