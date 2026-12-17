// Copyright (c) 2025 EngineWire Contributors
//
// Each flying-quality mode judged against MIL-F-8785C Level 1 (McpFlightProof.h): the short period's and the
// phugoid's damping, the Dutch roll's damping, damping times frequency and frequency, the roll mode's time constant,
// the spiral's time to double when it diverges, and a coupled roll-spiral oscillation (3.3.1.4: not permitted in
// categories A and C, in B only with damping times frequency at least 0.5). A second-order mode split into two real
// roots is judged by its equivalent damping and frequency; one with a root at or past zero has neither and is unstable.
// Beside them, the frame step the director's once-a-frame forces stay stable at (FrameBound).

#include "Flight/McpFlightProof.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "McpPhysicsFindings.h"

namespace McpFlight
{
namespace
{
struct FRule
{
    const TCHAR* Measure;
    double Value;
    double Edge;
    bool bBelow;           // the value must stay at or below Edge
    const TCHAR* Refusal;  // a rule no value meets: why, in place of the comparison
};

FRule LevelRule(const TCHAR* Measure, double Value, double Edge, bool bBelow) { return {Measure, Value, Edge, bBelow, nullptr}; }

void AddRow(FQualities& Out, const FMode& Mode, const TArray<FRule>& Rules)
{
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("mode"), Mode.Name);
    Row->SetNumberField(TEXT("order"), Mode.bSecondOrder ? 2 : 1);
    Row->SetNumberField(TEXT("real"), McpPhysicsFindings::Round(Mode.Re, 1e-5));
    Row->SetNumberField(TEXT("imag"), McpPhysicsFindings::Round(Mode.Im, 1e-5));
    if (Mode.bSecondOrder)
    {
        Row->SetNumberField(TEXT("real2"), McpPhysicsFindings::Round(Mode.Re2, 1e-5));
    }
    if (!Mode.bSecondOrder || Mode.HasDamping())
    {
        Row->SetNumberField(TEXT("damping"), McpPhysicsFindings::Round(Mode.Damping, 1e-4));
        Row->SetNumberField(TEXT("frequency"), McpPhysicsFindings::Round(Mode.Frequency, 1e-4));
    }
    TArray<TSharedPtr<FJsonValue>> Checks;
    bool bMet = true;
    for (const FRule& Each : Rules)
    {
        const bool bOk = !Each.Refusal && (Each.bBelow ? Each.Value <= Each.Edge : Each.Value >= Each.Edge);
        const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>();
        Check->SetStringField(TEXT("measure"), Each.Measure);
        if (FMath::IsFinite(Each.Value))
        {
            Check->SetNumberField(TEXT("value"), McpPhysicsFindings::Round(Each.Value, 1e-4)); // left out when unbounded
        }
        if (Each.Refusal)
        {
            Check->SetStringField(TEXT("why"), Each.Refusal);
        }
        else
        {
            Check->SetNumberField(Each.bBelow ? TEXT("max") : TEXT("min"), Each.Edge);
        }
        Check->SetBoolField(TEXT("met"), bOk);
        Checks.Add(MakeShared<FJsonValueObject>(Check));
        if (!bOk)
        {
            Out.Failed.Add(Each.Refusal ? FString::Printf(TEXT("%s: %s"), *Mode.Name, Each.Refusal)
                                        : FString::Printf(TEXT("%s %s %.3g is %s the Level 1 %s of %.3g"), *Mode.Name, Each.Measure, Each.Value, Each.bBelow ? TEXT("above") : TEXT("below"),
                                                          Each.bBelow ? TEXT("maximum") : TEXT("minimum"), Each.Edge));
        }
        bMet = bMet && bOk;
    }
    Row->SetArrayField(TEXT("checks"), Checks);
    Row->SetBoolField(TEXT("met"), bMet);
    Out.Rows.Add(MakeShared<FJsonValueObject>(Row));
}

/** The rules of a second-order mode that has a damping and frequency (b > 0). */
TArray<FRule> DampedRules(const FMode& Mode, const FLimits& L)
{
    const double Zeta = Mode.Damping, Omega = Mode.Frequency;
    if (Mode.Name == TEXT("short_period"))
    {
        return {LevelRule(TEXT("damping"), Zeta, L.ShortPeriodMin, false), LevelRule(TEXT("damping"), Zeta, L.ShortPeriodMax, true)};
    }
    if (Mode.Name == TEXT("phugoid"))
    {
        return {LevelRule(TEXT("damping"), Zeta, L.PhugoidMin, false)};
    }
    if (Mode.Name == TEXT("dutch_roll"))
    {
        return {LevelRule(TEXT("damping"), Zeta, L.DutchRollMin, false), LevelRule(TEXT("damping_x_frequency"), Zeta * Omega, L.DutchRollZetaOmega, false), LevelRule(TEXT("frequency"), Omega, L.DutchRollOmega, false)};
    }
    if (L.RollSpiralZetaOmega > 0.0)
    {
        return {LevelRule(TEXT("damping_x_frequency"), Zeta * Omega, L.RollSpiralZetaOmega, false)};
    }
    return {FRule{TEXT("roll_spiral_coupling"), Zeta * Omega, 0.0, false, TEXT("a coupled roll-spiral oscillation is not permitted in this flight phase category (MIL-F-8785C 3.3.1.4)")}};
}
} // namespace

FQualities Judge(const FModes& Modes, const FLimits& L)
{
    FQualities Out;
    for (const FMode& Mode : Modes.Modes)
    {
        if (Mode.HasDamping())
        {
            AddRow(Out, Mode, DampedRules(Mode, L));
        }
        else if (Mode.Name == TEXT("roll"))
        {
            // a roll mode that does not decay has no time constant: it is judged as infinitely slow
            AddRow(Out, Mode, {LevelRule(TEXT("time_constant"), Mode.Re < 0.0 ? -1.0 / Mode.Re : HUGE_VAL, L.RollTauMax, true)});
        }
        else if (Mode.Name == TEXT("spiral"))
        {
            // a convergent spiral always meets the rule; a divergent one must take long enough to double
            AddRow(Out, Mode, {LevelRule(TEXT("time_to_double"), Mode.Re > 0.0 ? FMath::Loge(2.0) / Mode.Re : HUGE_VAL, L.SpiralDoubleMin, false)});
        }
        else
        {
            // the directional root, or a second-order mode with a root at or past zero: stable or not
            AddRow(Out, Mode, {LevelRule(TEXT("real_part"), Mode.Divergence(), 0.0, true)});
        }
    }
    return Out;
}

FFrameBound FrameBound(const FModes& Modes)
{
    FFrameBound Out;
    for (const FMode& Mode : Modes.Modes)
    {
        if (Mode.Divergence() >= 0.0)
        {
            continue; // unstable at any step: judged as a mode
        }
        // the forces held over a frame step the rates explicitly: a decaying root lambda stays stable for a step below
        // 2 / |lambda|, a damped oscillator (semi-implicit, as Chaos integrates it) below (2 / omega)(sqrt(1 + zeta^2) - zeta)
        const double Zeta = Mode.Damping, Omega = Mode.Frequency;
        const double Step = Mode.HasDamping() ? 2.0 / Omega * (FMath::Sqrt(1.0 + Zeta * Zeta) - Zeta) : 2.0 / FMath::Abs(Mode.Re);
        if (Step < Out.Seconds)
        {
            Out.Seconds = Step;
            Out.Mode = Mode.Name;
        }
    }
    return Out;
}
} // namespace McpFlight
