// Copyright (c) 2025 EngineWire Contributors

#include "Biome/McpBiome.h"

namespace McpBiome
{
bool FGround::Sample(const FVector2D& At, double& OutZ, FVector& OutNormal) const
{
    const FVector2D Local = (At - Origin) / Cell;
    const int32 X0 = FMath::FloorToInt(Local.X), Y0 = FMath::FloorToInt(Local.Y);
    if (X0 < 0 || Y0 < 0 || X0 + 1 >= Width || Y0 + 1 >= Height)
    {
        // The last row and column have no neighbour to blend with: take the sample itself.
        const int32 X = FMath::RoundToInt(Local.X), Y = FMath::RoundToInt(Local.Y);
        if (X < 0 || Y < 0 || X >= Width || Y >= Height || !Valid[Y * Width + X])
        {
            return false;
        }
        OutZ = Z[Y * Width + X];
        OutNormal = Normal[Y * Width + X];
        return true;
    }
    const int32 I00 = Y0 * Width + X0, I10 = I00 + 1, I01 = I00 + Width, I11 = I01 + 1;
    // A corner off the ground (a gap, an obstacle) makes the cell no place to grow: blending across it invents ground.
    if (!Valid[I00] || !Valid[I10] || !Valid[I01] || !Valid[I11])
    {
        return false;
    }
    const double FX = Local.X - X0, FY = Local.Y - Y0;
    OutZ = FMath::Lerp(FMath::Lerp(Z[I00], Z[I10], FX), FMath::Lerp(Z[I01], Z[I11], FX), FY);
    OutNormal = FMath::Lerp(FMath::Lerp(Normal[I00], Normal[I10], FX), FMath::Lerp(Normal[I01], Normal[I11], FX), FY).GetSafeNormal();
    return !OutNormal.IsNearlyZero();
}

FVector2D FGround::SlopeRange(const FVector2D& At) const
{
    const FVector2D Local = (At - Origin) / Cell;
    const int32 X0 = FMath::FloorToInt(Local.X), Y0 = FMath::FloorToInt(Local.Y);
    if (X0 < 0 || Y0 < 0 || X0 + 1 >= Width || Y0 + 1 >= Height)
    {
        const int32 Index = FMath::Clamp(FMath::RoundToInt(Local.Y), 0, Height - 1) * Width + FMath::Clamp(FMath::RoundToInt(Local.X), 0, Width - 1);
        const double Slope = SlopeDeg(Normal[Index]);
        return FVector2D(Slope, Slope);
    }
    const int32 I00 = Y0 * Width + X0, I10 = I00 + 1, I01 = I00 + Width, I11 = I01 + 1;
    const FVector P00(0.0, 0.0, Z[I00]), P10(Cell, 0.0, Z[I10]), P01(0.0, Cell, Z[I01]), P11(Cell, Cell, Z[I11]);
    const FVector Faces[] = {FVector::CrossProduct(P10 - P00, P11 - P00), FVector::CrossProduct(P11 - P00, P01 - P00),
                             FVector::CrossProduct(P10 - P00, P01 - P00), FVector::CrossProduct(P01 - P11, P10 - P11),
                             Normal[I00], Normal[I10], Normal[I01], Normal[I11]};
    FVector2D Range(90.0, 0.0);
    for (const FVector& Face : Faces)
    {
        const double Slope = SlopeDeg(Face);
        Range = FVector2D(FMath::Min(Range.X, Slope), FMath::Max(Range.Y, Slope));
    }
    return Range;
}

double SlopeDeg(const FVector& Normal)
{
    return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Normal.GetSafeNormal().Z, -1.0, 1.0)));
}

double DistanceToPolyline2D(const FVector2D& At, const TArray<FVector>& Points)
{
    if (Points.Num() == 1)
    {
        return FVector2D::Distance(At, FVector2D(Points[0]));
    }
    double Best = TNumericLimits<double>::Max();
    for (int32 Index = 1; Index < Points.Num(); ++Index)
    {
        const FVector2D A(Points[Index - 1]), B(Points[Index]);
        const FVector2D AB = B - A;
        const double Length2 = AB.SizeSquared();
        const double T = Length2 > SMALL_NUMBER ? FMath::Clamp(FVector2D::DotProduct(At - A, AB) / Length2, 0.0, 1.0) : 0.0;
        Best = FMath::Min(Best, FVector2D::Distance(At, A + AB * T));
    }
    return Best;
}

bool BlocksSightline(const FSightline& Line, const FVector& Location, double RadiusCm, double BottomCm, double TopCm)
{
    // The nearest point of the segment, in plan, ends included: a footprint reaching round an end still covers it.
    const FVector2D A(Line.From), B(Line.To), P(Location);
    const FVector2D AB = B - A;
    const double Length2 = AB.SizeSquared();
    const double T = Length2 > SMALL_NUMBER ? FMath::Clamp(FVector2D::DotProduct(P - A, AB) / Length2, 0.0, 1.0) : 0.0;
    if (FVector2D::Distance(P, A + AB * T) > RadiusCm + Line.RadiusCm)
    {
        return false;
    }
    // In plan it is in the way over the stretch of the line within reach of its footprint (|A - P + AB t| <= Reach,
    // solved for t); it blocks when the line passes between its lowest and highest point anywhere on that stretch, so a
    // sloped line that clears it at the nearest point but dips into it further along is caught.
    const double Reach = RadiusCm + Line.RadiusCm;
    double T0 = T, T1 = T;
    if (Length2 > SMALL_NUMBER)
    {
        const FVector2D AP = A - P;
        const double Half = FVector2D::DotProduct(AP, AB) / Length2;
        const double Root = FMath::Sqrt(FMath::Max(0.0, Half * Half - (AP.SizeSquared() - Reach * Reach) / Length2));
        T0 = FMath::Clamp(-Half - Root, 0.0, 1.0);
        T1 = FMath::Clamp(-Half + Root, 0.0, 1.0);
    }
    const double Z0 = FMath::Lerp(Line.From.Z, Line.To.Z, T0), Z1 = FMath::Lerp(Line.From.Z, Line.To.Z, T1);
    return FMath::Max(Z0, Z1) + Line.RadiusCm >= Location.Z + BottomCm && FMath::Min(Z0, Z1) - Line.RadiusCm <= Location.Z + TopCm;
}

double ClumpField(const FVector2D& At, double SizeCm, int32 Seed)
{
    const FVector2D Local = At / FMath::Max(SizeCm, 1.0);
    const int32 X0 = FMath::FloorToInt(Local.X), Y0 = FMath::FloorToInt(Local.Y);
    const auto Corner = [Seed](int32 X, int32 Y)
    {
        uint32 Hash = static_cast<uint32>(X) * 73856093u ^ static_cast<uint32>(Y) * 19349663u ^ static_cast<uint32>(Seed) * 83492791u;
        Hash ^= Hash >> 13;
        Hash *= 0x5bd1e995u;
        Hash ^= Hash >> 15;
        return (Hash & 0xFFFFFF) / static_cast<double>(0xFFFFFF);
    };
    const auto Smooth = [](double T) { return T * T * (3.0 - 2.0 * T); };
    const double FX = Smooth(Local.X - X0), FY = Smooth(Local.Y - Y0);
    return FMath::Lerp(FMath::Lerp(Corner(X0, Y0), Corner(X0 + 1, Y0), FX), FMath::Lerp(Corner(X0, Y0 + 1), Corner(X0 + 1, Y0 + 1), FX), FY);
}

const TCHAR* FSpeciesResult::StoppedBy() const
{
    static const TCHAR* Names[] = {TEXT("clumping"), TEXT("ground"), TEXT("roads"), TEXT("sightlines"), TEXT("spacing")};
    if (Stop != EStop::Room)
    {
        return TEXT("");
    }
    int32 Most = 0;
    for (int32 Rule = 1; Rule < static_cast<int32>(ERule::Count); ++Rule)
    {
        Most = Rejected[Rule] > Rejected[Most] ? Rule : Most;
    }
    return Names[Most];
}

const TCHAR* StopName(EStop Stop)
{
    switch (Stop)
    {
    case EStop::Reached: return TEXT("reached");
    case EStop::Room: return TEXT("no_room");
    case EStop::NoGround: return TEXT("no_ground");
    default: return TEXT("budget");
    }
}
} // namespace McpBiome
