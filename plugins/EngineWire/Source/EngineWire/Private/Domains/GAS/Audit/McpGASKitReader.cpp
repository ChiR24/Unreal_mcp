// Copyright (c) 2025 EngineWire Contributors

#include "Domains/GAS/Audit/McpGASKitReader.h"

#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "AttributeSet.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "GameplayEffect.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Knot.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UObjectIterator.h"

namespace McpGASKitReader
{
namespace
{
TArray<FString> TagsOf(const UGameplayAbility& Ability, const TCHAR* Field)
{
    TArray<FString> Out;
    const FStructProperty* Property = FindFProperty<FStructProperty>(UGameplayAbility::StaticClass(), Field);
    const FGameplayTagContainer* Tags = Property && Property->Struct == FGameplayTagContainer::StaticStruct()
        ? Property->ContainerPtrToValuePtr<FGameplayTagContainer>(&Ability) : nullptr;
    for (const FGameplayTag& Tag : Tags ? *Tags : FGameplayTagContainer())
    {
        Out.Add(Tag.ToString());
    }
    return Out;
}

// Whether Modifier adds its magnitude: Additive (AddBase), and AddFinal where the engine has it.
bool Additive(const FGameplayModifierInfo& Modifier)
{
#if MCP_HAS_GE_MOD_OP_ADD_FINAL
    return Modifier.ModifierOp == EGameplayModOp::Additive || Modifier.ModifierOp == EGameplayModOp::AddFinal;
#else
    return Modifier.ModifierOp == EGameplayModOp::Additive;
#endif
}

enum class EApply : uint8
{
    None,
    Owner,
    Target
};

// Whom a call applies its effect or spec to: the ability's owner (or the component's own actor), a target, or nobody,
// by the ability's and the ability system component's apply functions.
EApply Applies(const UK2Node_CallFunction& Call)
{
    const UFunction* Function = Call.GetTargetFunction();
    const UClass* Owner = Function ? Function->GetOwnerClass() : nullptr;
    if (!Owner || !(Owner->IsChildOf(UGameplayAbility::StaticClass()) || Owner->IsChildOf(UAbilitySystemComponent::StaticClass())))
    {
        return EApply::None;
    }
    const FName Name = Function->GetFName();
    if (Name == TEXT("BP_ApplyGameplayEffectToTarget") || Name == TEXT("K2_ApplyGameplayEffectSpecToTarget") || Name == TEXT("BP_ApplyGameplayEffectSpecToTarget"))
    {
        return EApply::Target;
    }
    const bool bOwner = Name == TEXT("BP_ApplyGameplayEffectToOwner") || Name == TEXT("K2_ApplyGameplayEffectSpecToOwner") ||
                        Name == TEXT("BP_ApplyGameplayEffectToSelf") || Name == TEXT("BP_ApplyGameplayEffectSpecToSelf");
    return bOwner ? EApply::Owner : EApply::None;
}

bool IsSpec(const UEdGraphPin& Pin)
{
    return Pin.Direction == EGPD_Output && Pin.PinType.ContainerType == EPinContainerType::None &&
           Pin.PinType.PinSubCategoryObject.Get() == FGameplayEffectSpecHandle::StaticStruct();
}

// The apply calls a spec handle leaving Out reaches, followed through reroutes and the calls that hand the spec on
// (AssignSetByCallerMagnitude and the like): Targets counts those applying it to a target. bLost when it leaves the
// wires (kept in a variable, passed to a call that does not hand it back), so where it lands is not known.
void Follow(const UEdGraphPin& Out, TSet<const UEdGraphNode*>& Seen, int32& Targets, bool& bLost)
{
    for (const UEdGraphPin* In : Out.LinkedTo)
    {
        const UEdGraphNode* Node = In ? In->GetOwningNode() : nullptr;
        if (!Node || Seen.Contains(Node))
        {
            continue;
        }
        Seen.Add(Node);
        const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
        const EApply Apply = Call ? Applies(*Call) : EApply::None;
        if (Apply != EApply::None)
        {
            Targets += Apply == EApply::Target ? 1 : 0;
            continue;
        }
        const UEdGraphPin* const* Next = Call || Cast<UK2Node_Knot>(Node) ? Node->Pins.FindByPredicate([](const UEdGraphPin* Pin) { return Pin && IsSpec(*Pin); }) : nullptr;
        if (Next)
        {
            Follow(**Next, Seen, Targets, bLost);
        }
        else
        {
            bLost = true;
        }
    }
}

// What one application of Effect takes from a target's health, and whether every part of it is static.
double DamageOf(const UGameplayEffect& Effect, const FOptions& Options, bool& bOutKnown)
{
    double Once = 0.0;
    for (const FGameplayModifierInfo& Modifier : Effect.Modifiers)
    {
        const FString Attribute = Modifier.Attribute.GetName();
        const bool bHealth = Attribute.Equals(Options.Health, ESearchCase::IgnoreCase);
        if (!bHealth && !Attribute.Equals(Options.Damage, ESearchCase::IgnoreCase))
        {
            continue;
        }
        float Magnitude = 0.f;
        if (!Additive(Modifier) || !Modifier.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Magnitude))
        {
            bOutKnown = false;
            continue;
        }
        Once += bHealth ? FMath::Max(-Magnitude, 0.f) : FMath::Max(Magnitude, 0.f);
    }
    bOutKnown &= Effect.Executions.Num() == 0; // an execution calculation's output is not static
    if (Effect.DurationPolicy == EGameplayEffectDurationType::Instant)
    {
        return Once;
    }
    const float Period = Effect.Period.GetValueAtLevel(1.f);
    if (Period <= 0.f)
    {
        return 0.0; // a lasting modifier changes the current value only while it lasts: no damage dealt
    }
    float Duration = 0.f;
    if (Effect.DurationPolicy != EGameplayEffectDurationType::HasDuration || !Effect.DurationMagnitude.GetStaticMagnitudeIfPossible(1.f, Duration))
    {
        bOutKnown = false; // ticks until removed, or for a duration that is not static
        return 0.0;
    }
    return Once * (FMath::FloorToDouble(Duration / Period) + (Effect.bExecutePeriodicEffectOnApplication ? 1.0 : 0.0));
}
} // namespace

void ReadAttributes(McpGASKit::FProblem& Problem)
{
    // A default is taken from the set most likely the game's own: a project Blueprint set (/Game) over a C++ one, and
    // any set over a test or mock set a plugin ships (the engine's AbilitySystemTestAttributeSet holds a Health too).
    TMap<FString, int32> PoolRank;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        const FString ClassName = Class->GetName();
        if (!Class->IsChildOf(UAttributeSet::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists) ||
            ClassName.StartsWith(TEXT("SKEL_")) || ClassName.StartsWith(TEXT("REINST_")) || ClassName.StartsWith(TEXT("TRASHCLASS_")))
        {
            continue;
        }
        const bool bTest = ClassName.Contains(TEXT("Test")) || ClassName.Contains(TEXT("Mock"));
        const int32 Rank = bTest ? 0 : Class->GetOutermost()->GetName().StartsWith(TEXT("/Game/")) ? 2 : 1;
        const UObject* Defaults = Class->GetDefaultObject();
        for (TFieldIterator<FStructProperty> Field(Class); Field; ++Field)
        {
            if (Field->Struct && Field->Struct->IsChildOf(FGameplayAttributeData::StaticStruct()))
            {
                const FString Name = Field->GetName();
                Problem.Attributes.AddUnique(Name);
                if (!Problem.Pool.Contains(Name) || PoolRank.FindRef(Name) < Rank)
                {
                    Problem.Pool.Add(Name, Field->ContainerPtrToValuePtr<FGameplayAttributeData>(Defaults)->GetBaseValue());
                    PoolRank.Add(Name, Rank);
                }
            }
        }
    }
}

TArray<FString> GrantedTags(const UGameplayEffect& Effect)
{
    FGameplayTagContainer Tags;
#if MCP_HAS_GE_GRANTED_TAGS
    // Older effects are upgraded into their tag component on load, so the granted tags hold what they authored too.
    Tags.AppendTags(Effect.GetGrantedTags());
#else
    Tags.AppendTags(Effect.InheritableOwnedTagsContainer.CombinedTags);
#endif
    TArray<FString> Out;
    for (const FGameplayTag& Tag : Tags)
    {
        Out.Add(Tag.ToString());
    }
    return Out;
}

McpGASKit::FAbility ReadAbility(const UGameplayAbility& Ability, const FOptions& Options)
{
    McpGASKit::FAbility Out;
    Out.Name = Ability.GetClass()->GetName();
    Out.Name.RemoveFromEnd(TEXT("_C"));
    Out.Required = TagsOf(Ability, TEXT("ActivationRequiredTags"));
    Out.Blocked = TagsOf(Ability, TEXT("ActivationBlockedTags"));
    Out.Owned = TagsOf(Ability, TEXT("ActivationOwnedTags"));
    if (const UGameplayEffect* Cost = Ability.GetCostGameplayEffect())
    {
        for (const FGameplayModifierInfo& Modifier : Cost->Modifiers)
        {
            float Magnitude = 0.f;
            const bool bKnown = Additive(Modifier) && Modifier.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Magnitude);
            Out.Costs.Add({Modifier.Attribute.GetName(), bKnown ? -double(Magnitude) : 0.0, bKnown});
        }
    }
    if (const UGameplayEffect* Cooldown = Ability.GetCooldownGameplayEffect())
    {
        const EGameplayEffectDurationType Policy = Cooldown->DurationPolicy;
        Out.CooldownPolicy = Policy == EGameplayEffectDurationType::Instant ? TEXT("instant") : Policy == EGameplayEffectDurationType::Infinite ? TEXT("infinite") : TEXT("duration");
        float Duration = 0.f;
        Out.bCooldownKnown = Cooldown->DurationMagnitude.GetStaticMagnitudeIfPossible(1.f, Duration);
        Out.Cooldown = Duration;
        const FGameplayTagContainer* Tags = Ability.GetCooldownTags();
        Out.bCooldownTags = (Tags && !Tags->IsEmpty()) || GrantedTags(*Cooldown).Num() > 0;
    }
    // The effects its graphs apply to a target, as literal classes on the nodes: applied there directly, or made into a
    // spec that the wires carry to a target's apply call. One applied to its owner deals no damage.
    TArray<UK2Node_CallFunction*> Calls;
    if (const UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(Ability.GetClass()))
    {
        FBlueprintEditorUtils::GetAllNodesOfClass(Blueprint, Calls);
    }
    for (const UK2Node_CallFunction* Call : Calls)
    {
        const UEdGraphPin* Pin = Call->FindPin(TEXT("GameplayEffectClass"));
        const UClass* EffectClass = Pin ? Cast<UClass>(Pin->DefaultObject) : nullptr;
        if (Pin && !EffectClass && Pin->LinkedTo.Num() > 0)
        {
            Out.bDamageKnown = false; // the class comes from a variable
        }
        if (!EffectClass || !EffectClass->IsChildOf(UGameplayEffect::StaticClass()))
        {
            continue;
        }
        const EApply Apply = Applies(*Call);
        int32 Targets = Apply == EApply::Target ? 1 : 0;
        bool bLost = false;
        TSet<const UEdGraphNode*> Seen;
        for (const UEdGraphPin* Spec : Call->Pins)
        {
            if (Apply == EApply::None && Spec && IsSpec(*Spec))
            {
                Follow(*Spec, Seen, Targets, bLost);
            }
        }
        Out.bDamageKnown &= !bLost;
        Out.Damage += Targets > 0 ? Targets * DamageOf(*EffectClass->GetDefaultObject<UGameplayEffect>(), Options, Out.bDamageKnown) : 0.0;
    }
    return Out;
}
} // namespace McpGASKitReader
