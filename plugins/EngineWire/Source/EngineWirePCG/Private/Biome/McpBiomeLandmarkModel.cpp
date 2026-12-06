// Copyright (c) 2025 EngineWire Contributors
//
// The landmarks' rules as checks on a spot (McpBiomeLandmarks.h): what one landmark needs of the ground under it and of
// the roads, points and sightlines round it, what two need of each other, and the walk to each over the ground grid.

#include "Biome/McpBiomeLandmarkGrid.h"
#include "Biome/McpBiomeLandmarks.h"

namespace McpBiome
{
namespace
{
// Whether the line from Eye to Top stays over the ground (its footprint's own ground excepted).
bool OverGround(const FGround& Ground, const FVector& Eye, const FVector& Top, double Radius)
{
    const double Length = FVector2D::Distance(FVector2D(Eye), FVector2D(Top));
    const int32 Steps = FMath::Clamp(FMath::CeilToInt(Length / (0.5 * Ground.Cell)), 1, 4000);
    for (int32 Step = 1; Step < Steps; ++Step)
    {
        const FVector At = FMath::Lerp(Eye, Top, double(Step) / Steps);
        double Z = 0.0;
        FVector Normal;
        if (FVector2D::Distance(FVector2D(At), FVector2D(Top)) > Radius && Ground.Sample(FVector2D(At), Z, Normal) && Z >= At.Z)
        {
            return false;
        }
    }
    return true;
}
} // namespace

double DistanceTo(const FLandmarkPlan& Plan, const FTarget& To, const FVector2D& At, const TArray<FVector2D>& Placed)
{
    switch (To.Kind)
    {
    case FTarget::EKind::Road:
    {
        double Best = TNumericLimits<double>::Max();
        for (const FRoad& Road : Plan.Roads)
        {
            Best = FMath::Min(Best, DistanceToPolyline2D(At, Road.Points));
        }
        return Best;
    }
    case FTarget::EKind::Landmark:
        return Placed.IsValidIndex(To.Index) ? FVector2D::Distance(At, Placed[To.Index]) : TNumericLimits<double>::Max();
    default:
        return FVector2D::Distance(At, FVector2D(To.Point));
    }
}

bool LandmarkFits(const FLandmarkPlan& Plan, int32 L, const FVector2D& At, double& OutZ, double& OutSlope, const TCHAR** OutWhy)
{
    const FLandmark& Mark = Plan.Landmarks[L];
    const auto Fail = [OutWhy](const TCHAR* Why) { if (OutWhy) { *OutWhy = Why; } return false; };
    OutSlope = 0.0;
    bool bGround = true;
    if (!LandmarkGrid::ForFootprint(Plan.Ground, At, Mark.RadiusCm, [&](int32 Index) { bGround &= Plan.Ground.Valid[Index] != 0; OutSlope = FMath::Max(OutSlope, SlopeDeg(Plan.Ground.Normal[Index])); return bGround; }))
    {
        return Fail(bGround ? TEXT("bounds") : TEXT("ground"));
    }
    FVector Normal;
    if (!Plan.Ground.Sample(At, OutZ, Normal))
    {
        return Fail(TEXT("ground"));
    }
    if (OutSlope > Mark.SlopeMaxDeg)
    {
        return Fail(TEXT("slope"));
    }
    if (OutZ < Mark.HeightCm.X || OutZ > Mark.HeightCm.Y)
    {
        return Fail(TEXT("height"));
    }
    for (const FRoad& Road : Plan.Roads)
    {
        if (DistanceToPolyline2D(At, Road.Points) < Road.ClearanceCm + Mark.RadiusCm)
        {
            return Fail(TEXT("road"));
        }
    }
    const FVector Base(At, OutZ);
    for (const FSightline& Line : Plan.Sightlines)
    {
        if (BlocksSightline(Line, Base, Mark.RadiusCm, 0.0, Mark.TopCm))
        {
            return Fail(TEXT("sightline"));
        }
    }
    for (const FVector& Eye : Mark.SeenFrom)
    {
        if (!OverGround(Plan.Ground, Eye, Base + FVector(0, 0, Mark.TopCm), Mark.RadiusCm))
        {
            return Fail(TEXT("seen"));
        }
    }
    for (const FRelation& Rel : Mark.Relations)
    {
        const double Distance = Rel.To.Kind == FTarget::EKind::Landmark ? 0.0 : DistanceTo(Plan, Rel.To, At, TArray<FVector2D>());
        if (Rel.To.Kind != FTarget::EKind::Landmark && (Distance < Rel.MinCm || Distance > Rel.MaxCm))
        {
            return Fail(TEXT("relation"));
        }
    }
    return true;
}

bool PairHolds(const FLandmarkPlan& Plan, int32 A, const FVector2D& AtA, int32 B, const FVector2D& AtB)
{
    const double Distance = FVector2D::Distance(AtA, AtB);
    if (Distance < Plan.Landmarks[A].RadiusCm + Plan.Landmarks[B].RadiusCm + Plan.GapCm)
    {
        return false;
    }
    for (int32 Side = 0; Side < 2; ++Side)
    {
        const int32 From = Side ? B : A, To = Side ? A : B;
        for (const FRelation& Rel : Plan.Landmarks[From].Relations)
        {
            if (Rel.To.Kind == FTarget::EKind::Landmark && Rel.To.Index == To && (Distance < Rel.MinCm || Distance > Rel.MaxCm))
            {
                return false;
            }
        }
        // Neither stands in a view the other must be seen in: an eye's line to its top past the other's whole height.
        double FromZ = 0.0, ToZ = 0.0;
        FVector Normal;
        const FVector2D& AtFrom = Side ? AtB : AtA;
        const FVector2D& AtTo = Side ? AtA : AtB;
        if (Plan.Landmarks[To].SeenFrom.Num() > 0 && Plan.Ground.Sample(AtFrom, FromZ, Normal) && Plan.Ground.Sample(AtTo, ToZ, Normal))
        {
            for (const FVector& Eye : Plan.Landmarks[To].SeenFrom)
            {
                FSightline View;
                View.From = Eye;
                View.To = FVector(AtTo, ToZ + Plan.Landmarks[To].TopCm);
                View.RadiusCm = 25.0;
                if (BlocksSightline(View, FVector(AtFrom, FromZ), Plan.Landmarks[From].RadiusCm, 0.0, Plan.Landmarks[From].TopCm))
                {
                    return false;
                }
            }
        }
    }
    return true;
}

double FacingYaw(const FLandmarkPlan& Plan, int32 L, const TArray<FVector2D>& Placed)
{
    const FLandmark& Mark = Plan.Landmarks[L];
    if (!Mark.bFaces)
    {
        return 0.0;
    }
    FVector2D Toward = FVector2D(Mark.Faces.Point);
    if (Mark.Faces.Kind == FTarget::EKind::Landmark && Placed.IsValidIndex(Mark.Faces.Index))
    {
        Toward = Placed[Mark.Faces.Index];
    }
    else if (Mark.Faces.Kind == FTarget::EKind::Road)
    {
        double Best = TNumericLimits<double>::Max();
        for (const FRoad& Road : Plan.Roads)
        {
            for (int32 I = 0; I + 1 < Road.Points.Num(); ++I)
            {
                const FVector2D A(Road.Points[I]), B(Road.Points[I + 1]);
                const FVector2D Near = FMath::ClosestPointOnSegment2D(Placed[L], A, B);
                if (FVector2D::Distance(Near, Placed[L]) < Best)
                {
                    Best = FVector2D::Distance(Near, Placed[L]);
                    Toward = Near;
                }
            }
        }
    }
    const FVector2D D = Toward - Placed[L];
    return D.IsNearlyZero() ? 0.0 : FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
}
} // namespace McpBiome
