// Copyright (c) 2025 EngineWire Contributors
//
// compile_vehicle's tyres (McpVehicleFit.h).

#include "Vehicle/McpVehicleFit.h"

#include "Curves/CurveFloat.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Misc/Crc.h"
#include "UObject/UnrealType.h"

namespace McpVehicle
{
namespace
{
/** One axle's tyre from its spec: samples to fit (from any coefficients given), or the coefficients themselves. */
bool ReadTyreSpec(const TSharedPtr<FJsonObject>& Spec, FPacejka& Out, const TSharedPtr<FJsonObject>& Row, FString& Why)
{
    Out = FPacejka();
    Out.B = GetJsonNumberField(Spec, TEXT("B"), Out.B), Out.C = GetJsonNumberField(Spec, TEXT("C"), Out.C);
    Out.D = GetJsonNumberField(Spec, TEXT("D"), Out.D), Out.E = GetJsonNumberField(Spec, TEXT("E"), Out.E);
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (Spec->TryGetArrayField(TEXT("samples"), Rows))
    {
        TArray<FVector2D> Samples;
        for (const TSharedPtr<FJsonValue>& Each : *Rows)
        {
            const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
            if (!Each->TryGetArray(Pair) || Pair->Num() != 2)
            {
                Why = TEXT("each tyre sample is [slip angle in degrees, Fy / Fz]");
                return false;
            }
            Samples.Add(FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber()));
        }
        const FTyreFit Fit = FitMagicFormula(Samples, Out);
        if (!Fit.bOk)
        {
            Why = Fit.Why;
            return false;
        }
        Out = Fit.Tyre;
        Row->SetNumberField(TEXT("fitRms"), McpFindings::Round(Fit.Rms, 1e-5));
        Row->SetNumberField(TEXT("fitIterations"), Fit.Iterations);
        Row->SetNumberField(TEXT("samples"), Samples.Num());
    }
    if (Out.B <= 0.0 || Out.C <= 0.0 || Out.D <= 0.0 || Out.E > 1.0)
    {
        Why = FString::Printf(TEXT("a Magic Formula needs B, C and D above 0 and E at most 1 (B %g, C %g, D %g, E %g)"), Out.B, Out.C, Out.D, Out.E);
        return false;
    }
    Row->SetNumberField(TEXT("B"), McpFindings::Round(Out.B, 1e-5));
    Row->SetNumberField(TEXT("C"), McpFindings::Round(Out.C, 1e-5));
    Row->SetNumberField(TEXT("D"), McpFindings::Round(Out.D, 1e-5));
    Row->SetNumberField(TEXT("E"), McpFindings::Round(Out.E, 1e-5));
    // B C D: Fy / Fz per radian at no slip
    Row->SetNumberField(TEXT("corneringStiffnessPerDeg"), McpFindings::Round(Out.B * Out.C * Out.D * UE_DOUBLE_PI / 180.0, 1e-5));
    return true;
}
} // namespace

void PutTyre(FWheel& W, const FPacejka& Tyre, double MaxDeg)
{
    W.bTyre = true, W.Tyre = Tyre, W.TyreMaxDeg = MaxDeg;
    W.TyreLoad = W.Resting + (W.Static - W.Resting) * W.LoadRatio;
    W.Graph.X = ChaosSamplePoints(MaxDeg);
    W.Graph.Y = TyreGraph(Tyre, W.TyreLoad, W.Graph.X, 1.0);
    W.Friction = Tyre.D;
}

bool ApplyTyres(const TSharedPtr<FJsonObject>& Payload, FCar& Car, TSharedPtr<FJsonObject>& OutReport, FString& Why)
{
    const TSharedPtr<FJsonObject>* Both = nullptr;
    const TSharedPtr<FJsonObject>* Axles[2] = {nullptr, nullptr};
    Payload->TryGetObjectField(TEXT("tyre"), Both);
    Payload->TryGetObjectField(TEXT("frontTyre"), Axles[0]);
    Payload->TryGetObjectField(TEXT("rearTyre"), Axles[1]);
    if (!Both && !Axles[0] && !Axles[1])
    {
        return true;
    }
    const double MaxDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("graphMaxDeg"), 30.0), 5.0, 90.0);
    OutReport = MakeShared<FJsonObject>();
    OutReport->SetNumberField(TEXT("graphMaxDeg"), MaxDeg);
    OutReport->SetNumberField(TEXT("graphPoints"), ChaosSamplePoints(MaxDeg).Num());
    for (int32 Axle = 0; Axle < 2; ++Axle)
    {
        const TSharedPtr<FJsonObject>* Spec = Axles[Axle] ? Axles[Axle] : Both;
        if (!Spec)
        {
            continue;
        }
        FPacejka Tyre;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        if (!ReadTyreSpec(*Spec, Tyre, Row, Why))
        {
            Why = FString::Printf(TEXT("%s tyre: %s"), Axle == 0 ? TEXT("front") : TEXT("rear"), *Why);
            return false;
        }
        OutReport->SetObjectField(Axle == 0 ? TEXT("front") : TEXT("rear"), Row);
        for (FWheel& W : Car.Model.Wheels)
        {
            if (W.Axle == Axle)
            {
                PutTyre(W, Tyre, MaxDeg);
            }
        }
    }
    return true;
}

namespace
{
/** The LateralSlipGraph field of a wheel class's defaults; null when the class has none of the curve type. */
const FStructProperty* SlipGraphField(const UObject& Defaults)
{
    const FStructProperty* Field = CastField<FStructProperty>(Defaults.GetClass()->FindPropertyByName(TEXT("LateralSlipGraph")));
    return Field && Field->Struct == FRuntimeFloatCurve::StaticStruct() ? Field : nullptr;
}

/** Graph's keys as a wheel holds them: one at each sample point, force / 10000, linear between. */
void SlipGraphKeys(const FGraph& Graph, FRichCurve& Keys)
{
    Keys.Reset();
    for (int32 K = 0; K < Graph.Y.Num(); ++K)
    {
        const FKeyHandle Key = Keys.AddKey(static_cast<float>(Graph.X[K]), static_cast<float>(Graph.Y[K] / 10000.0));
        Keys.SetKeyInterpMode(Key, RCIM_Linear);
    }
}
} // namespace

void WriteGraph(UObject& Defaults, const FGraph& Graph)
{
    if (const FStructProperty* Field = SlipGraphField(Defaults))
    {
        FRuntimeFloatCurve& Curve = *Field->ContainerPtrToValuePtr<FRuntimeFloatCurve>(&Defaults);
        Curve.ExternalCurve = nullptr;
        SlipGraphKeys(Graph, Curve.EditorCurveData);
    }
}

bool HoldsGraph(const UObject& Defaults, const FGraph& Graph)
{
    const FStructProperty* Field = SlipGraphField(Defaults);
    if (!Field)
    {
        return true; // WriteGraph writes nothing there either
    }
    const FRuntimeFloatCurve& Curve = *Field->ContainerPtrToValuePtr<FRuntimeFloatCurve>(&Defaults);
    FRichCurve Keys;
    SlipGraphKeys(Graph, Keys);
    return !Curve.ExternalCurve && Curve.EditorCurveData.Keys == Keys.Keys;
}

void KeepSameGraph(const UObject& Defaults, FGraph& Graph)
{
    const FStructProperty* Field = SlipGraphField(Defaults);
    const FRichCurve* Held = Field ? &Field->ContainerPtrToValuePtr<FRuntimeFloatCurve>(&Defaults)->EditorCurveData : nullptr;
    if (!Held || Graph.IsEmpty() || Held->Keys.Num() != Graph.Y.Num())
    {
        return;
    }
    double Peak = 0.0;
    for (const double Y : Graph.Y)
    {
        Peak = FMath::Max(Peak, FMath::Abs(Y));
    }
    FGraph Keys;
    for (int32 K = 0; K < Graph.Y.Num(); ++K)
    {
        Keys.X.Add(Held->Keys[K].Time);
        Keys.Y.Add(Held->Keys[K].Value * 10000.0);
        if (FMath::Abs(Keys.X[K] - Graph.X[K]) > 1e-5 * Graph.X.Last() || FMath::Abs(Keys.Y[K] - Graph.Y[K]) > 1e-5 * Peak)
        {
            return;
        }
    }
    Graph = MoveTemp(Keys);
}

FString GraphTag(const FGraph& Graph)
{
    TArray<float> Keys;
    for (int32 K = 0; K < Graph.Y.Num(); ++K)
    {
        Keys.Add(static_cast<float>(Graph.X[K]));
        Keys.Add(static_cast<float>(Graph.Y[K] / 10000.0));
    }
    return FString::Printf(TEXT("%08x"), FCrc::MemCrc32(Keys.GetData(), Keys.Num() * sizeof(float)));
}
} // namespace McpVehicle
