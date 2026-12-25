// Copyright (c) 2025 EngineWire Contributors

#include "Domains/BlueprintGraph/Code/Tests/McpGraphCodeTestKit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

namespace McpGraphCodeGrownNodes
{
using namespace McpGraphCode;
using McpGraphCodeTestKit::WriteInto;

// An Actor Blueprint with the bools A, B, C, the number K, the vector Where and the whole numbers Marks; gone when it
// leaves the scope.
struct FSubject
{
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeGrown_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Grown"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;

    FSubject()
    {
        FEdGraphPinType Bool;
        Bool.PinCategory = UEdGraphSchema_K2::PC_Boolean;
        FEdGraphPinType Real;
        Real.PinCategory = UEdGraphSchema_K2::PC_Real;
        Real.PinSubCategory = UEdGraphSchema_K2::PC_Double;
        FEdGraphPinType Vector;
        Vector.PinCategory = UEdGraphSchema_K2::PC_Struct;
        Vector.PinSubCategoryObject = TBaseStructure<FVector>::Get();
        for (const TCHAR* Name : {TEXT("A"), TEXT("B"), TEXT("C")})
        {
            FBlueprintEditorUtils::AddMemberVariable(Blueprint, Name, Bool);
        }
        FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("K"), Real);
        FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Where"), Vector);
        FEdGraphPinType Whole;
        Whole.PinCategory = UEdGraphSchema_K2::PC_Int;
        Whole.ContainerType = EPinContainerType::Array;
        FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Marks"), Whole);
        McpSafeCompileBlueprint(Blueprint);
        FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
    }

    ~FSubject()
    {
        FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
        McpLetGoBlueprint(Blueprint);
        Package->MarkAsGarbage();
    }

    // One entry as read_graph_as_code prints it.
    FString Read(const TCHAR* Entry) const
    {
        const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
        TArray<FString> Names;
        ReadAsCode(Blueprint, {Events}, {Entry}, true, *Reply, Names);
        FString Text;
        Reply->TryGetStringField(TEXT("code"), Text);
        return Text;
    }
};

// How many arguments the first list headed by Word has in Text; INDEX_NONE when none is.
int32 ArgumentsOf(const FString& Text, const TCHAR* Word)
{
    TArray<FSExpr> Queue;
    FString Error;
    ParseSExpr(Text, Queue, Error);
    for (int32 At = 0; At < Queue.Num(); ++At)
    {
        const FSExpr Each = Queue[At];
        if (Write::IsHead(Each, Word))
        {
            return Each.Items.Num() - 1;
        }
        Queue.Append(Each.Items);
    }
    return INDEX_NONE;
}

// The most data inputs a call of Function has in Graph.
int32 InputsOf(const UEdGraph* Graph, const TCHAR* Function)
{
    int32 Most = 0;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
        Most = Call && Call->FunctionReference.GetMemberName() == FName(Function) ? FMath::Max(Most, Write::DataPins(Node, true).Num()) : Most;
    }
    return Most;
}

// What runs on into the PrintString of Text: how many exec links it has, the most when there are several.
int32 PathsInto(const UEdGraph* Graph, const TCHAR* Text)
{
    int32 Most = 0;
    for (const UEdGraphNode* Node : Graph->Nodes)
    {
        const UEdGraphPin* Said = Node->FindPin(TEXT("InString"));
        const UEdGraphPin* In = Said && Said->DefaultValue == Text ? Node->FindPin(UEdGraphSchema_K2::PN_Execute) : nullptr;
        Most = In ? FMath::Max(Most, In->LinkedTo.Num()) : Most;
    }
    return Most;
}
} // namespace McpGraphCodeGrownNodes

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeOpenEndTest, "EngineWire.BlueprintGraph.Code.OpenEnd",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A path that ends inside an (if ...) the code goes on after is read with its end, so writing what was read leaves it
// unwired: it was wired to the statement after. An empty body is written as it is read.
bool FMcpGraphCodeOpenEndTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeGrownNodes;
    const FSubject Subject;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Subject.Events))
    {
        return false;
    }
    TArray<FString> Taken;
    FString Text = TEXT("(event EventBeginPlay\n"
                        "  (if (Variables|Default|GetA) (if (Variables|Default|GetB) (return)))\n"
                        "  (Development|PrintString \"guard\")\n"
                        "  (if (Variables|Default|GetA) (if (Variables|Default|GetB) (Development|PrintString \"one\") (return)))\n"
                        "  (Development|PrintString \"call\")\n"
                        "  (if (Variables|Default|GetA) (if (Variables|Default|GetB) (Variables|Default|SetK 1.0)) (elif (Variables|Default|GetC) (return)))\n"
                        "  (Development|PrintString \"side\")\n"
                        "  (for i (range 3) (if (Variables|Default|GetA) (if (Variables|Default|GetB) (continue))) (Development|PrintString \"pass\"))\n"
                        "  (while (Variables|Default|GetC) _))");
    for (int32 Pass = 0; Pass < 3; ++Pass)
    {
        TestEqual(TEXT("it is written"), WriteInto(Subject.Blueprint, Subject.Events, Text, Taken), FString());
        TestTrue(FString::Printf(TEXT("no path that ended goes on, pass %d:\n%s"), Pass, *Text),
                 PathsInto(Subject.Events, TEXT("guard")) == 2 && PathsInto(Subject.Events, TEXT("call")) == 2 &&
                     PathsInto(Subject.Events, TEXT("side")) == 3 && PathsInto(Subject.Events, TEXT("pass")) == 2);
        Text = Subject.Read(TEXT("EventBeginPlay"));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeManyOperandsTest, "EngineWire.BlueprintGraph.Code.ManyOperands",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An AND, a sum or a text of more than two operands is one node with that many inputs, written and read back whole: the
// third input was missing from the text, and a write of that text lost it. A compare keeps a tolerance that was set.
bool FMcpGraphCodeManyOperandsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeGrownNodes;
    const FSubject Subject;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Subject.Events))
    {
        return false;
    }
    TArray<FString> Taken;
    const FString Written = WriteInto(Subject.Blueprint, Subject.Events,
        TEXT("(event EventBeginPlay\n"
             "  (if (and (Variables|Default|GetA) (Variables|Default|GetB) (not (Variables|Default|GetC)))\n"
             "    (Variables|Default|SetK (+ (Variables|Default|GetK) 1.0 2.0 (Variables|Default|GetK))))\n"
             "  (Variables|Default|SetA (Utilities|Operators|Equal(==) (Variables|Default|GetWhere) \"1,2,3\" 5.0))\n"
             "  (Variables|Default|SetB (== (Variables|Default|GetWhere) \"1,2,3\"))\n"
             "  (Development|PrintString (+ \"a\" \"b\" \"c\")))"), Taken);
    TestEqual(TEXT("operators of three and four operands are written"), Written, FString());
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Subject.Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compile (%s)"), *CompileError), bCompiled);
    TestEqual(TEXT("the AND is one node of three inputs"), InputsOf(Subject.Events, TEXT("BooleanAND")), 3);
    TestEqual(TEXT("and the text one Append of three"), InputsOf(Subject.Events, TEXT("Concat_StrStr")), 3);

    const FString Text = Subject.Read(TEXT("EventBeginPlay"));
    AddInfo(Text);
    TestEqual(TEXT("the third condition is read"), ArgumentsOf(Text, TEXT("and")), 3);
    TestEqual(TEXT("and all four summands"), ArgumentsOf(Text, TEXT("+")), 4);
    TestEqual(TEXT("a compare with a tolerance is read with it"), ArgumentsOf(Text, TEXT("Math|Vector|Equal(Vector)")), 3);
    TestEqual(TEXT("one without as the operator"), ArgumentsOf(Text, TEXT("==")), 2);
    TestEqual(TEXT("what was read is written again"), WriteInto(Subject.Blueprint, Subject.Events, Text, Taken), FString());
    const FString Again = Subject.Read(TEXT("EventBeginPlay"));
    TestTrue(FString::Printf(TEXT("and nothing of it is lost:\n%s"), *Again),
             ArgumentsOf(Again, TEXT("and")) == 3 && ArgumentsOf(Again, TEXT("+")) == 4 && ArgumentsOf(Again, TEXT("Math|Vector|Equal(Vector)")) == 3);

    FString Thirty = TEXT("(event Custom|Thirty (Variables|Default|SetA (and");
    for (int32 At = 0; At < 30; ++At)
    {
        Thirty += TEXT(" true");
    }
    const FString Full = WriteInto(Subject.Blueprint, Subject.Events, Thirty + TEXT(")))"), Taken);
    TestTrue(FString::Printf(TEXT("more than a node holds are refused, not dropped (%s)"), *Full), Full.Contains(TEXT("operands at most")));
    const FString Three = WriteInto(Subject.Blueprint, Subject.Events, TEXT("(event Custom|Three (Variables|Default|SetA (== 1 2 3)))"), Taken);
    TestTrue(FString::Printf(TEXT("a compare still takes two (%s)"), *Three), Three.Contains(TEXT("exactly 2")));

    // Numbers in quotes beside a vector are one; other words beside it are text, a bare separator too.
    const FString Beside = WriteInto(Subject.Blueprint, Subject.Events,
        TEXT("(event Custom|Beside\n"
             "  (Variables|Default|SetWhere (+ (Variables|Default|GetWhere) \"0,0,100\"))\n"
             "  (Variables|Default|SetB (!= \"1,2,3\" (Variables|Default|GetWhere)))\n"
             "  (Development|PrintString (+ (Variables|Default|GetWhere) \", \"))\n"
             "  (Development|PrintString (+ \"at \" (Variables|Default|GetWhere))))"), Taken);
    TestEqual(TEXT("numbers in quotes beside a vector are written"), Beside, FString());
    TestEqual(TEXT("as a vector that is added"), InputsOf(Subject.Events, TEXT("Add_VectorVector")), 2);
    TestTrue(TEXT("or compared"), InputsOf(Subject.Events, TEXT("NotEqual_VectorVector")) >= 2 && InputsOf(Subject.Events, TEXT("EqualEqual_VectorVector")) >= 2);
    TestEqual(TEXT("never as a text"), InputsOf(Subject.Events, TEXT("EqualEqual_StrStr")) + InputsOf(Subject.Events, TEXT("NotEqual_StrStr")), 0);
    TestEqual(TEXT("other words beside one are joined to its text"), InputsOf(Subject.Events, TEXT("Conv_VectorToString")), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeSelectByReferenceTest, "EngineWire.BlueprintGraph.Code.SelectByReference",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Select of two plain numbers into an input taken by reference keeps both, also once its pins are made anew.
bool FMcpGraphCodeSelectByReferenceTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeGrownNodes;
    const FSubject Subject;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Subject.Events))
    {
        return false;
    }
    TArray<FString> Taken;
    const FString Written = WriteInto(Subject.Blueprint, Subject.Events,
        TEXT("(event EventBeginPlay\n"
             "  (Utilities|Array|SetArrayElem (Variables|Default|GetMarks) 0 (select (Variables|Default|GetA) 3 7) true))"), Taken);
    TestEqual(TEXT("a number picked for an array's place is written"), Written, FString());
    FBlueprintEditorUtils::RefreshAllNodes(Subject.Blueprint);
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Subject.Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);
    const FString Text = Subject.Read(TEXT("EventBeginPlay"));
    TestTrue(FString::Printf(TEXT("with both numbers:\n%s"), *Text), Text.Contains(TEXT("(select (Variables|Default|GetA) 3 7)")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeAfterSwitchTest, "EngineWire.BlueprintGraph.Code.AfterSwitch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What follows a switch goes on from every case, written or not, also when the switch ends one side of an (if): it ran for
// the other side alone, without a word. Read and written again it stays so. After cases of another kind it is refused.
bool FMcpGraphCodeAfterSwitchTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeGrownNodes;
    const FSubject Subject;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Subject.Events))
    {
        return false;
    }
    TArray<FString> Taken;
    const FString Written = WriteInto(Subject.Blueprint, Subject.Events,
        TEXT("(event Custom|Pick\n"
             "  (if (Variables|Default|GetA)\n"
             "    (switch int 1 (:0 (Development|PrintString \"zero\")) (:1)))\n"
             "  (Development|PrintString \"after\"))\n"
             "(event Custom|Straight\n"
             "  (switch string \"x\" (:x (Development|PrintString \"x\")) (:y (Development|PrintString \"y\")))\n"
             "  (Development|PrintString \"then\"))"), Taken);
    TestEqual(TEXT("code after a switch is written"), Written, FString());
    // The (if)'s false side, the case with a body, the empty one and the default.
    TestEqual(TEXT("every path of the first runs on into what follows"), PathsInto(Subject.Events, TEXT("after")), 4);
    TestEqual(TEXT("and of the second, both cases and the default"), PathsInto(Subject.Events, TEXT("then")), 3);
    const FString Text = Subject.Read(TEXT("Custom|Pick"));
    AddInfo(Text);
    TestEqual(TEXT("what was read is written again"), WriteInto(Subject.Blueprint, Subject.Events, Text, Taken), FString());
    TestEqual(TEXT("with the same paths"), PathsInto(Subject.Events, TEXT("after")), 4);
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Subject.Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);

    const FString Late = WriteInto(Subject.Blueprint, Subject.Events,
        TEXT("(event Custom|Late\n"
             "  (if (Variables|Default|GetA)\n"
             "    (Utilities|FlowControl|Sequence (:then_0 (Development|PrintString \"x\"))))\n"
             "  (Development|PrintString \"late\"))"), Taken);
    TestTrue(FString::Printf(TEXT("after a sequence's cases it is refused (%s)"), *Late), Late.Contains(TEXT("would not run after every path")));
    for (const TCHAR* Twice : {TEXT("(switch int 1 (:0 (Development|PrintString \"a\")) (:0 (Development|PrintString \"b\")))"),
                               TEXT("(Utilities|FlowControl|Sequence (:then_0 (Development|PrintString \"a\")) (:then_0 (Development|PrintString \"b\")))")})
    {
        const FString Said = WriteInto(Subject.Blueprint, Subject.Events, FString::Printf(TEXT("(event Custom|Twice\n  %s)"), Twice), Taken);
        TestTrue(FString::Printf(TEXT("a case written twice is refused, its first body not cut loose (%s)"), *Said), Said.Contains(TEXT("is written twice")));
    }
    return true;
}
#endif
