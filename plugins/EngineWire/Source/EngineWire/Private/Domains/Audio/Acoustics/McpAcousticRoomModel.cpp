// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

#include "Async/ParallelFor.h"
#include "HAL/PlatformTime.h"

namespace McpAcousticAnalysis
{
namespace
{
using McpAcoustic::Bands;
using McpAcoustic::FBands;

// Receivers well inside the room, spread by farthest-point sampling away from the source and from each other.
TArray<int32> PickReceivers(const FResult& Result, const McpAcousticRooms::FRoom& Room, int32 Count, double MinApartCm)
{
    const McpAcousticRooms::FGrid& Grid = Result.Grid;
    const TArray<float>& Distance = Result.Segmentation.Distance;
    const double Inside = FMath::Max(1.0, 0.5 * Distance[Room.Peak]);
    TArray<int32> Picked;
    TArray<FVector> Taken = {Grid.Centre(Room.Peak)};
    for (int32 Round = 0; Round < Count; ++Round)
    {
        int32 Best = INDEX_NONE;
        double BestGap = MinApartCm;
        for (const int32 Cell : Room.Cells)
        {
            if (Distance[Cell] < Inside)
            {
                continue;
            }
            const FVector At = Grid.Centre(Cell);
            double Gap = TNumericLimits<double>::Max();
            for (const FVector& Other : Taken)
            {
                Gap = FMath::Min(Gap, FVector::Dist(At, Other));
            }
            if (Gap > BestGap)
            {
                BestGap = Gap;
                Best = Cell;
            }
        }
        if (Best == INDEX_NONE)
        {
            break;
        }
        Picked.Add(Best);
        Taken.Add(Grid.Centre(Best));
    }
    return Picked;
}

double Pair(const FBands& Value, int32 A, int32 B) { return Value[A] + Value[B]; }

// What the engine's reverb is fitted to: the traced responses, the direct sound left to the dry path.
void BuildTarget(const TArray<McpAcousticTrace::FResponse>& Responses, FRoomResult& Room)
{
    const double MixingTime = (20.0 * Room.VolumeM3 / FMath::Max(Room.SurfaceM2, 1e-3) + 12.0) / 1000.0;
    double Early[Bands] = {}, Late[Bands] = {}, AtMetre = 0.0, FirstDelay = 0.0;
    int32 Delays = 0;
    for (const McpAcousticTrace::FResponse& Response : Responses)
    {
        for (int32 Bin = 0; Bin < Response.Late.Num(); ++Bin)
        {
            const double Since = Bin * Response.BinSeconds - Response.DirectSeconds;
            for (int32 Band = 0; Band < Bands; ++Band)
            {
                (Since < MixingTime ? Early[Band] : Late[Band]) += Response.Late[Bin][Band];
            }
        }
        for (const McpAcousticTrace::FReflection& Image : Response.Images)
        {
            for (int32 Band = 0; Band < Bands; ++Band)
            {
                (Image.Seconds - Response.DirectSeconds < MixingTime ? Early[Band] : Late[Band]) += Image.Energy[Band];
            }
        }
        AtMetre += Response.DirectAtMetre;
        if (Response.Images.Num() > 0 && Response.bDirectHeard)
        {
            FirstDelay += Response.Images[0].Seconds - Response.DirectSeconds;
            ++Delays;
        }
    }
    McpAcousticReverb::FTarget& Target = Room.Target;
    Target.MixingTime = MixingTime;
    Target.ReflectionsDelay = Delays > 0 ? FirstDelay / Delays : Room.MeanFreePathM / 343.0;
    Target.T30Mid = 0.5 * (Room.Iso.T30[2] + Room.Iso.T30[3]);
    Target.T30HighRatio = Target.T30Mid > 0.0 ? 0.5 * (Room.Iso.T30[4] + Room.Iso.T30[5]) / Target.T30Mid : 1.0;
    Target.bHighRead = Room.Iso.bT30[4] && Room.Iso.bT30[5];
    const double EarlyMid = Early[2] + Early[3], LateMid = Late[2] + Late[3];
    Target.EarlyLateDb = EarlyMid > 0.0 && LateMid > 0.0 ? 10.0 * FMath::LogX(10.0, EarlyMid / LateMid) : 0.0;
    Target.LateHighRatio = LateMid > 0.0 ? (Late[4] + Late[5]) / LateMid : 1.0;
    Target.EarlyHighRatio = EarlyMid > 0.0 ? (Early[4] + Early[5]) / EarlyMid : 1.0;
    Target.WetOverDry = AtMetre > 0.0 ? (EarlyMid + LateMid) / (2.0 * AtMetre) : 1.0; // two mid bands of direct sound at 1 m
}

// The receivers' measures averaged. A band's T30 is the mean of the receivers whose decay reached the T30 range; a band
// none of them reached keeps the mean of their T20 estimates, marked unread.
McpAcousticTrace::FParameters Average(const TArray<McpAcousticTrace::FParameters>& Each)
{
    McpAcousticTrace::FParameters Into;
    const double Weight = 1.0 / FMath::Max(1, Each.Num());
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        double Measured = 0.0, Estimated = 0.0;
        int32 Read = 0;
        for (const McpAcousticTrace::FParameters& One : Each)
        {
            Into.Edt[Band] += One.Edt[Band] * Weight;
            Into.T20[Band] += One.T20[Band] * Weight;
            Into.C50[Band] += One.C50[Band] * Weight;
            Into.C80[Band] += One.C80[Band] * Weight;
            Into.D50[Band] += One.D50[Band] * Weight;
            Into.Ts[Band] += One.Ts[Band] * Weight;
            Estimated += One.T30[Band] * Weight;
            Measured += One.bT30[Band] ? One.T30[Band] : 0.0;
            Read += One.bT30[Band] ? 1 : 0;
        }
        Into.T30[Band] = Read > 0 ? Measured / Read : Estimated;
        Into.bT30[Band] = Read > 0;
    }
    return Into;
}
} // namespace

TArray<int32> CoverageDraw(int32 Cells, int32 Seed)
{
    // Cut into at most RoomSamples equal runs, one cell drawn from each: every cell is as likely to be drawn as any
    // other, and no run of the cells' order (by distance from the walls, ties by index) is drawn more than its share.
    const int32 Drawn = FMath::Min(Cells, RoomSamples); // mcp-cap: sample samples (coverage is judged on at most 400 spots of a room)
    FRandomStream Draw(Seed);
    TArray<int32> Out;
    Out.Reserve(Drawn);
    for (int32 Run = 0; Run < Drawn; ++Run)
    {
        const int32 From = int32(int64(Run) * Cells / Drawn), To = int32(int64(Run + 1) * Cells / Drawn);
        Out.Add(From + Draw.RandHelper(To - From));
    }
    return Out;
}

bool Analyze(UWorld* World, const FOptions& Options, FResult& Out, FString& OutError, FString& OutCode)
{
    const double Start = FPlatformTime::Seconds();
    McpAcousticTrace::FTrace Trace;
    if (!Scan(World, Options, Out, Trace, OutError, OutCode))
    {
        return false;
    }
    Out.Segmentation = McpAcousticRooms::Segment(Out.Grid, Options.MergeRatio, Options.MinRoomM3);
    for (int32 Index = 0; Index < Out.Segmentation.Rooms.Num(); ++Index)
    {
        const McpAcousticRooms::FRoom& Cells = Out.Segmentation.Rooms[Index];
        FRoomResult& Room = Out.Rooms.AddDefaulted_GetRef();
        Room.Index = Index;
        Room.VolumeM3 = Cells.VolumeM3;
        Room.Source = Out.Grid.Centre(Cells.Peak);
        McpAcousticTrace::FSettings Settings = Options.Trace;
        Settings.ReceiverRadius = FMath::Clamp(15.0 * FMath::Pow(Room.VolumeM3, 1.0 / 3.0), 30.0, 100.0);
        for (const int32 Cell : PickReceivers(Out, Cells, 3, FMath::Max(100.0, 2.0 * Settings.ReceiverRadius)))
        {
            Room.Receivers.Add(Out.Grid.Centre(Cell));
        }
        for (const int32 At : CoverageDraw(Cells.Cells.Num(), Index + 1))
        {
            Room.Samples.Add(Out.Grid.Centre(Cells.Cells[At]));
        }
        Room.Boxes = McpAcousticRooms::CoverBoxes(Out.Grid, Out.Segmentation, Index, 0.98, 12, Room.Covered);
        if (Room.Receivers.Num() == 0)
        {
            Room.Notes.Add(TEXT("too small for a receiver a metre from its source"));
            continue;
        }
        Room.Responses = McpAcousticTrace::Run(Out.Surfaces, Trace, Room.Source, Room.Receivers, Settings);
        const TArray<McpAcousticTrace::FResponse>& Responses = Room.Responses;
        Room.MeanFreePathM = Responses[0].MeanFreePathCm / 100.0;
        Room.SurfaceM2 = Room.MeanFreePathM > 0.0 ? 4.0 * Room.VolumeM3 / Room.MeanFreePathM : 0.0; // Kac: mean free path 4V/S
        Room.OpenShare = Responses[0].Escaped.Mid();
        Room.bOutdoors = Room.OpenShare >= Options.OpenSkip;
        TArray<McpAcousticTrace::FParameters> Each;
        for (const McpAcousticTrace::FResponse& Response : Responses)
        {
            Each.Add(McpAcousticTrace::Parameters(McpAcousticTrace::EnergyTime(Response), Response.BinSeconds, Response.DirectSeconds));
            Room.Images += Response.Images.Num();
        }
        Room.Iso = Average(Each);
        Room.Images /= Responses.Num();
        Room.bDecayRead = Room.Iso.bT30[2] && Room.Iso.bT30[3];
        BuildTarget(Responses, Room);
        Insulate(Out, Trace, Room);
        if (Room.bOutdoors)
        {
            Room.Notes.Add(FString::Printf(TEXT("%.0f%% of its sound energy flies out: outdoors, no room reverb"), 100.0 * Room.OpenShare));
        }
    }
    // Each room's plate reverb fitted on its own thread: every fit runs its own engine reverb instances.
    ParallelFor(Options.bFitPlate ? Out.Rooms.Num() : 0, [&Out](int32 Index)
    {
        FRoomResult& Room = Out.Rooms[Index];
        if (!Room.bOutdoors && Room.bDecayRead)
        {
            Room.Reverb = McpAcousticReverb::Solve(Room.Target, Room.Heard, Room.Notes);
            Room.bFitted = true;
        }
    });
    Out.Seconds = FPlatformTime::Seconds() - Start;
    return true;
}
} // namespace McpAcousticAnalysis
