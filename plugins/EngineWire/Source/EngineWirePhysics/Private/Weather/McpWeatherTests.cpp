// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the weather's pure parts: the base cut counted before it is made (a 100 m by 10 m road strip cut to
// 50 cm sites makes 131072 pieces, past the default 40000, so the site size is raised to 112.5 cm and 32768 before any
// piece exists), the probe labels a compile owns (exactly <prefix>_<n>, so RoofProbe_3 is no probe of Probe), and the
// asset key that keeps two meshes from sharing a map (two copies of a prop keep one label; "Wall 1" and "Wall_1" make
// one asset name). And snow that still slides after the last round is not called settled.

#include "Weather/McpWeather.h"
#include "Weather/McpWeatherProbe.h"
#include "McpPhysicsLatent.h"
#include "McpPhysicsLook.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherBaseCutTest, "EngineWire.Physics.Weather.BaseCut", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherProbeLabelsTest, "EngineWire.Physics.Weather.ProbeLabels", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherAssetKeysTest, "EngineWire.Physics.Weather.AssetKeys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherSettledTest, "EngineWire.Physics.Weather.Settled", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
/** The pieces the base cut makes of A, B, C cut Depth times into four, counted by making them, and the longest side of any. */
void WeatherTestCut(const FVector& A, const FVector& B, const FVector& C, int32 Depth, int64& Pieces, double& Longest)
{
    if (Depth == 0)
    {
        ++Pieces;
        Longest = FMath::Max(Longest, FMath::Sqrt(FMath::Max3(FVector::DistSquared(A, B), FVector::DistSquared(B, C), FVector::DistSquared(C, A))));
        return;
    }
    const FVector AB = 0.5 * (A + B), BC = 0.5 * (B + C), CA = 0.5 * (C + A);
    WeatherTestCut(A, AB, CA, Depth - 1, Pieces, Longest);
    WeatherTestCut(AB, B, BC, Depth - 1, Pieces, Longest);
    WeatherTestCut(CA, BC, C, Depth - 1, Pieces, Longest);
    WeatherTestCut(AB, BC, CA, Depth - 1, Pieces, Longest);
}
} // namespace

bool FMcpWeatherBaseCutTest::RunTest(const FString& Parameters)
{
    using namespace McpWeather;
    // a road strip 100 m long and 10 m wide: two triangles whose longest side is the diagonal
    const double Diagonal = FMath::Sqrt(10000.0 * 10000.0 + 1000.0 * 1000.0);
    TestEqual(TEXT("the strip's diagonal halves 8 times to reach 50 cm"), BaseDepth(Diagonal, 50.0), 8);
    TestEqual(TEXT("and 7 times to reach 112.5 cm"), BaseDepth(Diagonal, 112.5), 7);
    TestEqual(TEXT("a side already within the site size is not cut"), BaseDepth(50.0, 50.0), 0);
    TestEqual(TEXT("the cut stops at its deepest"), BaseDepth(1.0e12, 1.0), MaxBaseDepth);
    int64 Pieces = 0;
    const double Spacing = BaseSpacing({Diagonal, Diagonal}, {true, true}, 50.0, 40000, Pieces);
    TestEqual(TEXT("131072 pieces at 50 cm and 75 cm pass 40000, so the site size goes to 112.5 cm"), Spacing, 112.5);
    TestTrue(FString::Printf(TEXT("where the strip makes 32768 (made %lld)"), Pieces), Pieces == 32768);
    TestEqual(TEXT("a site budget the strip fits keeps the site size asked for"), BaseSpacing({Diagonal, Diagonal}, {true, true}, 50.0, 131072, Pieces), 50.0);
    TestTrue(FString::Printf(TEXT("making 131072 (made %lld)"), Pieces), Pieces == 131072);
    TestEqual(TEXT("a triangle no fall reaches stays whole"), BaseSpacing({Diagonal}, {false}, 50.0, 1, Pieces), 50.0);
    TestTrue(FString::Printf(TEXT("as one piece (made %lld)"), Pieces), Pieces == 1);
    BaseSpacing({Diagonal, Diagonal, Diagonal}, {true, true, true}, 1.0, 3, Pieces);
    TestTrue(FString::Printf(TEXT("three triangles fit three sites once the size passes their longest side (made %lld)"), Pieces), Pieces == 3);

    // the count is the cut: any triangle cut to its depth makes 4^depth pieces, none with a side past the site size
    FRandomStream Random(806);
    for (int32 K = 0; K < 24; ++K)
    {
        const FVector A = Random.GetUnitVector() * Random.FRandRange(10.0, 2000.0);
        const FVector B = A + Random.GetUnitVector() * Random.FRandRange(10.0, 2000.0);
        const FVector C = A + Random.GetUnitVector() * Random.FRandRange(1.0, 2000.0);
        const double Side = FMath::Sqrt(FMath::Max3(FVector::DistSquared(A, B), FVector::DistSquared(B, C), FVector::DistSquared(C, A)));
        const double SiteCm = Random.FRandRange(20.0, 400.0);
        const int32 Depth = BaseDepth(Side, SiteCm);
        int64 Made = 0;
        double Longest = 0.0;
        WeatherTestCut(A, B, C, Depth, Made, Longest);
        int64 Counted = 0;
        BaseSpacing({Side}, {true}, SiteCm, TNumericLimits<int32>::Max(), Counted);
        TestTrue(FString::Printf(TEXT("triangle %d: the count before the cut (%lld) is the pieces the cut makes (%lld)"), K, Counted, Made), Counted == Made);
        TestTrue(FString::Printf(TEXT("triangle %d: no piece's side %.3f passes the site size %.3f"), K, Longest, SiteCm), Longest <= SiteCm * (1.0 + 1.0e-9));
        TestTrue(FString::Printf(TEXT("triangle %d: one cut fewer would leave a side past it"), K), Depth == 0 || Longest * 2.0 > SiteCm);
    }
    return true;
}

bool FMcpWeatherProbeLabelsTest::RunTest(const FString& Parameters)
{
    using McpWeather::ProbeIndex;
    TestEqual(TEXT("Probe_3 is probe 3"), ProbeIndex(TEXT("Probe_3"), TEXT("Probe")), 3);
    TestEqual(TEXT("Probe_0 is probe 0"), ProbeIndex(TEXT("Probe_0"), TEXT("Probe")), 0);
    TestEqual(TEXT("Probe_12 is probe 12"), ProbeIndex(TEXT("Probe_12"), TEXT("Probe")), 12);
    TestEqual(TEXT("labels match the prefix as the editor finds them, case aside"), ProbeIndex(TEXT("probe_12"), TEXT("Probe")), 12);
    TestEqual(TEXT("RoofProbe_3 is another compile's probe"), ProbeIndex(TEXT("RoofProbe_3"), TEXT("Probe")), -1);
    TestEqual(TEXT("Probe_Roof_3 is another compile's probe"), ProbeIndex(TEXT("Probe_Roof_3"), TEXT("Probe")), -1);
    TestEqual(TEXT("Probe_3a is no probe"), ProbeIndex(TEXT("Probe_3a"), TEXT("Probe")), -1);
    TestEqual(TEXT("Probe_ is no probe"), ProbeIndex(TEXT("Probe_"), TEXT("Probe")), -1);
    TestEqual(TEXT("Probe alone is no probe"), ProbeIndex(TEXT("Probe"), TEXT("Probe")), -1);
    TestEqual(TEXT("Probe_-1 is no probe"), ProbeIndex(TEXT("Probe_-1"), TEXT("Probe")), -1);
    TestEqual(TEXT("Probe_1.5 is no probe"), ProbeIndex(TEXT("Probe_1.5"), TEXT("Probe")), -1);
    TestEqual(TEXT("Probe_007 is not how probe 7 is labelled"), ProbeIndex(TEXT("Probe_007"), TEXT("Probe")), -1);
    TestEqual(TEXT("a number too long for a probe count is no probe"), ProbeIndex(TEXT("Probe_12345678901"), TEXT("Probe")), -1);
    return true;
}

bool FMcpWeatherAssetKeysTest::RunTest(const FString& Parameters)
{
    using McpWeather::AssetKey;
    const FString Level = TEXT("/Game/Maps/Town.Town:PersistentLevel.");
    auto MapOf = [](const FString& Key) { return McpPhysicsLook::AssetName(TEXT("T_Weather_") + Key); };
    // two copies of a prop keep one label: their components' paths tell them apart
    const FString First = MapOf(AssetKey(TEXT("Bench"), TEXT("StaticMeshComponent0"), Level + TEXT("StaticMeshActor_3.StaticMeshComponent0")));
    const FString Second = MapOf(AssetKey(TEXT("Bench"), TEXT("StaticMeshComponent0"), Level + TEXT("StaticMeshActor_4.StaticMeshComponent0")));
    TestTrue(TEXT("two meshes under one label get two maps"), First != Second);
    TestEqual(TEXT("a mesh's map keeps its name from compile to compile"), First,
              MapOf(AssetKey(TEXT("Bench"), TEXT("StaticMeshComponent0"), Level + TEXT("StaticMeshActor_3.StaticMeshComponent0"))));
    TestTrue(TEXT("and still says whose it is"), First.StartsWith(TEXT("T_Weather_Bench_StaticMeshComponent0_")));
    // labels that sanitize to one name
    const FString Spaced = MapOf(AssetKey(TEXT("Wall 1"), TEXT("Mesh"), Level + TEXT("Wall_A.Mesh")));
    const FString Joined = MapOf(AssetKey(TEXT("Wall_1"), TEXT("Mesh"), Level + TEXT("Wall_B.Mesh")));
    TestTrue(TEXT("\"Wall 1\" and \"Wall_1\" get two maps"), Spaced != Joined);
    // a long label is shortened, and the key's hash still tells two meshes apart
    const FString Long = FString::ChrN(80, TEXT('W'));
    const FString LongA = MapOf(AssetKey(Long, TEXT("Mesh"), Level + TEXT("A.Mesh")));
    const FString LongB = MapOf(AssetKey(Long, TEXT("Mesh"), Level + TEXT("B.Mesh")));
    TestTrue(TEXT("a long key makes a name of at most 64 characters"), LongA.Len() <= 64);
    TestTrue(TEXT("two meshes under one long label get two maps"), LongA != LongB);
    return true;
}

// Snow on level ground lies still. On a flight of 300 steps, each too steep for it and numbered from the foot, a round takes
// it one step down: after the 200 rounds there are, the snow of the upper steps is still on its way.
bool FMcpWeatherSettledTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("WeatherSettledTest")), nullptr, true);
    if (!TestNotNull(TEXT("an empty world"), World))
    {
        return false;
    }
    World->GetOutermost()->SetFlags(RF_Transient);
    const auto Settles = [this, World](double Rise)
    {
        McpWeather::FField Field;
        Field.Spacing = 100.0;
        for (int32 I = 0; I < 300; ++I)
        {
            McpWeather::FSite& Site = Field.Sites.AddDefaulted_GetRef();
            Site.Pos = FVector(50.0 * I, 0.0, Rise * I);
            Site.Area = 2500.0;
            Site.Catch = 1.0;
        }
        FString Why;
        TestTrue(TEXT("the snow is laid"), McpWeather::Accumulate(*World, McpWeather::FPrecip(), McpWeather::FSampling(), McpPhysicsLatent::FDeadline(60.0), Field, Why));
        return Field.bSettled;
    };
    TestTrue(TEXT("on level ground it lies still"), Settles(0.0));
    TestFalse(TEXT("on the steps it still slides, and that is said"), Settles(100.0));
    World->DestroyWorld(false);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
