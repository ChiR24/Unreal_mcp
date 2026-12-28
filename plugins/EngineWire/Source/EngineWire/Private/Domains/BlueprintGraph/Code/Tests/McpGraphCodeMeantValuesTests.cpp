#include "Domains/BlueprintGraph/Code/Tests/McpGraphCodeTestKit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "Components/AudioComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/PlayerController.h"
#include "K2Node_CallFunction.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeMeantValuesTest, "EngineWire.BlueprintGraph.Code.MeantValues",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Values told as one thinks of them: a vector another operator made beside a number, an object by its bare name where the functions of
// two classes share one id on the menu (the sound was given the synthesizer's FadeOut), nothing as null, a hit's bInitialOverlap by the
// name its node shows, and the Blueprint's inherited variable by the class it comes from.
bool FMcpGraphCodeMeantValuesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using McpGraphCodeTestKit::WriteInto;
    UPackage* const Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeMeantValues_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* const Blueprint = FKismetEditorUtilities::CreateBlueprint(APlayerController::StaticClass(), Package, TEXT("PC_MeantValues"), BPTYPE_Normal,
                                                                          UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* const Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("a player controller Blueprint with an event graph"), Events))
    {
        return false;
    }
    const auto AddVariable = [Blueprint](const TCHAR* Name, const FName Category, const FName Sub, UObject* Of)
    {
        FEdGraphPinType Type;
        Type.PinCategory = Category;
        Type.PinSubCategory = Sub;
        Type.PinSubCategoryObject = Of;
        FBlueprintEditorUtils::AddMemberVariable(Blueprint, Name, Type);
    };
    AddVariable(TEXT("Speed"), UEdGraphSchema_K2::PC_Struct, NAME_None, TBaseStructure<FVector>::Get());
    AddVariable(TEXT("Loud"), UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Double, nullptr);
    AddVariable(TEXT("Voice"), UEdGraphSchema_K2::PC_Object, NAME_None, UAudioComponent::StaticClass());
    AddVariable(TEXT("Seat"), UEdGraphSchema_K2::PC_Object, NAME_None, AActor::StaticClass());
    McpSafeCompileBlueprint(Blueprint);
    FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);

    TArray<FString> Taken;
    const FString Written = WriteInto(Blueprint, Events,
        TEXT("(event Custom|Values\n"
             "  (Variables|Default|SetSpeed (* (* Speed (Math|Vector|MakeVector 1 1 0)) (Math|Trig|Sin(Radians) Loud)))\n"
             "  (Variables|Default|SetSpeed (* 2 Speed Loud))\n"
             "  (Class|AudioComponent|FadeOut Voice 0.35 0)\n"
             "  (Class|PlayerController|SetShowMouseCursor self true)\n"
             "  (Variables|Default|SetSeat null)\n"
             "  (if (!= Seat null)\n    (Development|PrintString \"held\"))\n"
             "  (bind hit there (Collision|LineTraceByChannel \"0,0,0\" \"0,0,100\" \"TraceTypeQuery1\"))\n"
             "  (if (.InitialOverlap (Collision|BreakHitResult hit))\n    (Development|PrintString \"inside\")))"), Taken);
    TestEqual(TEXT("all of it is written"), Written, FString());
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);

    TMap<FName, int32> Calls;
    bool bSound = false, bNothing = false, bCursor = false, bInside = false;
    for (const UEdGraphNode* Node : Events->Nodes)
    {
        const UK2Node_CallFunction* const Call = Cast<UK2Node_CallFunction>(Node);
        const UFunction* const Function = Call ? Call->GetTargetFunction() : nullptr;
        if (Function)
        {
            ++Calls.FindOrAdd(Function->GetFName());
            bSound |= Function->GetFName() == TEXT("FadeOut") && Function->GetOwnerClass() == UAudioComponent::StaticClass();
            const UEdGraphPin* const Compared = Function->GetFName() == TEXT("NotEqual_ObjectObject") ? Call->FindPin(TEXT("B")) : nullptr;
            bNothing |= Compared && !Compared->DefaultObject && Compared->LinkedTo.Num() == 0;
        }
        const UK2Node_VariableSet* const Set = Cast<UK2Node_VariableSet>(Node);
        const UEdGraphPin* const Shown = Set && Set->GetVarName() == TEXT("bShowMouseCursor") ? Set->FindPin(TEXT("bShowMouseCursor")) : nullptr;
        bCursor |= Shown && Shown->DefaultValue == TEXT("true");
        const UEdGraphPin* const Inside = Node->FindPin(TEXT("bInitialOverlap"), EGPD_Output);
        bInside |= Inside && Inside->LinkedTo.Num() == 1;
    }
    TestEqual(TEXT("a vector beside a number is the library's vector * float, a number first and a third operand too"), Calls.FindRef(TEXT("Multiply_VectorFloat")), 3);
    TestTrue(TEXT("the sound's own FadeOut is called"), bSound);
    TestTrue(TEXT("null beside an object is nothing"), bNothing);
    TestTrue(TEXT("the cursor is shown"), bCursor);
    TestTrue(TEXT("and the hit's switch is read"), bInside);

    const FString Skipped = WriteInto(Blueprint, Events, TEXT("(event Custom|Skips\n  (Audio|PlaySoundatLocation \"\" \"0,0,0\" Loud 1.0))"), Taken);
    TestTrue(FString::Printf(TEXT("an input passed over is told with the names in their order (%s)"), *Skipped),
             Skipped.Contains(TEXT("Its inputs in order: Sound, Location, Rotation, VolumeMultiplier, PitchMultiplier")) && !Skipped.Contains(TEXT("Taken")));

    FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
    McpLetGoBlueprint(Blueprint);
    Package->SetDirtyFlag(false);
    Package->MarkAsGarbage();
    return true;
}
#endif
