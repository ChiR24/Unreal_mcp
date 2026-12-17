// Copyright (c) 2025 EngineWire Contributors
//
// The report of a soil (McpSoil.h): the soil box, the heightfield, and per body its load, its proven sinkage interval
// beside the range the sampled soils gave, and whether the game's per-frame force settles it, and how soon. A value
// with no meaning for the body (Bekker's closed form from n = 3 on, a settling time past the longest hold) is left out,
// never written as a number JSON cannot hold.

#include "Soil/McpSoil.h"

#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpSoil
{
namespace
{
TArray<TSharedPtr<FJsonValue>> SoilPair(double A, double B, double Step)
{
    return {MakeShared<FJsonValueNumber>(McpFindings::Round(A, Step)), MakeShared<FJsonValueNumber>(McpFindings::Round(B, Step))};
}
} // namespace

TSharedPtr<FJsonObject> Report(const FSpec& Spec, const TArray<FSinkage>& Sink)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    const TSharedPtr<FJsonObject> Soil = MakeShared<FJsonObject>();
    Soil->SetStringField(TEXT("name"), Spec.Soil.Name);
    Soil->SetArrayField(TEXT("kc"), SoilPair(Spec.Soil.Kc.Lo, Spec.Soil.Kc.Hi, 1e-4));
    Soil->SetArrayField(TEXT("kphi"), SoilPair(Spec.Soil.Kphi.Lo, Spec.Soil.Kphi.Hi, 1e-4));
    Soil->SetArrayField(TEXT("n"), SoilPair(Spec.Soil.N.Lo, Spec.Soil.N.Hi, 1e-5));
    Out->SetObjectField(TEXT("soil"), Soil);
    const TSharedPtr<FJsonObject> Grid = MakeShared<FJsonObject>();
    Grid->SetNumberField(TEXT("nx"), Spec.Nx), Grid->SetNumberField(TEXT("ny"), Spec.Ny), Grid->SetNumberField(TEXT("cellCm"), Spec.CellCm);
    Grid->SetNumberField(TEXT("topCm"), McpFindings::Round(Spec.Top, 0.01)), Grid->SetNumberField(TEXT("depthCm"), Spec.DepthCm);
    Out->SetObjectField(TEXT("heightfield"), Grid);
    TArray<TSharedPtr<FJsonValue>> Rows;
    bool bFault = false, bUnbounded = false, bSettles = true;
    for (int32 K = 0; K < Spec.Bodies.Num() && K < Sink.Num(); ++K)
    {
        const FBody& B = Spec.Bodies[K];
        const FSinkage& S = Sink[K];
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), B.Name);
        Row->SetStringField(TEXT("shape"), B.Shape == EShape::Plate ? TEXT("plate") : TEXT("wheel"));
        Row->SetNumberField(TEXT("massKg"), McpFindings::Round(B.MassKg, 1e-3));
        if (B.Shape == EShape::Plate)
        {
            Row->SetArrayField(TEXT("footprintCm"), SoilPair(2.0 * B.Half.X, 2.0 * B.Half.Y, 0.01));
        }
        else
        {
            Row->SetNumberField(TEXT("radiusCm"), McpFindings::Round(B.RadiusCm, 0.01)), Row->SetNumberField(TEXT("widthCm"), McpFindings::Round(B.WidthCm, 0.01));
            if (S.BekkerRollingCm >= 0.0)
            {
                Row->SetNumberField(TEXT("bekkerRollingCm"), McpFindings::Round(S.BekkerRollingCm, 1e-3));
            }
        }
        Row->SetNumberField(TEXT("pressureKPa"), McpFindings::Round(S.PressureKPa, 1e-4));
        Row->SetBoolField(TEXT("bounded"), S.bBounded);
        if (!S.Why.IsEmpty())
        {
            Row->SetStringField(TEXT("why"), S.Why);
        }
        Row->SetArrayField(TEXT("sinkageCm"), SoilPair(FMath::FloorToDouble(S.Z.Lo * 1e4) / 1e4, FMath::CeilToDouble(S.Z.Hi * 1e4) / 1e4, 1e-4));
        Row->SetArrayField(TEXT("seenCm"), SoilPair(S.SeenLo, S.SeenHi, 1e-4));
        Row->SetNumberField(TEXT("deepestCm"), McpFindings::Round(S.DeepestCm, 1e-3));
        Row->SetNumberField(TEXT("nominalCm"), McpFindings::Round(S.Nominal, 1e-4));
        Row->SetNumberField(TEXT("settleRateRadS"), McpFindings::Round(S.Omega, 1e-3));
        if (S.SettleSeconds >= 0.0)
        {
            Row->SetNumberField(TEXT("settleSeconds"), McpFindings::Round(S.SettleSeconds, 1e-3));
        }
        const bool bSettlesHere = !Rings(S) && S.SettleSeconds >= 0.0;
        Row->SetBoolField(TEXT("settlesInGame"), bSettlesHere);
        Row->SetNumberField(TEXT("samplesOutside"), S.Outside);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        bFault |= S.Outside > 0, bUnbounded |= !S.bBounded, bSettles &= bSettlesHere;
    }
    Out->SetArrayField(TEXT("bodies"), Rows);
    Out->SetStringField(TEXT("verdict"), bFault ? TEXT("fault") : bUnbounded ? TEXT("unbounded") : TEXT("proven"));
    Out->SetBoolField(TEXT("settlesInGame"), bSettles);
    return Out;
}
} // namespace McpSoil
