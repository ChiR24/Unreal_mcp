// Copyright (c) 2025 EngineWire Contributors

#include "Domains/GAS/Audit/McpGASKit.h"

#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/Solvers/Linear/McpSimplex.h"

namespace McpGASKit
{
bool Matches(const FString& Owned, const FString& Wanted)
{
    return Owned.Equals(Wanted, ESearchCase::IgnoreCase) ||
           (Owned.Len() > Wanted.Len() && Owned.StartsWith(Wanted + TEXT("."), ESearchCase::IgnoreCase));
}

bool IsDefect(const FString& Kind)
{
    return Kind != TEXT("outlier") && Kind != TEXT("damage_unknown") && Kind != TEXT("cooldown_unknown");
}

namespace
{
// The kit as facts for rule set gas (Resources/Rules/gas.dl).
McpDatalog::FFactSet FactsOf(const FProblem& Problem)
{
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    const auto N = [](int64 V) { return FValue::Number(V); };
    const auto S = [](const FString& V) { return FValue::Symbol(V); };
    const auto F = [](double V) { return FValue::Float(V); };
    for (int32 A = 0; A < Problem.Abilities.Num(); ++A)
    {
        const FAbility& Ability = Problem.Abilities[A];
        Facts.Add(TEXT("ability"), {N(A)});
        for (int32 K = 0; K < Ability.Required.Num(); ++K)
        {
            Facts.Add(TEXT("required_at"), {N(A), N(K), S(Ability.Required[K])});
        }
        for (int32 K = 0; K < Ability.Blocked.Num(); ++K)
        {
            Facts.Add(TEXT("blocked_at"), {N(A), N(K), S(Ability.Blocked[K])});
        }
        for (const FString& Tag : Ability.Owned)
        {
            Facts.Add(TEXT("owned"), {N(A), S(Tag)});
        }
        for (int32 K = 0; K < Ability.Costs.Num(); ++K)
        {
            const FCost& Cost = Ability.Costs[K];
            Facts.Add(TEXT("cost_at"), {N(A), N(K), S(Cost.Attribute), F(Cost.Amount), N(Cost.bKnown)});
        }
        Facts.Add(TEXT("cooldown"), {N(A), S(Ability.CooldownPolicy), F(Ability.Cooldown), N(Ability.bCooldownKnown), N(Ability.bCooldownTags)});
        Facts.Add(TEXT("damage"), {N(A), F(Ability.Damage), N(Ability.bDamageKnown)});
        Facts.Add(TEXT("cast_time"), {N(A), F(Ability.CastTime)});
    }
    for (const FString& Tag : Problem.Granted)
    {
        Facts.Add(TEXT("granted"), {S(Tag)});
    }
    for (const FString& Name : Problem.Attributes)
    {
        Facts.Add(TEXT("attribute"), {S(Name)});
    }
    Facts.Add(TEXT("setting"), {S(TEXT("fight_seconds")), F(Problem.FightSeconds)});
    Facts.Add(TEXT("setting"), {S(TEXT("global_cooldown")), F(Problem.GlobalCooldown)});
    Facts.Add(TEXT("setting"), {S(TEXT("outlier_factor")), F(Problem.OutlierFactor)});
    return Facts;
}

// The detail of an issue the rules found, from the ability and the tag or cost it is about.
FString Detail(const FProblem& Problem, int32 Index, const FString& Kind, int32 K, int32 J)
{
    const FAbility& Ability = Problem.Abilities[Index];
    if (Kind == TEXT("never_activatable"))
    {
        return FString::Printf(TEXT("requires %s, which its blocked tag %s matches"), *Ability.Required[K], *Ability.Blocked[J]);
    }
    if (Kind == TEXT("required_never_granted"))
    {
        return FString::Printf(TEXT("requires %s, which no effect or ability grants"), *Ability.Required[K]);
    }
    if (Kind == TEXT("cost_unknown_attribute"))
    {
        return FString::Printf(TEXT("its cost changes %s, which no attribute set defines"), *Ability.Costs[K].Attribute);
    }
    if (Kind == TEXT("cost_gains"))
    {
        return FString::Printf(TEXT("its cost adds %g %s instead of taking it"), -Ability.Costs[K].Amount, *Ability.Costs[K].Attribute);
    }
    if (Kind == TEXT("cooldown_instant"))
    {
        return TEXT("its cooldown effect is instant, so it never stays on to block anything");
    }
    if (Kind == TEXT("cooldown_infinite"))
    {
        return TEXT("its cooldown effect lasts forever: after one use it never activates again unless something removes it");
    }
    if (Kind == TEXT("cooldown_no_tags"))
    {
        return TEXT("its cooldown effect grants no tag, and a cooldown blocks only through the tags it grants");
    }
    if (Kind == TEXT("cooldown_unknown"))
    {
        return TEXT("its cooldown's duration is not a static value; the rotation takes no cooldown for it");
    }
    return TEXT("some damage it applies is not a static value (set by caller, attribute based or calculated)");
}

// The seconds between activations its cooldown enforces; 0: none (no cooldown, instant, or one with no tag to block).
// The rotation's cooldown rows; the rule set computes the same for the outliers.
double Period(const FProblem& Problem, const FAbility& Ability)
{
    if (!Ability.bCooldownTags)
    {
        return 0.0;
    }
    if (Ability.CooldownPolicy == TEXT("infinite"))
    {
        return FMath::Max(Problem.FightSeconds, 1e-3); // once a fight
    }
    return Ability.CooldownPolicy == TEXT("duration") && Ability.bCooldownKnown ? FMath::Max(Ability.Cooldown, 0.0) : 0.0;
}
} // namespace

FResult Audit(const FProblem& Problem)
{
    using McpDatalog::FValue;
    FResult Result;
    const int32 Num = Problem.Abilities.Num();
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("gas"), FactsOf(Problem), Rules, Result.Error))
    {
        return Result;
    }
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("issue")))
    {
        const int32 Index = int32(Row[0].Int);
        Result.Issues.Add({Row[5].Text, Index, Detail(Problem, Index, Row[5].Text, int32(Row[2].Int), int32(Row[4].Int))});
    }

    // Variables: activations per second of each usable ability.
    TArray<int32> Vars;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("usable")))
    {
        Vars.Add(int32(Row[0].Int));
    }
    Result.Rate.Init(0.0, Num);
    if (Vars.Num() == 0)
    {
        return Result;
    }
    McpSimplex::FProgram Program;
    TArray<FString> RowNames;
    auto AddRow = [&](double Bound, const FString& Name)
    {
        Program.Bounds.Add(FMath::Max(Bound, 0.0));
        Program.Rows.AddDefaulted_GetRef().Init(0.0, Vars.Num());
        return RowNames.Add(Name); // by index: adding rows moves the ones before
    };
    const int32 Time = AddRow(1.0, TEXT("cast time"));
    TMap<FString, int32> Resources;
    for (int32 Var = 0; Var < Vars.Num(); ++Var)
    {
        const FAbility& Ability = Problem.Abilities[Vars[Var]];
        Program.Objective.Add(Ability.Damage);
        Program.Rows[Time][Var] = FMath::Max(Ability.CastTime > 0.0 ? Ability.CastTime : Problem.GlobalCooldown, 1e-3);
        if (Period(Problem, Ability) > 0.0)
        {
            const int32 Cooldown = AddRow(1.0 / Period(Problem, Ability), FString::Printf(TEXT("%s's cooldown"), *Ability.Name));
            Program.Rows[Cooldown][Var] = 1.0;
        }
        for (const FCost& Cost : Ability.Costs)
        {
            if (!Cost.bKnown || Cost.Amount <= 0.0)
            {
                continue;
            }
            if (!Resources.Contains(Cost.Attribute))
            {
                const double* Regen = Problem.Regen.Find(Cost.Attribute);
                const double* Pool = Problem.Pool.Find(Cost.Attribute);
                const double Budget = (Regen ? *Regen : 0.0) + (Pool && Problem.FightSeconds > 0.0 ? *Pool / Problem.FightSeconds : 0.0);
                Resources.Add(Cost.Attribute, AddRow(Budget, Cost.Attribute));
            }
            Program.Rows[Resources[Cost.Attribute]][Var] += Cost.Amount;
        }
    }
    const McpSimplex::FSolution Solution = McpSimplex::Maximize(Program);
    if (Solution.Status != McpSimplex::EStatus::Optimal)
    {
        return Result;
    }
    Result.bRotation = true;
    Result.Dps = Solution.Value;
    for (int32 Var = 0; Var < Vars.Num(); ++Var)
    {
        Result.Rate[Vars[Var]] = Solution.X[Var];
    }
    for (int32 RowIndex = 0; RowIndex < Program.Rows.Num(); ++RowIndex)
    {
        double Used = 0.0;
        for (int32 Var = 0; Var < Vars.Num(); ++Var)
        {
            Used += Program.Rows[RowIndex][Var] * Solution.X[Var];
        }
        if (Used >= Program.Bounds[RowIndex] - 1e-9)
        {
            Result.Limits.Add(RowNames[RowIndex]);
        }
    }
    Result.TimeToKill = Problem.TargetHealth > 0.0 && Result.Dps > 0.0 ? Problem.TargetHealth / Result.Dps : 0.0;

    // Each ability alone, as fast as its cooldown and cast time allow, against the median of them: the rule set's
    // outliers, once it knows the rotation solved.
    Rules.Apply(TArray<McpDatalog::FFact>{McpDatalog::FFact{TEXT("rotation"), {}}}, TArray<McpDatalog::FFact>());
    const TArray<TArray<FValue>> Median = Rules.Rows(TEXT("median"));
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("outlier")))
    {
        const double Alone = Row[1].Real, Of = Median.Num() > 0 ? Median[0][0].Real : 0.0;
        // A kit whose median deals nothing has no ratio to give: the outlier is named by its own rate.
        Result.Issues.Add({TEXT("outlier"), int32(Row[0].Int), Of > 0.0 ? FString::Printf(TEXT("%.1f damage per second alone, %.1f times the kit's median"), Alone, Alone / Of)
                                                                         : FString::Printf(TEXT("%.1f damage per second alone, where the kit's median deals none"), Alone)});
    }
    return Result;
}
} // namespace McpGASKit
