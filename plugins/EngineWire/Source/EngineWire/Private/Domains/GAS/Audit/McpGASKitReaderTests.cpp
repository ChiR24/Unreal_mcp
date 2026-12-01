// Copyright (c) 2025 EngineWire Contributors

#include "Domains/GAS/Audit/McpGASKitReader.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGASKitReaderTest, "EngineWire.GAS.KitReader",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpGASKitReaderTestDetail
{
UBlueprint* Compiled(UClass* Parent, const TCHAR* Name, UPackage* Package)
{
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(Parent, Package, Name, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (Blueprint)
    {
        McpSafeCompileBlueprint(Blueprint);
    }
    return Blueprint && Blueprint->GeneratedClass ? Blueprint : nullptr;
}

// A call to Owner's Function in Graph, with Effect as its literal effect class.
UK2Node_CallFunction* Call(UEdGraph& Graph, const UClass* Owner, const TCHAR* Function, UClass* Effect = nullptr)
{
    FGraphNodeCreator<UK2Node_CallFunction> Creator(Graph);
    UK2Node_CallFunction* Node = Creator.CreateNode();
    Node->SetFromFunction(Owner->FindFunctionByName(Function));
    Creator.Finalize();
    if (UEdGraphPin* Pin = Effect ? Node->FindPin(TEXT("GameplayEffectClass")) : nullptr)
    {
        Pin->DefaultObject = Effect;
    }
    return Node;
}

void Link(UK2Node_CallFunction* From, UK2Node_CallFunction* To, const TCHAR* Pin)
{
    From->GetReturnValuePin()->MakeLinkTo(To->FindPin(Pin));
}
} // namespace McpGASKitReaderTestDetail

// An instant effect taking 10 (added to the final value where the engine has that operation) is made into specs: one
// applied to the ability's owner, one handed through AssignSetByCallerMagnitude to a target, and the class applied to
// the owner directly. Only the target's 10 is damage, and it is known; a spec that then leaves the wires makes it not.
bool FMcpGASKitReaderTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGASKitReaderTestDetail;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGASKitReader_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* EffectBlueprint = Compiled(UGameplayEffect::StaticClass(), TEXT("GE_McpHit"), Package);
    UBlueprint* AbilityBlueprint = Compiled(UGameplayAbility::StaticClass(), TEXT("GA_McpHit"), Package);
    UEdGraph* Events = AbilityBlueprint && AbilityBlueprint->UbergraphPages.Num() > 0 ? AbilityBlueprint->UbergraphPages[0] : nullptr;
    FProperty* Life = FindFProperty<FProperty>(AActor::StaticClass(), TEXT("InitialLifeSpan"));
    if (!TestNotNull(TEXT("an effect Blueprint"), EffectBlueprint) || !TestNotNull(TEXT("an ability Blueprint with an event graph"), Events) ||
        !TestNotNull(TEXT("a numeric property to stand for health"), Life))
    {
        Package->MarkAsGarbage();
        return false;
    }
    UClass* Effect = EffectBlueprint->GeneratedClass;
    FGameplayModifierInfo Hit;
    Hit.Attribute = FGameplayAttribute(Life);
#if MCP_HAS_GE_MOD_OP_ADD_FINAL
    Hit.ModifierOp = EGameplayModOp::AddFinal;
#else
    Hit.ModifierOp = EGameplayModOp::Additive;
#endif
    Hit.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(-10.f));
    Effect->GetDefaultObject<UGameplayEffect>()->Modifiers.Add(Hit);

    const UClass* Ability = UGameplayAbility::StaticClass();
    Link(Call(*Events, Ability, TEXT("MakeOutgoingGameplayEffectSpec"), Effect), Call(*Events, Ability, TEXT("K2_ApplyGameplayEffectSpecToOwner")), TEXT("EffectSpecHandle"));
    UK2Node_CallFunction* Assign = Call(*Events, UAbilitySystemBlueprintLibrary::StaticClass(), TEXT("AssignSetByCallerMagnitude"));
    Link(Call(*Events, Ability, TEXT("MakeOutgoingGameplayEffectSpec"), Effect), Assign, TEXT("SpecHandle"));
    Link(Assign, Call(*Events, Ability, TEXT("K2_ApplyGameplayEffectSpecToTarget")), TEXT("EffectSpecHandle"));
    Call(*Events, Ability, TEXT("BP_ApplyGameplayEffectToOwner"), Effect);

    McpGASKitReader::FOptions Options;
    Options.Health = Life->GetName();
    const UGameplayAbility& Defaults = *AbilityBlueprint->GeneratedClass->GetDefaultObject<UGameplayAbility>();
    const McpGASKit::FAbility Read = McpGASKitReader::ReadAbility(Defaults, Options);
    TestEqual(TEXT("only the spec carried to a target deals damage"), Read.Damage, 10.0);
    TestTrue(TEXT("and it is known"), Read.bDamageKnown);

    Link(Call(*Events, Ability, TEXT("MakeOutgoingGameplayEffectSpec"), Effect),
         Call(*Events, UAbilitySystemBlueprintLibrary::StaticClass(), TEXT("GetEffectContext")), TEXT("SpecHandle"));
    TestFalse(TEXT("a spec that leaves the wires makes the damage unknown"), McpGASKitReader::ReadAbility(Defaults, Options).bDamageKnown);
    Package->MarkAsGarbage();
    return true;
}
#endif
