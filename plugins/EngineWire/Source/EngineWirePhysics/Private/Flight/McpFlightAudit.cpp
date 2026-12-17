// Copyright (c) 2025 EngineWire Contributors
//
// audit_flight's rules (McpFlightAudit.h): the trim by dual-number Newton, the modes of the exact Jacobian judged
// against MIL-F-8785C, and the gust proof (McpFlightProof.cpp).

#include "Flight/McpFlightAudit.h"

#include "Flight/McpFlightProof.h"
#include "McpPhysicsFindings.h"
#include "McpPhysicsLatent.h"

namespace McpFlight
{
namespace
{
using McpPhysicsFindings::Finding;
using McpPhysicsFindings::Round;

double Deg(double Radians) { return Round(FMath::RadiansToDegrees(Radians), 1e-3); }

TSharedPtr<FJsonObject> GustRow(const FGustProof& Proof, double GustCms)
{
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    static const TCHAR* const Verdicts[] = {TEXT("proved"), TEXT("violated"), TEXT("unproved")};
    Row->SetStringField(TEXT("verdict"), Verdicts[static_cast<int32>(Proof.Verdict)]);
    Row->SetNumberField(TEXT("gustCms"), GustCms);
    Row->SetNumberField(TEXT("flownWorstAlphaDeg"), Deg(FMath::Atan(Proof.SampledTan)));
    Row->SetNumberField(TEXT("flownAtSeconds"), Round(Proof.SampledAt, 1e-3));
    Row->SetNumberField(TEXT("patches"), Proof.Patches);
    Row->SetNumberField(TEXT("seconds"), Round(Proof.Seconds, 1e-2));
    if (Proof.Verdict == FGustProof::EVerdict::Proved)
    {
        Row->SetNumberField(TEXT("alphaHiDeg"), Round(Proof.AlphaHiDeg, 1e-3));
        Row->SetNumberField(TEXT("alphaLoDeg"), Round(Proof.AlphaLoDeg, 1e-3));
        Row->SetNumberField(TEXT("speedBandCms"), Round(Proof.SpeedBandCms));
        Row->SetNumberField(TEXT("level"), Proof.Level);
        Row->SetNumberField(TEXT("decayMargin"), Proof.Margin);
    }
    if (!Proof.Why.IsEmpty())
    {
        Row->SetStringField(TEXT("why"), Proof.Why);
    }
    return Row;
}

/** frame: the step bound and the mode that sets it; frame_rate when the game's frame reaches it, a note past half. */
void JudgeFrame(FJsonObject& Out, TArray<TSharedPtr<FJsonValue>>& Problems, TArray<TSharedPtr<FJsonValue>>& Notes, const FFrameBound& Bound, double FrameSeconds)
{
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    if (FMath::IsFinite(Bound.Seconds))
    {
        Row->SetNumberField(TEXT("stepBoundSeconds"), Round(Bound.Seconds, 1e-5));
        Row->SetStringField(TEXT("mode"), Bound.Mode);
    }
    if (FrameSeconds > 0.0)
    {
        Row->SetNumberField(TEXT("frameSeconds"), Round(FrameSeconds, 1e-5));
    }
    Out.SetObjectField(TEXT("frame"), Row);
    const bool bJudged = FrameSeconds > 0.0 && FMath::IsFinite(Bound.Seconds);
    Finding(Problems, TEXT("frame_rate"), bJudged && FrameSeconds >= Bound.Seconds ? 1 : 0,
            FString::Printf(TEXT("The director applies its forces once a frame, and at a %.4f s frame the %s mode diverges in the game though the model decays: the frame must stay below %.4f s, so run the game at a higher fixed frame rate or slow the mode down."),
                            FrameSeconds, *Bound.Mode, Bound.Seconds));
    Finding(Notes, TEXT("frame_rate"), bJudged && FrameSeconds < Bound.Seconds && 2.0 * FrameSeconds >= Bound.Seconds ? 1 : 0,
            FString::Printf(TEXT("At a %.4f s frame the %s mode stays stable in the game but overshoots where the model's decays smoothly: frames below %.4f s follow the model."), FrameSeconds,
                            *Bound.Mode, 0.5 * Bound.Seconds));
}
} // namespace

TSharedPtr<FJsonObject> AuditAircraft(const FAircraft& A, double Speed, const FAuditOptions& Options, FTrim& OutTrim)
{
    TArray<TSharedPtr<FJsonValue>> Problems, Notes;
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    const TSharedPtr<FJsonObject> Mass = MakeShared<FJsonObject>();
    Mass->SetNumberField(TEXT("massKg"), Round(A.Mass, 1e-3));
    Mass->SetArrayField(TEXT("inertiaKgCm2"), {MakeShared<FJsonValueNumber>(Round(A.Ix)), MakeShared<FJsonValueNumber>(Round(A.Iy)), MakeShared<FJsonValueNumber>(Round(A.Iz))});
    Mass->SetNumberField(TEXT("productOfInertiaRatio"), Round(Options.ProductRatio, 1e-4));
    Out->SetObjectField(TEXT("mass"), Mass);
    Finding(Problems, TEXT("principal_axes"), Options.ProductRatio > 0.02 ? 1 : 0,
            FString::Printf(TEXT("The body's products of inertia reach %.1f%% of its moments: the model has none, so align the mesh's principal axes with x forward and z up."), 100.0 * Options.ProductRatio));
    OutTrim = Trim(A, Speed);
    const TSharedPtr<FJsonObject> TrimRow = MakeShared<FJsonObject>();
    TrimRow->SetBoolField(TEXT("trimmed"), OutTrim.bTrimmed);
    TrimRow->SetNumberField(TEXT("speedCms"), Speed);
    TrimRow->SetNumberField(TEXT("alphaDeg"), Deg(OutTrim.Alpha));
    TrimRow->SetNumberField(TEXT("elevatorDeg"), Deg(OutTrim.Elevator));
    TrimRow->SetNumberField(TEXT("throttle"), Round(OutTrim.Throttle, 1e-4));
    Out->SetObjectField(TEXT("trim"), TrimRow);
    Out->SetStringField(TEXT("category"), FString::Chr(Options.Category));
    Finding(Problems, TEXT("trim"), OutTrim.bTrimmed ? 0 : 1, OutTrim.Why);
    bool bUnproved = false;
    if (OutTrim.bTrimmed)
    {
        const FModes Modes = ModesAt(A, OutTrim);
        const FQualities Q = Judge(Modes, LimitsFor(Options.Category));
        Out->SetArrayField(TEXT("modes"), Q.Rows);
        Finding(Problems, TEXT("flying_qualities"), Q.Failed.Num(), FString::Printf(TEXT("Modes outside MIL-F-8785C Level 1 for category %c (compile with tune to move the damping and weathercock derivatives)."), Options.Category),
                Q.Failed);
        JudgeFrame(*Out, Problems, Notes, FrameBound(Modes), Options.FrameSeconds);
        if (Options.GustCms > 0.0)
        {
            const McpPhysicsLatent::FDeadline Deadline(Options.ProofSeconds);
            FGustBox Box;
            Box.GustCms = Options.GustCms;
            Box.Deadline = &Deadline;
            const FGustProof Proof = ProveGust(A, OutTrim, Box);
            Out->SetObjectField(TEXT("gust"), GustRow(Proof, Options.GustCms));
            Finding(Problems, TEXT("gust"), Proof.Verdict == FGustProof::EVerdict::Violated ? 1 : 0,
                    FString::Printf(TEXT("A %.0f cm/s sharp-edged vertical gust takes the angle of attack to %.1f degrees at %.2f s, past the stall at %.1f."), Options.GustCms,
                                    FMath::RadiansToDegrees(FMath::Atan(Proof.SampledTan)), Proof.SampledAt, FMath::RadiansToDegrees(A.StallAlpha)));
            Finding(Notes, TEXT("gust"), Proof.Verdict == FGustProof::EVerdict::Unproved ? 1 : 0,
                    FString::Printf(TEXT("No flown gust stalled the aircraft, but the proof found no certificate: %s."), *Proof.Why));
            bUnproved = Proof.Verdict == FGustProof::EVerdict::Unproved;
        }
    }
    Out->SetStringField(TEXT("verdict"), Problems.Num() ? TEXT("problems") : bUnproved ? TEXT("unproved") : TEXT("ok"));
    Out->SetArrayField(TEXT("problems"), Problems);
    Out->SetArrayField(TEXT("notes"), Notes);
    return Out;
}
} // namespace McpFlight
