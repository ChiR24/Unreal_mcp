// Copyright (c) 2025 EngineWire Contributors

#include "Domains/GAS/Audit/McpGASKit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGASKitTest, "EngineWire.GAS.Kit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpGASKit::FAbility Make(const TCHAR* Name, double Damage, double ManaCost, const TCHAR* Policy = TEXT(""), double Cooldown = 0.0, bool bTags = true)
{
    McpGASKit::FAbility Ability;
    Ability.Name = Name;
    Ability.Damage = Damage;
    if (ManaCost != 0.0)
    {
        Ability.Costs.Add({TEXT("Mana"), ManaCost, true});
    }
    Ability.CooldownPolicy = Policy;
    Ability.Cooldown = Cooldown;
    Ability.bCooldownTags = bTags;
    return Ability;
}

bool Has(const McpGASKit::FResult& Result, const TCHAR* Kind, int32 Ability)
{
    return Result.Issues.ContainsByPredicate([Kind, Ability](const McpGASKit::FIssue& Issue) { return Issue.Kind == Kind && Issue.Ability == Ability; });
}
} // namespace

// Known answers. Mana: a pool of 100 over a 60 s fight plus 5 a second, so 6.67 a second; a 1 s global cooldown.
// Fireball (100 damage, 20 mana), Strike (30, free) and Meteor (600, 50 mana, 30 s cooldown). The best rotation casts
// Meteor on cooldown (1/30 a second), spends the remaining 5 mana a second on Fireball (0.25 a second) and fills the
// rest of the time with Strike (0.7167): 20 + 25 + 21.5 = 66.5 damage a second, bound by cast time, mana and Meteor's
// cooldown, killing 1330 health in 20 s. Alone, Fireball's 100 a second is over 3 times the median (Strike's 30).
// Sneak requires Stance.Crouch and is blocked by Stance (which Stance.Crouch matches), and nothing grants it; Heal's
// cost adds mana; Blink's cooldown is instant, Shout's grants no tag; Rage costs an attribute no set defines.
bool FMcpGASKitTest::RunTest(const FString& Parameters)
{
    using namespace McpGASKit;
    (void)Parameters;
    FProblem Kit;
    Kit.Attributes = {TEXT("Health"), TEXT("Mana")};
    Kit.Regen.Add(TEXT("Mana"), 5.0);
    Kit.Pool.Add(TEXT("Mana"), 100.0);
    Kit.TargetHealth = 1330.0;
    Kit.Abilities = {Make(TEXT("Fireball"), 100, 20), Make(TEXT("Strike"), 30, 0), Make(TEXT("Meteor"), 600, 50, TEXT("duration"), 30)};
    FAbility Sneak = Make(TEXT("Sneak"), 0, 0);
    Sneak.Required = {TEXT("Stance.Crouch")};
    Sneak.Blocked = {TEXT("Stance")};
    FAbility Rage = Make(TEXT("Rage"), 0, 0);
    Rage.Costs.Add({TEXT("Rage"), 10, true});
    Kit.Abilities.Append({Sneak, Make(TEXT("Heal"), 0, -10), Make(TEXT("Blink"), 0, 0, TEXT("instant")),
                          Make(TEXT("Shout"), 0, 0, TEXT("duration"), 10, false), Rage});
    const FResult Result = Audit(Kit);
    TestTrue(TEXT("the best rotation deals 66.5 a second"), Result.bRotation && FMath::IsNearlyEqual(Result.Dps, 66.5, 1e-6));
    TestTrue(TEXT("Meteor on cooldown, Fireball 0.25, Strike the rest"), FMath::IsNearlyEqual(Result.Rate[2], 1.0 / 30.0, 1e-9) &&
             FMath::IsNearlyEqual(Result.Rate[0], 0.25, 1e-9) && FMath::IsNearlyEqual(Result.Rate[1], 1.0 - 0.25 - 1.0 / 30.0, 1e-9));
    TestTrue(TEXT("bound by cast time, mana and Meteor's cooldown"), Result.Limits.Num() == 3 && Result.Limits.Contains(TEXT("Mana")));
    TestTrue(TEXT("1330 health falls in 20 s"), FMath::IsNearlyEqual(Result.TimeToKill, 20.0, 1e-6));
    TestTrue(TEXT("Fireball is the outlier"), Has(Result, TEXT("outlier"), 0) && !Has(Result, TEXT("outlier"), 1) && !Has(Result, TEXT("outlier"), 2));
    TestTrue(TEXT("Sneak can never activate"), Has(Result, TEXT("never_activatable"), 3) && Has(Result, TEXT("required_never_granted"), 3));
    TestTrue(TEXT("Heal's cost gains mana"), Has(Result, TEXT("cost_gains"), 4));
    TestTrue(TEXT("Blink's cooldown is instant, Shout's has no tag"), Has(Result, TEXT("cooldown_instant"), 5) && Has(Result, TEXT("cooldown_no_tags"), 6));
    TestTrue(TEXT("Rage costs an undefined attribute"), Has(Result, TEXT("cost_unknown_attribute"), 7) && Result.Issues.Num() == 7);

    Kit.Granted = {TEXT("Stance.Crouch.Low")};
    TestFalse(TEXT("a granted child tag satisfies the requirement"), Has(Audit(Kit), TEXT("required_never_granted"), 3));
    TestTrue(TEXT("tags match down the hierarchy only"), Matches(TEXT("A.B"), TEXT("A")) && !Matches(TEXT("A"), TEXT("A.B")) && !Matches(TEXT("AB"), TEXT("A")));
    return true;
}
#endif
