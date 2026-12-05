// Copyright (c) 2025 EngineWire Contributors
//
// Where weathering gathered (McpWeathering.h): deposits binned by place and face, the way water runs on a face, and the
// spots each layer's decals take.

#include "Domains/Environment/Decals/McpWeathering.h"

namespace McpWeathering
{
uint64 FBins::Key(const FVector& Position, const FVector& Normal) const
{
    const FVector Abs = Normal.GetAbs();
    const int32 Axis = Abs.X >= Abs.Y && Abs.X >= Abs.Z ? 0 : Abs.Y >= Abs.Z ? 1 : 2;
    const uint64 Face = static_cast<uint64>(Axis * 2 + (Normal[Axis] < 0.0 ? 1 : 0));
    // 20 bits a coordinate: a million cells across, centred on the origin.
    const auto Bits = [this](double Value) { return static_cast<uint64>(FMath::Clamp(FMath::FloorToInt64(Value / CellCm) + (1 << 19), int64(0), int64((1 << 20) - 1))); };
    return (Bits(Position.X) << 43) | (Bits(Position.Y) << 23) | (Bits(Position.Z) << 3) | Face;
}

void FBins::Deposit(const FVector& Position, const FVector& Normal, double Amount, const AActor* Actor)
{
    if (Amount <= 0.0)
    {
        return;
    }
    FBin& Bin = Cells.FindOrAdd(Key(Position, Normal));
    Bin.SumPosition += Position;
    Bin.SumNormal += Normal;
    Bin.Amount += Amount;
    Bin.Hits += 1;
    Bin.Actor = Bin.Actor ? Bin.Actor : Actor;
}

double FBins::MaxAmount() const
{
    double Max = 0.0;
    for (const TPair<uint64, FBin>& Cell : Cells)
    {
        Max = FMath::Max(Max, Cell.Value.Amount);
    }
    return Max;
}

FVector Downhill(const FVector& Normal, double HoldsAboveZ)
{
    const FVector N = Normal.GetSafeNormal();
    if (N.Z >= HoldsAboveZ)
    {
        return FVector::ZeroVector;
    }
    // Gravity less its part into the face; straight down on a face that looks down (water drips from it).
    const FVector Along = FVector(0.0, 0.0, -1.0) - N * (-N.Z);
    return Along.SizeSquared() > 1e-8 ? Along.GetSafeNormal() : FVector(0.0, 0.0, -1.0);
}

TArray<FSpot> Pick(const FBins& Bins, double MinShare, double Spacing, int32 Count)
{
    TArray<FSpot> Out;
    const double Max = Bins.MaxAmount();
    if (Max <= 0.0)
    {
        return Out;
    }
    TArray<const FBin*> Sorted;
    for (const TPair<uint64, FBin>& Cell : Bins.Cells)
    {
        if (Cell.Value.Amount >= MinShare * Max)
        {
            Sorted.Add(&Cell.Value);
        }
    }
    // Most gathered first; a tie by place, so the same deposits pick the same spots.
    Sorted.Sort([](const FBin& A, const FBin& B) {
        if (A.Amount != B.Amount)
        {
            return A.Amount > B.Amount;
        }
        const FVector PA = A.Position(), PB = B.Position();
        return PA.X != PB.X ? PA.X < PB.X : PA.Y != PB.Y ? PA.Y < PB.Y : PA.Z < PB.Z;
    });
    for (const FBin* Bin : Sorted)
    {
        if (Out.Num() >= Count)
        {
            break;
        }
        const FVector At = Bin->Position();
        if (!Out.ContainsByPredicate([&](const FSpot& Spot) { return FVector::DistSquared(Spot.Position, At) < Spacing * Spacing; }))
        {
            Out.Add({At, Bin->Normal(), Bin->Amount / Max, Bin->Actor});
        }
    }
    return Out;
}

double FacingDeg(const FVector& Projects, const FVector& Normal)
{
    const double Cos = FVector::DotProduct(Projects.GetSafeNormal(), -Normal.GetSafeNormal());
    return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Cos, -1.0, 1.0)));
}
} // namespace McpWeathering
