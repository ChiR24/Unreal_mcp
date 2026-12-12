// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Domains/Audio/Acoustics/McpAcousticBands.h"
#include "Domains/Audio/Acoustics/McpAcousticReverb.h"
#include "Domains/Audio/Acoustics/McpAcousticRooms.h"
#include "Domains/Audio/Acoustics/McpAcousticTrace.h"
#include "Domains/Audio/Acoustics/Tests/McpAcousticTestCases.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace McpAcousticTestCases
{
McpAcousticTrace::FTrace BoxRoom(const FVector& Size)
{
    return [Size](const FVector& From, const FVector& Direction, double MaxDistance, McpAcousticTrace::FHit& Out)
    {
        double Best = MaxDistance;
        int32 Axis = INDEX_NONE;
        for (int32 A = 0; A < 3; ++A)
        {
            if (FMath::Abs(Direction[A]) < 1e-12)
            {
                continue;
            }
            const double T = ((Direction[A] > 0.0 ? Size[A] : 0.0) - From[A]) / Direction[A];
            if (T > 1e-6 && T < Best)
            {
                Best = T;
                Axis = A;
            }
        }
        if (Axis == INDEX_NONE)
        {
            return false;
        }
        Out.Distance = Best;
        Out.Normal = FVector::ZeroVector;
        Out.Normal[Axis] = Direction[Axis] > 0.0 ? -1.0 : 1.0;
        Out.Surface = 0;
        return true;
    };
}

McpAcousticRooms::FGrid Grid(int32 X, int32 Y, int32 Z, bool bShell)
{
    McpAcousticRooms::FGrid Out;
    Out.Cell = 25.0;
    Out.Size = FIntVector(X, Y, Z);
    Out.Cells.Init(McpAcousticRooms::ECell::Air, X * Y * Z);
    for (int32 I = 0; bShell && I < Out.Cells.Num(); ++I)
    {
        const FIntVector C = Out.Coord(I);
        if (C.X == 0 || C.Y == 0 || C.Z == 0 || C.X == X - 1 || C.Y == Y - 1 || C.Z == Z - 1)
        {
            Out.Cells[I] = McpAcousticRooms::ECell::Solid;
        }
    }
    return Out;
}

void Wall(McpAcousticRooms::FGrid& Out, int32 AtX, int32 DoorY0, int32 DoorY1, int32 DoorZ1)
{
    for (int32 Z = 0; Z < Out.Size.Z; ++Z)
    {
        for (int32 Y = 0; Y < Out.Size.Y; ++Y)
        {
            if (Y == 0 || Z == 0 || Y == Out.Size.Y - 1 || Z == Out.Size.Z - 1)
            {
                continue; // the shell stays
            }
            const bool bDoor = Y >= DoorY0 && Y < DoorY1 && Z < DoorZ1;
            Out.Cells[Out.Index(AtX, Y, Z)] = bDoor ? McpAcousticRooms::ECell::Air : McpAcousticRooms::ECell::Solid;
        }
    }
}

double SineDb(double Hz, double Centre)
{
    TArray<float> Samples;
    for (int32 I = 0; I < 48000; ++I)
    {
        Samples.Add(float(FMath::Sin(2.0 * PI * Hz * I / 48000.0)));
    }
    McpAcoustic::OctaveFilter(Samples, Centre, 48000.0);
    double Energy = 0.0;
    for (int32 I = 24000; I < 48000; ++I)
    {
        Energy += double(Samples[I]) * Samples[I];
    }
    return 10.0 * FMath::LogX(10.0, Energy / 24000.0 / 0.5);
}
} // namespace McpAcousticTestCases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticBandsTest, "EngineWire.Audio.AcousticBands", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// ISO 9613-1 against its published table (20 C, 70% RH, dB/km), and the octave filter's pass band and skirts.
bool FMcpAcousticBandsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const double Table[6] = {0.3, 1.1, 2.8, 5.0, 9.0, 22.9};
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        TestEqual(FString::Printf(TEXT("air at %.0f Hz"), McpAcoustic::BandHz[Band]),
                  1000.0 * McpAcoustic::AirAttenuationDbPerM(McpAcoustic::BandHz[Band], 20.0, 70.0), Table[Band], FMath::Max(0.1, 0.02 * Table[Band]));
    }
    TestEqual(TEXT("1 kHz passes its own band"), McpAcousticTestCases::SineDb(1000.0, 1000.0), 0.0, 0.2);
    const double Above = McpAcousticTestCases::SineDb(2000.0, 1000.0), Below = McpAcousticTestCases::SineDb(500.0, 1000.0);
    TestTrue(TEXT("an octave above is about 20 dB down (third order)"), Above < -17.0 && Above > -22.0);
    TestTrue(TEXT("an octave below is about 20 dB down"), Below < -17.0 && Below > -22.0);
    TestEqual(TEXT("carpet reads as carpet"), McpAcoustic::SurfaceForName(TEXT("M_Carpet_Blue")).Name, FString(TEXT("carpet")));
    TestEqual(TEXT("acoustic tile reads as acoustic"), McpAcoustic::SurfaceForName(TEXT("MI_AcousticTile")).Name, FString(TEXT("acoustic")));
    TestEqual(TEXT("an unknown name reads as plaster"), McpAcoustic::SurfaceForName(TEXT("M_Thing")).Name, FString(TEXT("plaster")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticSurfacesTest, "EngineWire.Audio.AcousticSurfaces", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The caller's surfaces: a custom one named like a built-in (wood) keeps its own values, a word given a built-in's name
// (carpet as glass) reads as that built-in, and a word no override holds as the built-in it names.
bool FMcpAcousticSurfacesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    auto Cube = [](double Side)
    {
        const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
        Out->SetNumberField(TEXT("x"), Side);
        Out->SetNumberField(TEXT("y"), Side);
        Out->SetNumberField(TEXT("z"), Side);
        return Out;
    };
    TArray<TSharedPtr<FJsonValue>> Absorption;
    Absorption.Init(MakeShared<FJsonValueNumber>(0.5), McpAcoustic::Bands);
    const TSharedPtr<FJsonObject> Wood = MakeShared<FJsonObject>(), Surfaces = MakeShared<FJsonObject>(), Payload = MakeShared<FJsonObject>();
    Wood->SetArrayField(TEXT("absorption"), Absorption);
    Wood->SetNumberField(TEXT("scattering"), 0.7);
    Wood->SetNumberField(TEXT("density"), 300.0);
    Surfaces->SetObjectField(TEXT("wood"), Wood);
    Surfaces->SetStringField(TEXT("carpet"), TEXT("glass"));
    Payload->SetObjectField(TEXT("center"), Cube(0.0));
    Payload->SetObjectField(TEXT("size"), Cube(1000.0));
    Payload->SetObjectField(TEXT("surfaces"), Surfaces);
    McpAcousticAnalysis::FOptions Options;
    FString Error;
    const bool bRead = McpAcousticAnalysis::ReadOptions(Payload, Options, Error);
    if (!TestTrue(FString::Printf(TEXT("the surfaces read (%s)"), *Error), bRead))
    {
        return false;
    }
    const TArray<McpAcoustic::FSurface> All = McpAcousticAnalysis::ScanSurfaces(Options);
    const int32 Floor = McpAcousticAnalysis::SurfaceIndex(TEXT("Floor SM_Plank M_Wood_Oak"), Options, All);
    const int32 Rug = McpAcousticAnalysis::SurfaceIndex(TEXT("Rug M_Carpet_Red"), Options, All);
    const int32 Wall = McpAcousticAnalysis::SurfaceIndex(TEXT("Wall M_Brick"), Options, All);
    if (!TestTrue(TEXT("every component has a surface"), All.IsValidIndex(Floor) && All.IsValidIndex(Rug) && All.IsValidIndex(Wall)))
    {
        return false;
    }
    TestEqual(TEXT("the custom wood keeps its absorption, not the built-in wood's"), All[Floor].Absorption[0], 0.5);
    TestEqual(TEXT("and its scattering"), All[Floor].Scattering, 0.7);
    TestEqual(TEXT("and its density"), All[Floor].DensityKgM3, 300.0);
    TestEqual(TEXT("carpet given as glass reads as glass"), All[Rug].Absorption[0], McpAcoustic::FindSurface(TEXT("glass"))->Absorption[0]);
    TestEqual(TEXT("brick, which no override holds, reads as the built-in brick"), All[Wall].Name, FString(TEXT("brick")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticRoomsTest, "EngineWire.Audio.AcousticRooms.Segment", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Exact distances on a line; two rooms through a doorway, one room once the wall is gone, an alcove kept in its room.
bool FMcpAcousticRoomsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAcousticRooms::FGrid Line = McpAcousticTestCases::Grid(9, 1, 1, false);
    Line.Cells[0] = Line.Cells[8] = McpAcousticRooms::ECell::Solid;
    const TArray<float> D = McpAcousticRooms::DistanceToSolid(Line);
    TestEqual(TEXT("distance at the middle"), double(D[4]), 4.0, 1e-6);
    TestEqual(TEXT("distance next to a wall"), double(D[1]), 1.0, 1e-6);

    // Two 4.75 x 4.5 x 2.5 m rooms (inside the shell) and a wall across the middle.
    McpAcousticRooms::FGrid Two = McpAcousticTestCases::Grid(41, 20, 12);
    McpAcousticTestCases::Wall(Two, 20, 8, 12, 9); // a 1 m by 2 m doorway
    McpAcousticRooms::FSegmentation Rooms = McpAcousticRooms::Segment(Two, 0.6, 1.0);
    TestEqual(TEXT("a doorway parts two rooms"), Rooms.Rooms.Num(), 2);
    TestTrue(TEXT("with a portal between them"), Rooms.Portals.ContainsByPredicate([](const McpAcousticRooms::FPortal& P) { return P.B != INDEX_NONE; }));
    McpAcousticRooms::FGrid One = McpAcousticTestCases::Grid(41, 20, 12);
    McpAcousticTestCases::Wall(One, 20, 1, 19, 11); // no wall left inside the shell
    TestEqual(TEXT("no wall, one room"), McpAcousticRooms::Segment(One, 0.6, 1.0).Rooms.Num(), 1);
    McpAcousticRooms::FGrid Alcove = McpAcousticTestCases::Grid(41, 20, 12);
    McpAcousticTestCases::Wall(Alcove, 20, 1, 15, 11); // the wall leaves a 3.5 m wide opening floor to ceiling
    TestEqual(TEXT("a wide opening keeps one room"), McpAcousticRooms::Segment(Alcove, 0.6, 1.0).Rooms.Num(), 1);
    double Covered = 0.0;
    TestEqual(TEXT("a box room is one box"), McpAcousticRooms::CoverBoxes(One, McpAcousticRooms::Segment(One, 0.6, 1.0), 0, 0.98, 12, Covered).Num(), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticTraceTest, "EngineWire.Audio.AcousticTrace.Box", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A 6 x 5 x 3 m box: the six first-order images at their exact delays, and a diffuse decay near Eyring's.
bool FMcpAcousticTraceTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FVector Size(600.0, 500.0, 300.0);
    McpAcoustic::FSurface Wall;
    Wall.Name = TEXT("test");
    Wall.Absorption = McpAcoustic::FBands::All(0.2);
    Wall.Scattering = 0.7;
    McpAcousticTrace::FSettings Settings;
    Settings.Rays = 6000;
    Settings.ImageOrder = 2;
    Settings.MaxSeconds = 3.0;
    Settings.HumidityPct = 50.0;
    const FVector Source(200.0, 150.0, 120.0), Receiver(420.0, 330.0, 170.0);
    const TArray<McpAcousticTrace::FResponse> Out = McpAcousticTrace::Run({Wall}, McpAcousticTestCases::BoxRoom(Size), Source, {Receiver}, Settings);
    if (!TestEqual(TEXT("one response for the one receiver"), Out.Num(), 1))
    {
        return false;
    }
    int32 First = 0;
    for (const McpAcousticTrace::FReflection& Image : Out[0].Images)
    {
        First += Image.Order == 1 ? 1 : 0;
    }
    TestEqual(TEXT("six first-order images"), First, 6);
    TestTrue(TEXT("second-order images found"), Out[0].Images.Num() > 6);
    if (Out[0].Images.IsEmpty())
    {
        return false; // the counts above say what is missing; there is no first reflection to time
    }
    const FVector Floor(Source.X, Source.Y, -Source.Z); // the floor's image, the nearest one here
    TestEqual(TEXT("floor reflection delay"), Out[0].Images[0].Seconds, (Floor - Receiver).Size() / McpAcoustic::SpeedOfSound, 1e-6);
    const McpAcousticTrace::FParameters Iso = McpAcousticTrace::Parameters(McpAcousticTrace::EnergyTime(Out[0]), Out[0].BinSeconds, Out[0].DirectSeconds);
    const double V = 90.0, S = 2.0 * (30.0 + 18.0 + 15.0), Air = 4.0 * 0.0010 * V; // 4 m V at 1 kHz, 20 C 50%: about 0.001 per m
    const double Eyring = 0.161 * V / (-S * FMath::Loge(0.8) + Air);
    TestTrue(TEXT("the 1 kHz T30 is measured, not a T20 estimate"), Iso.bT30[3]);
    TestTrue(FString::Printf(TEXT("1 kHz T30 %.2f s near Eyring's %.2f s"), Iso.T30[3], Eyring), Iso.bT30[3] && FMath::Abs(Iso.T30[3] - Eyring) / Eyring < 0.12);
    TestEqual(TEXT("mean free path 4V/S"), Out[0].MeanFreePathCm / 100.0, 4.0 * V / S, 0.06 * 4.0 * V / S);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticReverbTest, "EngineWire.Audio.AcousticReverb.Fit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The engine's own reverb heard: a longer DecayTime decays longer, and the fit lands a 1.2 s room within 5%.
bool FMcpAcousticReverbTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAcousticReverb::FParams Short, Long;
    Short.DecayTime = 0.8f;
    Long.DecayTime = 3.0f;
    const McpAcousticReverb::FHeard A = McpAcousticReverb::Listen(Short, 0.05), B = McpAcousticReverb::Listen(Long, 0.05);
    TestTrue(FString::Printf(TEXT("decay grows with DecayTime (%.2f s, %.2f s)"), A.T30Mid, B.T30Mid), B.T30Mid > A.T30Mid && A.bT30Read && B.bT30Read);
    McpAcousticReverb::FTarget Target;
    Target.T30Mid = 1.2;
    Target.T30HighRatio = 0.8;
    Target.LateHighRatio = 0.6;
    Target.EarlyLateDb = -3.0;
    Target.EarlyHighRatio = 0.8;
    Target.MixingTime = 0.04;
    Target.ReflectionsDelay = 0.008;
    Target.WetOverDry = 0.5;
    McpAcousticReverb::FHeard Heard;
    TArray<FString> Notes;
    McpAcousticReverb::Solve(Target, Heard, Notes);
    TestTrue(FString::Printf(TEXT("fitted T30 %.3f s for 1.2 s"), Heard.T30Mid), Heard.bT30Read && FMath::Abs(Heard.T30Mid - 1.2) / 1.2 < 0.05);
    TestTrue(FString::Printf(TEXT("high over mid %.2f for 0.8"), Heard.T30HighRatio), FMath::Abs(Heard.T30HighRatio - 0.8) / 0.8 < 0.10);
    // A hard room whose highs die twice as fast: the plate's damping takes every band with it, so DecayTime keeps the
    // 4 s and the high-band ratio stops where the damping still lets it, which the notes say.
    Target.T30Mid = 4.0;
    Target.T30HighRatio = 0.5;
    Notes.Reset();
    McpAcousticReverb::Solve(Target, Heard, Notes);
    TestTrue(FString::Printf(TEXT("fitted T30 %.3f s for 4 s"), Heard.T30Mid), Heard.bT30Read && FMath::Abs(Heard.T30Mid - 4.0) / 4.0 < 0.05);
    TestTrue(FString::Printf(TEXT("high over mid %.2f, under 1 and over 0.5"), Heard.T30HighRatio), Heard.T30HighRatio < 0.95 && Heard.T30HighRatio > 0.5);
    TestTrue(TEXT("the plate's reach is noted"), Notes.ContainsByPredicate([](const FString& Note) { return Note.Contains(TEXT("damping reaches")); }));
    return true;
}
#endif
