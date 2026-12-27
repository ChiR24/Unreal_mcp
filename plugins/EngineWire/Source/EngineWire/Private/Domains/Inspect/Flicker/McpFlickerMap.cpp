// McpFlickerMap.cpp: which pixels of a picture change to and fro while the same moment is drawn again and again (McpFlicker.h).
#include "Domains/Inspect/Flicker/McpFlicker.h"

namespace McpFlicker
{
namespace MapParts
{
constexpr float Seen = 10.0f; // of 255: a smaller change of brightness is noise nobody sees
constexpr int32 Block = 16;   // reduced pixels
constexpr int32 Few = 6;      // flickering pixels a block needs to belong to a spot
} // namespace MapParts

void FMap::See(const TArray<FColor>& Pixels, const FIntPoint& Size)
{
    if (Size != Full || Drawings == 0)
    {
        *this = FMap();
        Full = Size;
        Cell = FMath::Max(1, Size.X / 960);
        Small = Size / Cell;
        Peak.SetNumZeroed(Small.X * Small.Y);
        Way.SetNumZeroed(Small.X * Small.Y);
        Turns.SetNumZeroed(Small.X * Small.Y);
    }
    if (Pixels.Num() < Size.X * Size.Y)
    {
        return;
    }
    const float Whole = 256.0f * Cell * Cell;
    for (int32 Y = 0, At = 0; Y < Small.Y; ++Y)
    {
        for (int32 X = 0; X < Small.X; ++X, ++At)
        {
            const FColor* Row = &Pixels[Y * Cell * Size.X + X * Cell];
            int32 Sum = 0;
            for (int32 Down = 0; Down < Cell; ++Down, Row += Size.X)
            {
                for (int32 Across = 0; Across < Cell; ++Across)
                {
                    Sum += 54 * Row[Across].R + 183 * Row[Across].G + 19 * Row[Across].B;
                }
            }
            const float Now = Sum / Whole;
            const float Change = Now - Peak[At];
            if (Drawings == 0 || Change * Way[At] > 0.0f)
            {
                Peak[At] = Now; // the first, or farther the same way
            }
            else if (FMath::Abs(Change) > MapParts::Seen)
            {
                Turns[At] += Way[At] != 0 && Turns[At] < MAX_uint8 ? 1 : 0;
                Way[At] = Change > 0.0f ? 1 : -1;
                Peak[At] = Now;
            }
        }
    }
    ++Drawings;
}

double FMap::Percent() const
{
    int32 Count = 0;
    for (int32 At = 0; At < Turns.Num(); ++At)
    {
        Count += Flickers(At) ? 1 : 0;
    }
    return Turns.Num() > 0 ? 100.0 * Count / Turns.Num() : 0.0;
}

TArray<FSpot> FMap::Spots(int32 Most) const
{
    using namespace MapParts;
    const FIntPoint Blocks((Small.X + Block - 1) / Block, (Small.Y + Block - 1) / Block);
    TArray<int32> Count;
    Count.SetNumZeroed(Blocks.X * Blocks.Y);
    for (int32 At = 0; At < Turns.Num(); ++At)
    {
        Count[At / Small.X / Block * Blocks.X + At % Small.X / Block] += Flickers(At) ? 1 : 0;
    }
    TArray<FSpot> Out;
    for (int32 First = 0; First < Count.Num(); ++First)
    {
        if (Count[First] < Few)
        {
            continue;
        }
        // This block and all that touch one of its own.
        FSpot& Spot = Out.AddDefaulted_GetRef();
        Spot.Box = FIntRect(Full, FIntPoint::ZeroValue);
        int32 Total = 0;
        FVector2D Middle = FVector2D::ZeroVector;
        TArray<int32> Open = {First};
        Count[First] = 0;
        while (Open.Num() > 0)
        {
            const FIntPoint Of(Open.Last() % Blocks.X, Open.Last() / Blocks.X);
            Open.Pop();
            FIntPoint Worst = FIntPoint::ZeroValue;
            int32 WorstTurns = 0;
            for (int32 Y = Of.Y * Block; Y < FMath::Min((Of.Y + 1) * Block, Small.Y); ++Y)
            {
                for (int32 X = Of.X * Block; X < FMath::Min((Of.X + 1) * Block, Small.X); ++X)
                {
                    const int32 At = Y * Small.X + X;
                    if (!Flickers(At))
                    {
                        continue;
                    }
                    ++Total;
                    const FIntPoint Pixel(X * Cell, Y * Cell);
                    Middle += FVector2D(Pixel);
                    Spot.Box.Min = Spot.Box.Min.ComponentMin(Pixel);
                    Spot.Box.Max = Spot.Box.Max.ComponentMax(Pixel + FIntPoint(Cell, Cell));
                    if (Turns[At] > WorstTurns)
                    {
                        WorstTurns = Turns[At];
                        Worst = Pixel + FIntPoint(Cell / 2, Cell / 2);
                    }
                }
            }
            Spot.Points.Add(Worst);
            for (int32 Y = FMath::Max(Of.Y - 1, 0); Y <= FMath::Min(Of.Y + 1, Blocks.Y - 1); ++Y)
            {
                for (int32 X = FMath::Max(Of.X - 1, 0); X <= FMath::Min(Of.X + 1, Blocks.X - 1); ++X)
                {
                    int32& Beside = Count[Y * Blocks.X + X];
                    if (Beside >= Few)
                    {
                        Beside = 0;
                        Open.Add(Y * Blocks.X + X);
                    }
                }
            }
        }
        Spot.Percent = 100.0 * Total / Turns.Num();
        // The point nearest the middle first: what a lamp shines on flickers with it, several times as wide as the lamp, and five points
        // taken evenly all missed it. Then a few of the others, evenly over the order their blocks were met in.
        Middle /= Total;
        FIntPoint Nearest = Spot.Points[0];
        for (const FIntPoint& Each : Spot.Points)
        {
            Nearest = FVector2D::DistSquared(FVector2D(Each), Middle) < FVector2D::DistSquared(FVector2D(Nearest), Middle) ? Each : Nearest;
        }
        const int32 Kept = FMath::Min(Spot.Points.Num(), 5);
        for (int32 At = 0; At < Kept; ++At)
        {
            Spot.Points[At] = Spot.Points[At * Spot.Points.Num() / Kept];
        }
        Spot.Points.SetNum(Kept);
        Spot.Points[0] = Nearest;
    }
    Out.Sort([](const FSpot& A, const FSpot& B) { return A.Percent > B.Percent; });
    Out.SetNum(FMath::Min(Out.Num(), Most));
    return Out;
}
} // namespace McpFlicker
