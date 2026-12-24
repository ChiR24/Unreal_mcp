// McpMotionTriggerTests.cpp — sample_motion's start trigger (startWhen) reads a name as a sample does: a plain property
// as its text, a gameplay attribute as its current value. The attribute half runs where the Gameplay Abilities plugin is
// on and its test set holds an attribute (Mana); nothing here links that plugin.

#include "Domains/ControlActor/Motion/McpMotionRun.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/ActorComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpMotionTriggerTest,
    "EngineWire.ControlActor.MotionTrigger",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMotionTriggerTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    AActor* Actor = World ? World->SpawnActor<AActor>() : nullptr;
    if (!TestNotNull(TEXT("an actor in the editor world"), Actor)) return false;
    auto When = [](const TCHAR* Name, double Wanted, bool bWaitForChange)
    {
        TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
        Out->SetStringField(TEXT("propertyName"), Name);
        Out->SetNumberField(TEXT("equals"), Wanted);
        Out->SetBoolField(TEXT("waitForChange"), bWaitForChange);
        return Out;
    };
    FString Shown, Refusal;
    FMcpMotionTrigger Trigger;
    TestTrue(TEXT("a plain property reads as its text"), McpMotionValueText(Actor, TEXT("bHidden"), Shown) && Shown.Equals(TEXT("false"), ESearchCase::IgnoreCase));
    TestFalse(TEXT("a name the actor does not hold is refused"), McpInitMotionTrigger(Actor, When(TEXT("NoSuchThing"), 1, false), World, Trigger, Refusal));
    TestTrue(TEXT("and the refusal says an attribute is a name too"), Refusal.Contains(TEXT("gameplay attribute")));

    // Which presses a pawn would move at (McpIgnoredInputsWarning): not a word typed or a prompt answered.
    const auto Press = [](const TCHAR* Key, double Hold)
    {
        FMcpMotionInput Input;
        Input.Key = Key;
        Input.Hold = Hold;
        return Input;
    };
    TestFalse(TEXT("letters and Enter, tapped, ask for no step"), McpAsksToMove({Press(TEXT("P"), 0.07), Press(TEXT("Enter"), 0.1)}));
    TestFalse(TEXT("nor does a function key held to press nothing"), McpAsksToMove({Press(TEXT("F12"), 1.05)}));
    TestTrue(TEXT("a key held down does"), McpAsksToMove({Press(TEXT("Enter"), 0.1), Press(TEXT("D"), 7.1)}) && McpAsksToMove({Press(TEXT("F"), 1.0)}));
    TestTrue(TEXT("and the jump key, however short"), McpAsksToMove({Press(TEXT("SpaceBar"), 0.05)}));

    // An ability system that holds the engine's own test set, made by class path: Mana is a gameplay attribute there.
    UClass* SystemClass = FindObject<UClass>(nullptr, TEXT("/Script/GameplayAbilities.AbilitySystemComponent"));
    UClass* SetClass = FindObject<UClass>(nullptr, TEXT("/Script/GameplayAbilities.AbilitySystemTestAttributeSet"));
    const FStructProperty* Mana = SetClass ? FindFProperty<FStructProperty>(SetClass, TEXT("Mana")) : nullptr;
    const FFloatProperty* ManaNow = Mana ? FindFProperty<FFloatProperty>(Mana->Struct, TEXT("CurrentValue")) : nullptr;
    const FArrayProperty* Spawned = SystemClass ? FindFProperty<FArrayProperty>(SystemClass, TEXT("SpawnedAttributes")) : nullptr;
    const FObjectPropertyBase* Element = Spawned ? CastField<FObjectPropertyBase>(Spawned->Inner) : nullptr;
    if (ManaNow && Element)
    {
        UActorComponent* System = NewObject<UActorComponent>(Actor, SystemClass);
        UObject* Attributes = NewObject<UObject>(Actor, SetClass);
        FScriptArrayHelper Held(Spawned, Spawned->ContainerPtrToValuePtr<void>(System));
        Element->SetObjectPropertyValue(Held.GetRawPtr(Held.AddValue()), Attributes);
        auto SetMana = [ManaNow, Mana, Attributes](float Amount) { ManaNow->SetPropertyValue_InContainer(Mana->ContainerPtrToValuePtr<void>(Attributes), Amount); };
        SetMana(10.f);
        TestTrue(TEXT("an attribute reads as its current value"), McpMotionValueText(Actor, TEXT("Mana"), Shown) && FCString::Atod(*Shown) == 10.0);
        TestTrue(TEXT("and by its set's name with its own"), McpMotionValueText(Actor, TEXT("AbilitySystemTestAttributeSet.Mana"), Shown) && FCString::Atod(*Shown) == 10.0);
        TestTrue(TEXT("a trigger takes an attribute"), McpInitMotionTrigger(Actor, When(TEXT("Mana"), 42, true), World, Trigger, Refusal));
        TestFalse(TEXT("it waits while the attribute is another value"), McpMotionTriggerFired(Trigger));
        SetMana(42.f);
        TestTrue(TEXT("it fires when the attribute becomes the value"), McpMotionTriggerFired(Trigger));
        TestFalse(TEXT("and only then"), McpMotionTriggerFired(Trigger));
    }
    else
    {
        AddInfo(TEXT("Gameplay Abilities is off, or its test set holds no attribute on this engine: the attribute half did not run."));
    }
    World->DestroyActor(Actor);
    return true;
}
#endif
