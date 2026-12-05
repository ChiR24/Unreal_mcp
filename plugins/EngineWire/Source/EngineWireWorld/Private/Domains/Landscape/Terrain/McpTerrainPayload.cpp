// Copyright (c) 2025 EngineWire Contributors
//
// compile_terrain's landforms and audit_terrain's rules read from a payload in world cm, and the audit's reply
// (McpTerrainRegion.h).

#include "Domains/Landscape/Terrain/McpTerrainRegion.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpTerrainCompiling
{
namespace
{
bool ReadXYZ(const TSharedPtr<FJsonObject>& Object, FVector& Out, bool& bOutZ)
{
    bOutZ = Object.IsValid() && Object->TryGetNumberField(TEXT("z"), Out.Z);
    return Object.IsValid() && Object->TryGetNumberField(TEXT("x"), Out.X) && Object->TryGetNumberField(TEXT("y"), Out.Y);
}

// Field [{location {x, y, z?}, radiusCm}] as bumps in cells; bNeedZ refuses one with no z.
bool ReadBumps(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, const FTerrainRegion& Region, bool bNeedZ, TArray<McpTerrainCompile::FBump>& Out, TArray<bool>& OutGiven,
               FString& OutError)
{
    const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
    if (!Payload->TryGetArrayField(Field, Entries))
    {
        return true;
    }
    for (int32 Index = 0; Index < Entries->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Entries)[Index]->AsObject();
        const TSharedPtr<FJsonObject>* Location = nullptr;
        FVector At(0.0, 0.0, Region.ToWorld(0.0, 0.0, 0.0).Z);
        bool bZ = false;
        double Radius = 0.0;
        if (!Entry.IsValid() || !Entry->TryGetObjectField(TEXT("location"), Location) || !ReadXYZ(*Location, At, bZ) || (bNeedZ && !bZ) ||
            !Entry->TryGetNumberField(TEXT("radiusCm"), Radius) || Radius <= 0.0)
        {
            OutError = FString::Printf(TEXT("%s[%d] needs location {x, y%s} and radiusCm above 0."), Field, Index, bNeedZ ? TEXT(", z") : TEXT(", z optional"));
            return false;
        }
        // A radius past the region's own span reaches no further cell: the cells it covers are counted, so it is capped.
        const double Most = (Region.W + Region.H) * FMath::Abs(Region.Scale.X);
        if (Radius > Most)
        {
            OutError = FString::Printf(TEXT("%s[%d] radiusCm %.0f is wider than the region it is in (at most %.0f cm here)."), Field, Index, Radius, Most);
            return false;
        }
        Out.Add({Region.ToCell(At), bZ ? Region.ToCm(At) : 0.0, Radius / FMath::Abs(Region.Scale.X)});
        OutGiven.Add(bZ);
    }
    return true;
}
} // namespace

bool ReadPads(const TSharedPtr<FJsonObject>& Payload, const FTerrainRegion& Region, const McpTerrainErosion::FGrid* Ground, TArray<McpTerrainCompile::FBump>& Out, TArray<bool>& OutGiven,
              FString& OutError)
{
    if (!ReadBumps(Payload, TEXT("pads"), Region, false, Out, OutGiven, OutError))
    {
        return false;
    }
    for (int32 Index = 0; Ground && Index < Out.Num(); ++Index)
    {
        const int32 X = FMath::Clamp(FMath::RoundToInt(Out[Index].At.X), 0, Ground->Width - 1), Y = FMath::Clamp(FMath::RoundToInt(Out[Index].At.Y), 0, Ground->Height - 1);
        Out[Index].HeightCm = OutGiven[Index] ? Out[Index].HeightCm : Ground->Heights[Y * Ground->Width + X];
    }
    return true;
}

bool ReadPeaks(const TSharedPtr<FJsonObject>& Payload, const FTerrainRegion& Region, TArray<McpTerrainCompile::FBump>& Out, FString& OutError)
{
    TArray<bool> Given;
    return ReadBumps(Payload, TEXT("peaks"), Region, true, Out, Given, OutError);
}

bool ReadLines(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, const FTerrainRegion& Region, bool bNeedZ, double DefaultWidthCm, TArray<McpTerrainCompile::FLine>& Out,
               FString& OutError)
{
    const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
    if (!Payload->TryGetArrayField(Field, Entries))
    {
        return true;
    }
    const double Cell = FMath::Abs(Region.Scale.X);
    for (int32 Index = 0; Index < Entries->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Entries)[Index]->AsObject();
        const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
        McpTerrainCompile::FLine Line;
        double Z = 0.0, Width = DefaultWidthCm;
        const bool bShaped = Entry.IsValid() && Entry->TryGetArrayField(TEXT("points"), Points) && Points->Num() >= 2 && (!bNeedZ || Entry->TryGetNumberField(TEXT("z"), Z));
        // Every cell measures its distance to every segment of every line: a line of thousands of points is refused.
        if (bShaped && Points->Num() > 1024)
        {
            OutError = FString::Printf(TEXT("%s[%d] has %d points; at most 1024 per line."), Field, Index, Points->Num());
            return false;
        }
        if (bShaped)
        {
            Entry->TryGetNumberField(TEXT("widthCm"), Width);
            Entry->TryGetNumberField(TEXT("maxGrade"), Line.MaxGrade);
        }
        for (int32 Point = 0; bShaped && Point < Points->Num(); ++Point)
        {
            FVector At(0.0, 0.0, Region.ToWorld(0.0, 0.0, 0.0).Z);
            bool bZ = false;
            if (!ReadXYZ((*Points)[Point]->AsObject(), At, bZ))
            {
                Line.Points.Reset();
                break;
            }
            Line.Points.Add(Region.ToCell(At));
            // A line's height is read where its first point is, so a level that slopes or turns still gets the z asked.
            Line.HeightCm = Point == 0 && bNeedZ ? Region.ToCm(FVector(At.X, At.Y, Z)) : Line.HeightCm;
        }
        if (Line.Points.Num() < 2 || Width <= 0.0 || Line.MaxGrade <= 0.0)
        {
            OutError = FString::Printf(TEXT("%s[%d] needs points (two or more {x, y})%s, widthCm above 0 and maxGrade above 0."), Field, Index, bNeedZ ? TEXT(" and z") : TEXT(""));
            return false;
        }
        Line.WidthCells = Width / Cell;
        Out.Add(Line);
    }
    return true;
}

FString Verdict(const McpTerrainCompile::FAudit& Audit, const McpTerrainCompile::FAuditSpec& Spec)
{
    const int32 Rules = Spec.Pads.Num() + Spec.Paths.Num() + Spec.Reach.Num() + (Spec.bRequireDrainage ? 1 : 0) + (Spec.bTiles ? 1 : 0);
    return Audit.Failed > 0 ? TEXT("fail") : (Audit.Inconclusive > 0 || Rules == 0 ? TEXT("inconclusive") : TEXT("pass"));
}

TSharedPtr<FJsonObject> AuditJson(const McpTerrainCompile::FAudit& Audit, const McpTerrainCompile::FAuditSpec& Spec, const FTerrainRegion& Region)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    const auto Checks = [&Region](const TArray<McpTerrainCompile::FCheck>& List, const TCHAR* Measure, double Scale, double Round, bool bHeight)
    {
        TArray<TSharedPtr<FJsonValue>> Rows;
        for (const McpTerrainCompile::FCheck& Check : List)
        {
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("status"), !Check.bInside ? TEXT("outside_region") : (Check.bPass ? TEXT("pass") : TEXT("fail")));
            if (Check.bInside)
            {
                Row->SetNumberField(Measure, McpRoundTo(Check.Measured * Scale, Round));
                const FVector Worst = Region.ToWorld(Check.Worst.X, Check.Worst.Y, Check.HeightCm);
                const TSharedPtr<FJsonObject> At = MakeShared<FJsonObject>();
                At->SetNumberField(TEXT("x"), McpRoundTo(Worst.X, 1.0));
                At->SetNumberField(TEXT("y"), McpRoundTo(Worst.Y, 1.0));
                Row->SetObjectField(TEXT("at"), At);
            }
            if (bHeight && Check.bInside)
            {
                Row->SetNumberField(TEXT("floorZ"), McpRoundTo(Region.ToWorld(Check.Worst.X, Check.Worst.Y, Check.HeightCm).Z, 10.0));
            }
            Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        return Rows;
    };
    TArray<TSharedPtr<FJsonValue>> Bins;
    for (int32 Count : Audit.SlopeBins)
    {
        Bins.Add(MakeShared<FJsonValueNumber>(Count));
    }
    Out->SetStringField(TEXT("verdict"), Verdict(Audit, Spec));
    Out->SetNumberField(TEXT("failed"), Audit.Failed);
    Out->SetNumberField(TEXT("inconclusive"), Audit.Inconclusive);
    Out->SetArrayField(TEXT("slopeHistogram"), Bins);
    Out->SetNumberField(TEXT("walkableShare"), McpRoundTo(Audit.WalkableShare, 1000.0));
    Out->SetNumberField(TEXT("maxSlopeDeg"), McpRoundTo(Audit.MaxSlopeDeg, 10.0));
    Out->SetBoolField(TEXT("drains"), Audit.Undrained == 0);
    Out->SetNumberField(TEXT("undrainedCells"), Audit.Undrained);
    Out->SetNumberField(TEXT("toleranceCm"), McpRoundTo(Spec.QuantumCm, 100.0));
    Out->SetArrayField(TEXT("pads"), Checks(Audit.Pads, TEXT("maxDeviationCm"), 1.0, 100.0, true));
    Out->SetArrayField(TEXT("paths"), Checks(Audit.Paths, TEXT("steepestGrade"), 1.0, 1000.0, false));
    Out->SetArrayField(TEXT("reach"), Checks(Audit.Reach, TEXT("walkedM"), FMath::Abs(Region.Scale.X) / 100.0, 10.0, false));
    if (Spec.bTiles)
    {
        const TSharedPtr<FJsonObject> Tiles = Checks({Audit.Tiles}, TEXT("maxDeviationCm"), 1.0, 100.0, false)[0]->AsObject();
        Tiles->SetNumberField(TEXT("mismatched"), Audit.TileJudgement.Mismatched);
        Tiles->SetNumberField(TEXT("corners"), Audit.TileJudgement.Corners);
        Tiles->SetNumberField(TEXT("toleranceCm"), McpRoundTo(Spec.TileToleranceCm, 100.0));
        Out->SetObjectField(TEXT("tiles"), Tiles);
    }
    return Out;
}
} // namespace McpTerrainCompiling
