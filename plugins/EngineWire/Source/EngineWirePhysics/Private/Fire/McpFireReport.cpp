// Copyright (c) 2025 EngineWire Contributors
//
// The report of a fire proof (McpFire.h): the grid and its fuels (each model's no-wind, no-slope rate and reaction
// intensity at the box's centre weather), the weather box, the proof's own figures and, per watched cell, its proven
// arrival bounds beside the range the sampled weathers gave. Minutes and metres per minute.

#include "Fire/McpFire.h"

#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpFire
{
namespace
{
TSharedPtr<FJsonValue> ReportNumber(double V, double Step) { return MakeShared<FJsonValueNumber>(McpFindings::Round(V, Step)); }

TSharedPtr<FJsonValue> ReportPoint(const FGrid& G, int32 C)
{
    const FVector P = G.Centre(C);
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("x"), McpFindings::Round(P.X, 0.01));
    Out->SetNumberField(TEXT("y"), McpFindings::Round(P.Y, 0.01));
    Out->SetNumberField(TEXT("z"), McpFindings::Round(FMath::IsNaN(P.Z) ? 0.0 : P.Z, 0.01));
    return MakeShared<FJsonValueObject>(Out);
}

/** A bound for the report: rounded outward to a thousandth of a minute, so the printed range still holds. */
double Outward(double V, bool bUp) { return bUp ? FMath::CeilToDouble(V * 1000.0) / 1000.0 : FMath::FloorToDouble(V * 1000.0) / 1000.0; }
} // namespace

TSharedPtr<FJsonObject> Report(const FSpec& Spec, const FBounds& B)
{
    const FGrid& G = Spec.Grid;
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    // the grid and its fuels
    double Centre[AxisCount];
    for (int32 A = 0; A < AxisCount; ++A)
    {
        Centre[A] = 0.5 * (Spec.Box.Lo[A] + Spec.Box.Hi[A]);
    }
    const TWeather<double> Mid = PointWeather(Centre);
    TArray<int32> Count;
    Count.Init(0, G.Beds.Num());
    int32 Burnable = 0, Reached = 0, MaybeReached = 0;
    for (int32 C = 0; C < G.Num(); ++C)
    {
        Count[FMath::Max(0, G.Fuel[C])] += G.Fuel[C] >= 0 && G.Beds.Num() > 0 ? 1 : 0;
        Burnable += G.Fuel[C] >= 0 ? 1 : 0;
        Reached += B.Hi[C] < Never ? 1 : 0;
        MaybeReached += B.Lo[C] < Never ? 1 : 0;
    }
    TArray<TSharedPtr<FJsonValue>> Fuels;
    for (int32 F = 0; F < G.Beds.Num(); ++F)
    {
        const TFuelState<double> S = FuelState(G.Beds[F], Mid);
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("fuelModel"), G.Beds[F].Number);
        Row->SetStringField(TEXT("name"), G.Beds[F].Name);
        Row->SetNumberField(TEXT("cells"), Count[F]);
        Row->SetNumberField(TEXT("baseRateMMin"), McpFindings::Round(S.R0 * CmPerFt / 100.0, 1e-4));
        Row->SetNumberField(TEXT("reactionIntensityKWM2"), McpFindings::Round(S.IR * 0.1891462, 0.01));
        Fuels.Add(MakeShared<FJsonValueObject>(Row));
    }
    const TSharedPtr<FJsonObject> Grid = MakeShared<FJsonObject>();
    Grid->SetNumberField(TEXT("nx"), G.Nx), Grid->SetNumberField(TEXT("ny"), G.Ny), Grid->SetNumberField(TEXT("cellCm"), G.CellCm);
    Grid->SetNumberField(TEXT("cells"), G.Num()), Grid->SetNumberField(TEXT("burnable"), Burnable);
    Grid->SetArrayField(TEXT("fuels"), Fuels);
    Out->SetObjectField(TEXT("grid"), Grid);
    if (Spec.Unmapped.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& Name : Spec.Unmapped)
        {
            Names.Add(MakeShared<FJsonValueString>(Name));
        }
        Out->SetArrayField(TEXT("defaultFuelOn"), Names);
    }
    if (Spec.Hidden > 0)
    {
        Out->SetNumberField(TEXT("actorsOutsidePaths"), Spec.Hidden); // passed through by the ground traces, never named
    }
    const TSharedPtr<FJsonObject> Weather = MakeShared<FJsonObject>();
    for (int32 A = 0; A < AxisCount; ++A)
    {
        const double Scale = A <= AxisWoody ? 100.0 : 1.0;
        Weather->SetArrayField(AxisName(A), {ReportNumber(Spec.Box.Lo[A] * Scale, 1e-4), ReportNumber(Spec.Box.Hi[A] * Scale, 1e-4)});
    }
    Out->SetObjectField(TEXT("weather"), Weather);
    TArray<TSharedPtr<FJsonValue>> Ignitions;
    for (const int32 C : G.Ignitions)
    {
        Ignitions.Add(ReportPoint(G, C));
    }
    Out->SetArrayField(TEXT("ignitions"), Ignitions);
    // per watched cell
    bool bAllBounded = true;
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const int32 C : Spec.Watch)
    {
        const TSharedPtr<FJsonObject> Row = ReportPoint(G, C)->AsObject();
        const bool bBounded = B.Hi[C] < Never;
        bAllBounded &= bBounded;
        Row->SetNumberField(TEXT("fuelModel"), G.Beds[G.Fuel[C]].Number);
        Row->SetBoolField(TEXT("bounded"), bBounded);
        Row->SetNumberField(TEXT("loMinutes"), B.Lo[C] < Never ? Outward(B.Lo[C], false) : -1.0);
        Row->SetNumberField(TEXT("hiMinutes"), bBounded ? Outward(B.Hi[C], true) : -1.0);
        Row->SetNumberField(TEXT("seenLoMinutes"), B.SeenLo[C] < Never ? McpFindings::Round(B.SeenLo[C], 1e-3) : -1.0);
        Row->SetNumberField(TEXT("seenHiMinutes"), B.SeenHi[C] < Never ? McpFindings::Round(B.SeenHi[C], 1e-3) : -1.0);
        // how much of the proven range the samples reached: 1 is a tight proof (a range under a millionth of the bound is only rounding)
        const double Width = B.Hi[C] - B.Lo[C];
        Row->SetNumberField(TEXT("tightness"), bBounded && Width > 1e-6 * FMath::Max(1.0, B.Hi[C]) ? McpFindings::Round((B.SeenHi[C] - B.SeenLo[C]) / Width, 1e-3) : bBounded ? 1.0 : 0.0);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetArrayField(TEXT("watch"), Rows);
    const TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    Proof->SetNumberField(TEXT("boxes"), B.Boxes);
    Proof->SetNumberField(TEXT("samples"), B.Samples);
    Proof->SetNumberField(TEXT("samplesOutside"), B.Outside);
    Proof->SetNumberField(TEXT("worstRelativeWidth"), FMath::IsFinite(B.WorstWidth) ? McpFindings::Round(B.WorstWidth, 1e-4) : -1.0);
    Proof->SetNumberField(TEXT("reachedCells"), Reached);
    Proof->SetNumberField(TEXT("mayBeReachedCells"), MaybeReached);
    Proof->SetStringField(TEXT("stoppedBy"), B.StoppedBy);
    Proof->SetNumberField(TEXT("budgetMs"), Spec.BudgetMs);
    Proof->SetNumberField(TEXT("ms"), FMath::RoundToDouble(B.Seconds * 1000.0));
    Out->SetObjectField(TEXT("proof"), Proof);
    // a sample outside the proof is a fault of this action; a watched cell some weather in the box never reaches is
    // unbounded, which is an answer
    Out->SetStringField(TEXT("verdict"), B.Outside > 0 ? TEXT("fault") : bAllBounded ? TEXT("proven") : TEXT("unbounded"));
    return Out;
}
} // namespace McpFire
