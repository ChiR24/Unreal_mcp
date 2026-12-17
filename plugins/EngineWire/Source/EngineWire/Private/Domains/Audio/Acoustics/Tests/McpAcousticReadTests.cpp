// Copyright (c) 2025 EngineWire Contributors

// How a room is read: the decay's end, distinct reflections, the air's loss counted once, the options refused out of
// range, rooms covered with their own marks, the coverage sample, and the exterior volume beside its low-pass.

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Domains/Audio/Acoustics/McpAcousticImages.h"
#include "Domains/Audio/Acoustics/Tests/McpAcousticTestCases.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
// A flat disc reflector: centre, unit normal, radius, surface.
struct FDisc
{
    FVector Centre, Normal;
    double Radius = 3.0;
    int32 Surface = 0;
};

McpAcousticTrace::FTrace Discs(const TArray<FDisc>& All)
{
    return [All](const FVector& From, const FVector& Direction, double MaxDistance, McpAcousticTrace::FHit& Out)
    {
        bool bHit = false;
        for (const FDisc& Disc : All)
        {
            const double Facing = FVector::DotProduct(Disc.Normal, Direction);
            const double T = FMath::Abs(Facing) < 1e-9 ? -1.0 : FVector::DotProduct(Disc.Normal, Disc.Centre - From) / Facing;
            if (T > 1e-6 && T < MaxDistance && (!bHit || T < Out.Distance) && FVector::Dist(From + Direction * T, Disc.Centre) <= Disc.Radius)
            {
                bHit = true;
                Out.Distance = T;
                Out.Normal = Facing > 0.0 ? -Disc.Normal : Disc.Normal;
                Out.Surface = Disc.Surface;
            }
        }
        return bHit;
    };
}

// The disc at Point that reflects Source to Receiver, and its plane.
FDisc Mirror(const FVector& Point, const FVector& Source, const FVector& Receiver, int32 Surface)
{
    FDisc Disc;
    Disc.Centre = Point;
    Disc.Normal = ((Source - Point).GetSafeNormal() + (Receiver - Point).GetSafeNormal()).GetSafeNormal();
    Disc.Surface = Surface;
    return Disc;
}

McpAcousticImages::FPlane PlaneOf(const FDisc& Disc, double Shift = 0.0)
{
    return {Disc.Normal, FVector::DotProduct(Disc.Normal, Disc.Centre) + Shift};
}

TSharedPtr<FJsonObject> Json(const FString& Text)
{
    TSharedPtr<FJsonObject> Out;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out);
    return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticParamsEndsTest, "EngineWire.Audio.AcousticParams.Ends", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A decay curve that runs out at -30 dB is no T30, whatever empty bin follows it; one that falls past -35 dB is; clarity
// with nothing early, or nothing late, is the bound, never a log of zero.
bool FMcpAcousticParamsEndsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TArray<double> Short, Long;
    for (int32 Bin = 0; Bin < 11; ++Bin)
    {
        Short.Add(FMath::Pow(10.0, -0.3 * Bin)); // 3 dB a bin
    }
    Short.Add(0.0); // an empty bin after the last energy
    for (int32 Bin = 0; Bin < 16; ++Bin)
    {
        Long.Add(FMath::Pow(10.0, -0.3 * Bin));
    }
    const TArray<double> ShortDb = McpAcousticTrace::Schroeder(Short), LongDb = McpAcousticTrace::Schroeder(Long);
    TestEqual(TEXT("past the last energy the curve is exhausted"), ShortDb.Last(), McpAcousticTrace::ExhaustedDb);
    TestFalse(TEXT("a curve that ran out at -30 dB reads no T30"), McpAcousticTrace::DecayTime(ShortDb, 0.001, -5.0, -35.0).IsSet());
    const TOptional<double> T30 = McpAcousticTrace::DecayTime(LongDb, 0.001, -5.0, -35.0);
    TestTrue(TEXT("a curve past -35 dB reads its T30"), T30.IsSet());
    TestEqual(TEXT("at 3 dB a millisecond, 20 ms"), T30.Get(0.0), 0.020, 0.001);
    TestEqual(TEXT("nothing early: the lower bound"), McpAcousticTrace::Clarity(0.0, 1.0), -McpAcousticTrace::ClarityBoundDb);
    TestEqual(TEXT("nothing late: the upper bound"), McpAcousticTrace::Clarity(1.0, 1.0), McpAcousticTrace::ClarityBoundDb);
    TestEqual(TEXT("as much early as late: 0 dB"), McpAcousticTrace::Clarity(1.0, 2.0), 0.0, 1e-9);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticImagesDistinctTest, "EngineWire.Audio.AcousticImages.Distinct", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Two reflectors 10 cm apart giving paths of one length from one direction are two reflections; a plane key a few
// millimetres off one of them is the same reflection; a reflector that scatters everything gives no specular one.
bool FMcpAcousticImagesDistinctTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FVector Source(0.0, 0.0, 0.0), Receiver(200.0, 0.0, 0.0);
    McpAcoustic::FSurface Hard, Scattering;
    Hard.Absorption = Scattering.Absorption = McpAcoustic::FBands::All(0.0);
    Hard.Scattering = 0.0;
    Scattering.Scattering = 1.0;
    const FDisc A = Mirror(FVector(95.0, 300.0, 0.0), Source, Receiver, 0), B = Mirror(FVector(105.0, 300.0, 0.0), Source, Receiver, 0);
    const FDisc Silent = Mirror(FVector(100.0, -200.0, 0.0), Source, Receiver, 1);
    McpAcousticImages::FCandidates Candidates;
    Candidates.Add(TEXT("a"), {PlaneOf(A)});
    Candidates.Add(TEXT("a-again"), {PlaneOf(A, 0.4)});
    Candidates.Add(TEXT("b"), {PlaneOf(B)});
    Candidates.Add(TEXT("silent"), {PlaneOf(Silent)});
    const TArray<McpAcousticTrace::FReflection> Out =
        McpAcousticImages::Validate({Hard, Scattering}, Discs({A, B, Silent}), Source, Receiver, Candidates, McpAcoustic::FBands::All(1.0), 50.0);
    TestEqual(TEXT("two reflections: a and b, a's second key merged, the silent one dropped"), Out.Num(), 2);
    if (Out.Num() == 2)
    {
        TestEqual(TEXT("of one length"), Out[0].Seconds, Out[1].Seconds, 1e-9);
        TestTrue(TEXT("both sound"), Out[0].Energy.Max() > 0.0 && Out[1].Energy.Max() > 0.0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticTraceAirTest, "EngineWire.Audio.AcousticTrace.AirOnce", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Every band of the same surfaces decays alike but for the air: the 4 kHz band decays faster than the 125 Hz one by
// exactly the air's loss over the distance sound travels in a second, counted once along each path.
bool FMcpAcousticTraceAirTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAcoustic::FSurface Wall;
    Wall.Absorption = McpAcoustic::FBands::All(0.2);
    Wall.Scattering = 0.2;
    McpAcousticTrace::FSettings Settings;
    Settings.Rays = 6000;
    Settings.MaxSeconds = 3.0;
    Settings.HumidityPct = 10.0; // dry air: a strong loss at 4 kHz
    const TArray<McpAcousticTrace::FResponse> Out =
        McpAcousticTrace::Run({Wall}, McpAcousticTestCases::BoxRoom(FVector(600.0, 500.0, 300.0)), FVector(200.0, 150.0, 120.0), {FVector(420.0, 330.0, 170.0)}, Settings);
    if (!TestEqual(TEXT("one response"), Out.Num(), 1))
    {
        return false;
    }
    const McpAcousticTrace::FParameters Iso = McpAcousticTrace::Parameters(McpAcousticTrace::EnergyTime(Out[0]), Out[0].BinSeconds, Out[0].DirectSeconds);
    const McpAcoustic::FBands Air = McpAcoustic::AirEnergyPerCm(Settings.TemperatureC, Settings.HumidityPct);
    const double Expected = 10.0 / FMath::Loge(10.0) * McpAcoustic::SpeedOfSound * (FMath::Loge(Air[0]) - FMath::Loge(Air[5]));
    const double Measured = 60.0 / Iso.T30[5] - 60.0 / Iso.T30[0];
    TestTrue(TEXT("both T30 measured"), Iso.bT30[0] && Iso.bT30[5]);
    TestTrue(FString::Printf(TEXT("4 kHz decays %.1f dB/s faster than 125 Hz; the air takes %.1f dB/s"), Measured, Expected),
             FMath::Abs(Measured - Expected) <= 0.2 * Expected);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticOptionsTest, "EngineWire.Audio.AcousticOptions.Refused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Numbers out of the record's range, not whole, or not numbers are refused by name, never clamped; a surface needs
// absorption from 0 to 0.99 and a positive density; the defaults stand when a field is left out.
bool FMcpAcousticOptionsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Region = TEXT("\"center\": {\"x\": 0, \"y\": 0, \"z\": 0}, \"size\": {\"x\": 1000, \"y\": 1000, \"z\": 500}");
    McpAcousticAnalysis::FOptions Options;
    FString Error;
    TestTrue(TEXT("a region alone reads"), McpAcousticAnalysis::ReadOptions(Json(TEXT("{") + Region + TEXT("}")), Options, Error));
    TestEqual(TEXT("with the default rays"), Options.Trace.Rays, 4000);
    const TPair<const TCHAR*, const TCHAR*> Refused[] = {
        {TEXT("\"cellSize\": 5"), TEXT("cellSize")},
        {TEXT("\"mergeRatio\": 2"), TEXT("mergeRatio")},
        {TEXT("\"minRoomVolume\": 0"), TEXT("minRoomVolume")},
        {TEXT("\"temperature\": 80"), TEXT("temperature")},
        {TEXT("\"humidity\": \"50\""), TEXT("humidity")},
        {TEXT("\"rays\": 1000.5"), TEXT("rays")},
        {TEXT("\"imageOrder\": 4"), TEXT("imageOrder")},
        {TEXT("\"prefix\": \"a/b\""), TEXT("prefix")},
        {TEXT("\"surfaces\": {\"wall\": {\"absorption\": [0.1, 0.1, 0.1, 0.1, 0.1, 1.2]}}"), TEXT("absorption")},
        {TEXT("\"surfaces\": {\"wall\": {\"absorption\": [0.1, 0.1, 0.1, 0.1, 0.1, 0.1], \"density\": -1}}"), TEXT("density")},
        {TEXT("\"surfaces\": {\"wall\": {\"absorption\": [0.1, 0.1, 0.1, 0.1, 0.1, 0.1], \"scattering\": 1.5}}"), TEXT("scattering")},
    };
    for (const TPair<const TCHAR*, const TCHAR*>& Case : Refused)
    {
        McpAcousticAnalysis::FOptions Each;
        Error.Reset();
        const bool bRead = McpAcousticAnalysis::ReadOptions(Json(FString::Printf(TEXT("{%s, %s}"), *Region, Case.Key)), Each, Error);
        TestTrue(FString::Printf(TEXT("%s is refused by name (%s)"), Case.Key, *Error), !bRead && Error.Contains(Case.Value));
    }
    TestFalse(TEXT("a size under 100 cm is refused"), McpAcousticAnalysis::ReadOptions(Json(TEXT("{\"center\": {\"x\": 0, \"y\": 0, \"z\": 0}, \"size\": {\"x\": 50, \"y\": 1000, \"z\": 500}}")), Options, Error));
    McpAcousticAnalysis::FOptions Custom;
    TestTrue(TEXT("a custom surface without density reads"), McpAcousticAnalysis::ReadOptions(Json(FString::Printf(TEXT("{%s, \"surfaces\": {\"wall\": {\"absorption\": [0.1, 0.1, 0.1, 0.1, 0.1, 0.1]}}}"), *Region)), Custom, Error));
    TestTrue(TEXT("with the default density"), Custom.Overrides.Num() == 1 && Custom.Overrides[0].Value.DensityKgM3 == 1200.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticCoverTest, "EngineWire.Audio.AcousticRooms.Cover", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Two rooms through a doorway are each covered by boxes of their own, none overlapping the other's; a room's coverage
// sample is all of a small room, and at most 400 distinct cells of a large one spread over all of it.
bool FMcpAcousticCoverTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAcousticRooms::FGrid Two = McpAcousticTestCases::Grid(41, 20, 12);
    McpAcousticTestCases::Wall(Two, 20, 8, 12, 9);
    const McpAcousticRooms::FSegmentation Rooms = McpAcousticRooms::Segment(Two, 0.6, 1.0);
    if (!TestEqual(TEXT("two rooms"), Rooms.Rooms.Num(), 2))
    {
        return false;
    }
    double CoveredA = 0.0, CoveredB = 0.0;
    const TArray<FBox> A = McpAcousticRooms::CoverBoxes(Two, Rooms, 0, 0.98, 12, CoveredA), B = McpAcousticRooms::CoverBoxes(Two, Rooms, 1, 0.98, 12, CoveredB);
    TestTrue(FString::Printf(TEXT("each room is covered (%.2f, %.2f)"), CoveredA, CoveredB), CoveredA >= 0.9 && CoveredB >= 0.9);
    bool bApart = true;
    for (const FBox& One : A)
    {
        for (const FBox& Other : B)
        {
            bApart = bApart && !(One.Intersect(Other) && One.Overlap(Other).GetVolume() > 1e-6);
        }
    }
    TestTrue(TEXT("no box of one room overlaps the other's"), bApart);
    TestEqual(TEXT("a 300-cell room is sampled whole"), McpAcousticAnalysis::CoverageDraw(300, 1).Num(), 300);
    const TArray<int32> Drawn = McpAcousticAnalysis::CoverageDraw(10000, 1);
    TSet<int32> Distinct(Drawn);
    TestEqual(TEXT("a large room gives 400 samples"), Drawn.Num(), McpAcousticAnalysis::RoomSamples);
    TestEqual(TEXT("all distinct"), Distinct.Num(), Drawn.Num());
    TestTrue(TEXT("from its first and its last cells' runs"), Drawn.Num() > 0 && Drawn[0] < 25 && Drawn.Last() >= 9975);
    TestTrue(TEXT("the same room draws the same cells"), McpAcousticAnalysis::CoverageDraw(10000, 1) == Drawn);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticExteriorTest, "EngineWire.Audio.AcousticInsulation.LowPass", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A level difference that is a 100 Hz one-pole low-pass under 20 dB of loss: the low-pass is found, and the volume
// makes up only the 20 dB the low-pass leaves at 125 Hz; a difference smaller than the low-pass's own is noted.
bool FMcpAcousticExteriorTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const auto OnePole = [](double Hz) { return 10.0 * FMath::LogX(10.0, 1.0 + FMath::Square(Hz / 100.0)); };
    McpAcousticAnalysis::FRoomResult Room;
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        Room.LevelDifferenceDb[Band] = 20.0 + OnePole(McpAcoustic::BandHz[Band]);
    }
    McpAcousticAnalysis::FitExterior(Room);
    TestEqual(TEXT("the low-pass at 100 Hz"), Room.ExteriorLpfHz, 100.0, 2.0);
    TestEqual(TEXT("the volume takes the 20 dB the low-pass leaves"), Room.ExteriorVolume, 0.1, 0.003);
    McpAcousticAnalysis::FRoomResult Open;
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        Open.LevelDifferenceDb[Band] = OnePole(McpAcoustic::BandHz[Band]) - 2.0;
    }
    McpAcousticAnalysis::FitExterior(Open);
    TestEqual(TEXT("past the engine's range, the volume stays at 1"), Open.ExteriorVolume, 1.0);
    TestTrue(TEXT("and the notes say so"), Open.Notes.ContainsByPredicate([](const FString& Note) { return Note.Contains(TEXT("past the engine's 1.0")); }));
    return true;
}
#endif
