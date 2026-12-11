// Copyright (c) 2025 EngineWire Contributors
//
// The geometry of one cut (McpSeqAudit.h), on plain transforms; rule set sequence judges it.

#include "Domains/Sequence/Audit/McpSeqAudit.h"

#include "Foundation/Datalog/McpRuleSets.h"

namespace McpSeqAudit
{
namespace
{
// How large a subject at distance Distance looks through a lens of horizontal field Fov: inversely to the width seen.
double Size(double Distance, double Fov)
{
    return 1.0 / FMath::Max(Distance * FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(Fov, 1.0, 179.0)) * 0.5), 1e-6);
}

// The sign of the subject's motion across the frame: along the camera's right vector, 0 when too slow to read.
int32 ScreenDirection(const FTransform& Camera, const FVector& Velocity)
{
    const double Across = FVector::DotProduct(Velocity, Camera.GetRotation().GetRightVector());
    return FMath::Abs(Across) < MinDirectionSpeed ? 0 : (Across > 0.0 ? 1 : -1);
}
} // namespace

FCutJudgement MeasureCut(const FCutView& Cut, int32 I, McpDatalog::FFactSet& Facts)
{
    using McpDatalog::FValue;
    FCutJudgement Out;
    const FVector Before = Cut.From.GetLocation() - Cut.Main;
    const FVector After = Cut.To.GetLocation() - Cut.Main;
    Out.AngleDegrees = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Before.GetSafeNormal(), After.GetSafeNormal()), -1.0, 1.0)));
    Out.SizeRatio = Size(After.Size(), Cut.ToFov) / Size(Before.Size(), Cut.FromFov);
    double Sides = 0.0;
    if (Cut.Second.IsSet())
    {
        // Seen from above: which side of the line Main to Second each camera stands.
        const FVector Line = Cut.Second.GetValue() - Cut.Main;
        Sides = FVector::CrossProduct(Line, Before).Z * FVector::CrossProduct(Line, After).Z;
    }
    Facts.Add(TEXT("cut_view"), {FValue::Number(I), FValue::Float(Out.AngleDegrees), FValue::Float(Out.SizeRatio), FValue::Float(Sides),
                                 FValue::Bool(Cut.Second.IsSet()), FValue::Number(ScreenDirection(Cut.From, Cut.MainVelocity)),
                                 FValue::Number(ScreenDirection(Cut.To, Cut.MainVelocity))});
    return Out;
}

FCutJudgement JudgeCut(const FCutView& Cut, FString* OutError)
{
    McpDatalog::FFactSet Facts;
    FCutJudgement Out = MeasureCut(Cut, 0, Facts);
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("sequence"), Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    for (const TArray<McpDatalog::FValue>& Row : Rules.Rows(TEXT("continuity")))
    {
        Out.bJump |= Row[2].Text == TEXT("jump_cut");
        Out.bCrossed |= Row[2].Text == TEXT("line_crossed");
        Out.bDirectionFlipped |= Row[2].Text == TEXT("screen_direction_flip");
    }
    return Out;
}

TArray<FCutJudgement> JudgeCuts(const TArray<FCutView>& Cuts, FString* OutError)
{
    McpDatalog::FFactSet Facts;
    TArray<FCutJudgement> Out;
    Out.Reserve(Cuts.Num());
    for (int32 I = 0; I < Cuts.Num(); ++I)
    {
        Out.Add(MeasureCut(Cuts[I], I, Facts));
    }
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("sequence"), Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    for (const TArray<McpDatalog::FValue>& Row : Rules.Rows(TEXT("continuity")))
    {
        if (!Out.IsValidIndex(static_cast<int32>(Row[0].Int)))
        {
            continue;
        }
        FCutJudgement& Cut = Out[static_cast<int32>(Row[0].Int)];
        Cut.bJump |= Row[2].Text == TEXT("jump_cut");
        Cut.bCrossed |= Row[2].Text == TEXT("line_crossed");
        Cut.bDirectionFlipped |= Row[2].Text == TEXT("screen_direction_flip");
    }
    return Out;
}
} // namespace McpSeqAudit
