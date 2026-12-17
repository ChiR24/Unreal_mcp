// Copyright (c) 2025 EngineWire Contributors
//
// Each flying-quality mode judged against MIL-F-8785C Level 1 (McpFlightProof.h): the short period's and the
// phugoid's damping, the Dutch roll's damping, damping times frequency and frequency, the roll mode's time constant,
// and the spiral's time to double when it diverges.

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
    bool bBelow; // the value must stay at or below Edge
};

void AddRow(FQualities& Out, const FMode& Mode, std::initializer_list<FRule> Rules)
{
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("mode"), Mode.Name);
    Row->SetNumberField(TEXT("real"), McpPhysicsFindings::Round(Mode.Re, 1e-5));
    Row->SetNumberField(TEXT("imag"), McpPhysicsFindings::Round(Mode.Im, 1e-5));
    Row->SetNumberField(TEXT("damping"), McpPhysicsFindings::Round(Mode.Damping, 1e-4));
    Row->SetNumberField(TEXT("frequency"), McpPhysicsFindings::Round(Mode.Frequency, 1e-4));
    TArray<TSharedPtr<FJsonValue>> Checks;
    bool bMet = true;
    for (const FRule& Rule : Rules)
    {
        const bool bOk = Rule.bBelow ? Rule.Value <= Rule.Edge : Rule.Value >= Rule.Edge;
        const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>();
        Check->SetStringField(TEXT("measure"), Rule.Measure);
        if (FMath::IsFinite(Rule.Value))
        {
            Check->SetNumberField(TEXT("value"), McpPhysicsFindings::Round(Rule.Value, 1e-4)); // left out when unbounded
        }
        Check->SetNumberField(Rule.bBelow ? TEXT("max") : TEXT("min"), Rule.Edge);
        Check->SetBoolField(TEXT("met"), bOk);
        Checks.Add(MakeShared<FJsonValueObject>(Check));
        if (!bOk)
        {
            Out.Failed.Add(FString::Printf(TEXT("%s %s %.3g is %s the Level 1 %s of %.3g"), *Mode.Name, Rule.Measure, Rule.Value, Rule.bBelow ? TEXT("above") : TEXT("below"),
                                           Rule.bBelow ? TEXT("maximum") : TEXT("minimum"), Rule.Edge));
        }
        bMet = bMet && bOk;
    }
    Row->SetArrayField(TEXT("checks"), Checks);
    Row->SetBoolField(TEXT("met"), bMet);
    Out.Rows.Add(MakeShared<FJsonValueObject>(Row));
}
} // namespace

FQualities Judge(const FModes& Modes, const FLimits& L)
{
    FQualities Out;
    for (const FMode& Mode : Modes.Modes)
    {
        if (Mode.Name == TEXT("short_period"))
        {
            AddRow(Out, Mode, {{TEXT("damping"), Mode.Damping, L.ShortPeriodMin, false}, {TEXT("damping"), Mode.Damping, L.ShortPeriodMax, true}});
        }
        else if (Mode.Name == TEXT("phugoid"))
        {
            AddRow(Out, Mode, {{TEXT("damping"), Mode.Damping, L.PhugoidMin, false}});
        }
        else if (Mode.Name == TEXT("dutch_roll"))
        {
            AddRow(Out, Mode, {{TEXT("damping"), Mode.Damping, L.DutchRollMin, false}, {TEXT("damping_x_frequency"), Mode.Damping * Mode.Frequency, L.DutchRollZetaOmega, false},
                               {TEXT("frequency"), Mode.Frequency, L.DutchRollOmega, false}});
        }
        else if (Mode.Name == TEXT("roll"))
        {
            // a roll mode that does not decay has no time constant: it is judged as infinitely slow
            AddRow(Out, Mode, {{TEXT("time_constant"), Mode.Re < 0.0 ? -1.0 / Mode.Re : HUGE_VAL, L.RollTauMax, true}});
        }
        else if (Mode.Name == TEXT("spiral"))
        {
            // a convergent spiral always meets the rule; a divergent one must take long enough to double
            AddRow(Out, Mode, {{TEXT("time_to_double"), Mode.Re > 0.0 ? FMath::Loge(2.0) / Mode.Re : HUGE_VAL, L.SpiralDoubleMin, false}});
        }
        else
        {
            // a mode of another shape (two real longitudinal roots, a lateral oscillation): reported, and unstable is a problem
            AddRow(Out, Mode, {{TEXT("real_part"), Mode.Re, 0.0, true}});
        }
    }
    return Out;
}
} // namespace McpFlight
