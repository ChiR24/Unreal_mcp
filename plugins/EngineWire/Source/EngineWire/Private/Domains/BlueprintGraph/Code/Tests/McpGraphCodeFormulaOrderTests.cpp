#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Domains/BlueprintGraph/Code/Tests/McpGraphCodeTestKit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "Domains/BlueprintGraph/Expression/McpBPGraphMathExpr.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "K2Node_FormatText.h"
#include "K2Node_MathExpression.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeFormulaOrderTest, "EngineWire.BlueprintGraph.Code.FormulaOrder",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A formula's arguments go by position. A node whose formula was typed over keeps its old inputs first and puts new ones last, and its
// code read them out in that order: written back, the node made for it took the falling speed for the running speed, and nothing said
// so. Read and written again, each input of such a node still has its own value. The arguments of a Format Text are counted alike. A
// formula that stays as it is keeps its node, one changed anywhere does not; and a write marks the Blueprint changed once, not at each wire.
bool FMcpGraphCodeFormulaOrderTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    using McpGraphCodeTestKit::WriteInto;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeFormula_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Formula"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    FEdGraphPinType Real;
    Real.PinCategory = UEdGraphSchema_K2::PC_Real;
    Real.PinSubCategory = UEdGraphSchema_K2::PC_Double;
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("K"), Real);
    FEdGraphPinType Bool;
    Bool.PinCategory = UEdGraphSchema_K2::PC_Boolean;
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Far"), Bool);
    McpSafeCompileBlueprint(Blueprint);
    FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);

    const auto FormulaBut = [Events](const UEdGraphNode* Other) -> UK2Node_MathExpression*
    {
        for (UEdGraphNode* Node : Events->Nodes)
        {
            if (Node != Other && Cast<UK2Node_MathExpression>(Node)) { return Cast<UK2Node_MathExpression>(Node); }
        }
        return nullptr;
    };
    const auto Names = [](const TArray<UEdGraphPin*>& Pins)
    {
        FString Out;
        for (const UEdGraphPin* Pin : Pins)
        {
            Out += Pin && Pin->Direction == EGPD_Input ? Pin->PinName.ToString() : FString();
        }
        return Out;
    };
    TArray<FString> Taken, Entries;
    TestEqual(TEXT("a formula is written"), WriteInto(Blueprint, Events, TEXT("(event Custom|First\n  (Variables|Default|SetK (|a*100.0+b 1.0 2.0)))"), Taken), FString());
    UK2Node_MathExpression* const First = FormulaBut(nullptr);
    if (TestNotNull(TEXT("as a node"), First))
    {
        McpBlueprintGraphHandlers::McpTrySetNodeAssetPropertyForMcp(First, TEXT("Expression"), MakeShared<FJsonValueString>(TEXT("c*10.0+b-a")));
        UEdGraphPin* const Added = First->FindPin(TEXT("c"));
        TestEqual(TEXT("typed over, it keeps its inputs first"), Names(First->Pins), FString(TEXT("abc")));
        if (TestNotNull(TEXT("and has the new one"), Added))
        {
            Added->GetSchema()->TrySetDefaultValue(*Added, TEXT("3.0"));
        }
        const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
        ReadAsCode(Blueprint, {Events}, {TEXT("Custom|First")}, true, *Read, Entries);
        const FString Code = GetJsonStringField(Read, TEXT("code")).Replace(TEXT("Custom|First"), TEXT("Custom|Second"));
        TestEqual(FString::Printf(TEXT("its code is written again:\n%s"), *Code), WriteInto(Blueprint, Events, Code, Taken), FString());
        const UK2Node_MathExpression* const Second = FormulaBut(First);
        if (TestNotNull(TEXT("as another node"), Second))
        {
            TestEqual(TEXT("with its inputs as the text names them"), Names(Second->Pins), FString(TEXT("cba")));
            for (const TPair<const TCHAR*, double> Each : {TPair<const TCHAR*, double>(TEXT("a"), 1.0), TPair<const TCHAR*, double>(TEXT("b"), 2.0), TPair<const TCHAR*, double>(TEXT("c"), 3.0)})
            {
                const UEdGraphPin* const Pin = Second->FindPin(Each.Key);
                TestEqual(FString::Printf(TEXT("%s keeps its value"), Each.Key), Pin ? FCString::Atod(*Pin->DefaultValue) : -1.0, Each.Value);
            }
        }
        int32 Marks = 0;
        const FDelegateHandle Heard = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda([&Marks, Blueprint](UObject* Object, FPropertyChangedEvent&) { Marks += Object == Blueprint ? 1 : 0; });
        TestEqual(TEXT("its own event is written as it stands"), WriteInto(Blueprint, Events, GetJsonStringField(Read, TEXT("code")), Taken), FString());
        FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(Heard);
        TestTrue(FString::Printf(TEXT("the Blueprint is marked changed at the end, not at every wire (%d times)"), Marks), Marks > 0 && Marks < 4);
        TestTrue(TEXT("and has a status of its own again"), Blueprint->Status != BS_BeingCreated);
        int32 Formulas = 0;
        for (const UEdGraphNode* Node : Events->Nodes)
        {
            Formulas += Node->IsA<UK2Node_MathExpression>() ? 1 : 0;
        }
        TestEqual(TEXT("no formula is made for it"), Formulas, 2);
        const UEdGraphPin* const Still = First->FindPin(TEXT("c"));
        TestTrue(TEXT("its own stands where it stood, each input with its value"), Still && FCString::Atod(*Still->DefaultValue) == 3.0 && First->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Output && Pin->LinkedTo.Num() == 1; }));
    }
    // One read twice stands on a line of its own with its node's id. What came before its last || was not compared, and an edit there was lost.
    const auto Third = [Blueprint, Events, &Entries]
    {
        const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
        ReadAsCode(Blueprint, {Events}, {TEXT("Custom|Third")}, true, *Read, Entries);
        return GetJsonStringField(Read, TEXT("code"));
    };
    TestEqual(TEXT("a formula two nodes read"), WriteInto(Blueprint, Events, TEXT("(event Custom|Third\n  (bind far (|(a>0.5)||(b>2.0) 1.0 2.0))\n  (Variables|Default|SetFar far)\n  (Variables|Default|SetFar far))"), Taken), FString());
    const FString Was = Third();
    TestTrue(FString::Printf(TEXT("has a line of its own:\n%s"), *Was), Was.Contains(TEXT("(bind ")) && Was.Contains(TEXT("0.5")));
    TestEqual(TEXT("changed before its ||"), WriteInto(Blueprint, Events, Was.Replace(TEXT("0.5"), TEXT("0.8")), Taken), FString());
    const FString Now = Third();
    TestTrue(FString::Printf(TEXT("it is the changed one:\n%s"), *Now), Now.Contains(TEXT("0.8")) && !Now.Contains(TEXT("0.5")));
    FGraphNodeCreator<UK2Node_FormatText> Creator(*Events);
    UK2Node_FormatText* const Format = Creator.CreateNode(false);
    Creator.Finalize();
    if (UEdGraphPin* const Text = Format->FindPin(TEXT("Format"), EGPD_Input); TestNotNull(TEXT("a Format Text"), Text))
    {
        for (const TCHAR* Each : {TEXT("{a} of {b}"), TEXT("{c}: {b}, {a}")})
        {
            Text->GetSchema()->TrySetDefaultText(*Text, FText::FromString(Each));
        }
        TestEqual(TEXT("its text changed, it keeps its arguments first"), Names(Format->Pins), FString(TEXT("Formatabc")));
        TestEqual(TEXT("and they are counted as the text names them"), Names(McpBlueprintMathExpression::PinsInOrder(*Format)), FString(TEXT("Formatcba")));
    }
    Format->DestroyNode();
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and both compile (%s)"), *CompileError), bCompiled);
    FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif
