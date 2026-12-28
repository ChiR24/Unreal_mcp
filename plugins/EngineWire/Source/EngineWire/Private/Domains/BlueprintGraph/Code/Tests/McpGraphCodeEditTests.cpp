#include "Domains/BlueprintGraph/Code/Tests/McpGraphCodeTestKit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpResolvedPaths.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeEditTextTest, "EngineWire.BlueprintGraph.Code.EditText",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The text half: only the forms an edit touched are written, a find that stands nowhere or twice is refused with what helps.
bool FMcpGraphCodeEditTextTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    const FString Text = TEXT("; graph EventGraph\n"
                              "(event EventBeginPlay  ; n8c1d0e\n  (Development|PrintString \"Door ready\"))  ; n1f2e3d\n"
                              "(event Custom|Open  ; n5a6b7c\n  (Development|PrintString \"Opening\")  ; n0a0b0c\n  (Development|PrintString \"Opening\"))  ; n0a0b0d\n"
                              "; graph Toggle\n(fn Toggle ()  ; n777777\n  (return))\n");
    FString Code, Error, ErrorCode;
    TArray<FString> Taken;
    const auto Edit = [&](const TArray<TPair<FString, FString>>& Edits)
    {
        Code.Reset();
        Error.Reset();
        ErrorCode.Reset();
        return Write::EditForms(Text, Edits, Code, Error, ErrorCode, Taken);
    };
    TestTrue(TEXT("one place is changed"), Edit({{TEXT("\"Door ready\""), TEXT("\"Door open\"")}}));
    TestEqual(TEXT("and only its event is written, ids and all"), Code,
              FString(TEXT("(event EventBeginPlay  ; n8c1d0e\n  (Development|PrintString \"Door open\"))  ; n1f2e3d\n")));
    TestTrue(TEXT("a later edit finds what an earlier one put there, in another line ending too"),
             Edit({{TEXT("ready\"))  ; n1f2e3d"), TEXT("ready\")  ; n1f2e3d\r\n  (Development|PrintString \"And lit\"))")},
                   {TEXT("n1f2e3d\r\n  (Development|PrintString \"And"), TEXT("n1f2e3d\n  (Development|PrintString \"Now")}})
                 && Code.Contains(TEXT("\"Now lit\"))\n")) && !Code.Contains(TEXT("\r")));
    TestTrue(TEXT("edits in an event and a function write both"),
             Edit({{TEXT("(return)"), TEXT("(return )")}, {TEXT("ready"), TEXT("open")}}) && Code.StartsWith(TEXT("(event EventBeginPlay")) && Code.Contains(TEXT("(fn Toggle")));
    TestFalse(TEXT("a text that stands twice is refused"), Edit({{TEXT("\"Opening\""), TEXT("\"Open\"")}}));
    TestTrue(*FString::Printf(TEXT("with how often and where (%s)"), *Error),
             ErrorCode == TEXT("EDIT_AMBIGUOUS") && Error.Contains(TEXT("2 times")) && Error.Contains(TEXT("Custom|Open")));
    TestFalse(TEXT("one that stands nowhere too"), Edit({{TEXT("(event EventBeginPlay  ; n8c1d0e\n  (Development|PrintString \"Door\"))"), TEXT("")}}));
    TestTrue(*FString::Printf(TEXT("with what the code really has there (%s)"), *Error),
             ErrorCode == TEXT("EDIT_NOT_FOUND") && Error.Contains(TEXT("\"Door ready\"")) && Code.IsEmpty());
    TestFalse(TEXT("a graph's comment line is no code"), Edit({{TEXT("; graph Toggle"), TEXT("")}}));
    TestFalse(TEXT("nor is nothing at all"), Edit({{TEXT(""), TEXT("(return)")}}));
    TestTrue(TEXT("each name was taken as it was written"), Taken.IsEmpty());

    // The names of values are numbered anew at each read: an edit written from an older one is taken with those of now.
    const FString Now = TEXT("(event EventTick (DeltaSeconds)  ; n2d03ff\n  (bind _x (.x (DoorPlace)))  ; ncff657\n  (bind _x_1 (.x (RiderPlace)))  ; n86da42\n"
                             "  (bind _returnvalue_7 (- _x_1 _x))  ; n4451b1\n  (SetDir (select (>= _returnvalue_7 0) 1.0 -1.0)))  ; n00f9b7\n");
    const auto Older = [&](const TCHAR* Find, const TCHAR* ReplaceWith)
    {
        Code.Reset();
        Taken.Reset();
        return Write::EditForms(Now, {{Find, ReplaceWith}}, Code, Error, ErrorCode, Taken);
    };
    TestTrue(*FString::Printf(TEXT("an older name is taken where it stands in one place (%s)"), *Error),
             Older(TEXT("(>= _returnvalue_3 0)"), TEXT("(and (>= _returnvalue_3 0) (< _returnvalue_3 9.0))")) &&
                 Code.Contains(TEXT("(select (and (>= _returnvalue_7 0) (< _returnvalue_7 9.0)) 1.0 -1.0)")));
    TestTrue(TEXT("and that is told"), Taken.Num() == 1 && Taken[0].Contains(TEXT("_returnvalue_3 of edits[0] is _returnvalue_7")));
    TestTrue(TEXT("two names each as theirs"), Older(TEXT("(- _x_4 _x_2)"), TEXT("(- _x_2 _x_4)")) && Code.Contains(TEXT("(- _x _x_1)")));
    TestFalse(TEXT("a name only the replacement holds could be any"), Older(TEXT("(>= _returnvalue_3 0)"), TEXT("(>= _x_4 0)")));
    TestFalse(TEXT("one that stands in more places too"), Older(TEXT("_x_4"), TEXT("0.0")));
    // The same call with other values keeps the id behind it, which the edit need not repeat; another call is another node.
    TestTrue(TEXT("a statement changed keeps its id"), Older(TEXT("(SetDir (select (>= _returnvalue_7 0) 1.0 -1.0)))  ; n00f9b7"), TEXT("(SetDir 1.0))")) &&
             Code.Contains(TEXT("(SetDir 1.0))  ; n00f9b7\n")));
    TestTrue(TEXT("a value under a name too"), Older(TEXT("(bind _x_1 (.x (RiderPlace)))  ; n86da42"), TEXT("(bind _x_1 (.x (DoorPlace)))")) && Code.Contains(TEXT("(bind _x_1 (.x (DoorPlace)))  ; n86da42\n")));
    TestTrue(TEXT("another call does not"), Older(TEXT("(bind _x_1 (.x (RiderPlace)))  ; n86da42"), TEXT("(bind _x_1 (RiderWidth))")) && !Code.Contains(TEXT("n86da42")));
    TestTrue(TEXT("another put before it on its line leaves it its id"), Older(TEXT("(SetDir (select (>= _returnvalue_7 0) 1.0 -1.0))"), TEXT("(SetLit true) (SetDir (select (>= _returnvalue_7 0) 1.0 -1.0))")) &&
             Code.Contains(TEXT("(SetLit true) \n(SetDir (select (>= _returnvalue_7 0) 1.0 -1.0)))  ; n00f9b7\n")));
    TestTrue(TEXT("changed in the same go too"), Older(TEXT("(SetDir (select (>= _returnvalue_7 0) 1.0 -1.0))"), TEXT("(SetLit true) (SetDir 1.0)")) && Code.Contains(TEXT("(SetLit true) \n(SetDir 1.0))  ; n00f9b7\n")));
    TestTrue(TEXT("one put behind it leaves it too"), Older(TEXT("(SetDir (select (>= _returnvalue_7 0) 1.0 -1.0))"), TEXT("(SetDir 1.0) (SetLit true)")) && Code.Contains(TEXT("(SetDir 1.0) (SetLit true))  ; n00f9b7\n")));
    TestTrue(TEXT("lines put behind it leave it on its own"), Older(TEXT("(SetDir (select (>= _returnvalue_7 0) 1.0 -1.0))"), TEXT("(SetDir 1.0)\n  (bind lamp (Lamp))\n  (SetLit lamp)")) &&
             Code.Contains(TEXT("(SetDir 1.0)  ; n00f9b7\n  (bind lamp (Lamp))\n  (SetLit lamp))\n")));
    TestTrue(TEXT("in the middle of a body too"), Older(TEXT("(bind _x_1 (.x (RiderPlace)))"), TEXT("(bind _x_1 (.x (RiderPlace)))\n  (SetLit true)")) &&
             Code.Contains(TEXT("(bind _x_1 (.x (RiderPlace)))  ; n86da42\n  (SetLit true)\n  (bind _returnvalue_7")));
    TestTrue(TEXT("a find of two lines keeps the last one's where it is"), Older(TEXT("(bind _x_1 (.x (RiderPlace)))  ; n86da42\n  (bind _returnvalue_7 (- _x_1 _x))"),
             TEXT("(bind _x_1 (.x (DoorPlace)))  ; n86da42\n  (bind _returnvalue_7 (- _x_1 _x))")) && Code.Contains(TEXT("(bind _returnvalue_7 (- _x_1 _x))  ; n4451b1\n")));
    TestTrue(TEXT("a value put before a value stays on the line"), Older(TEXT("(.x (RiderPlace))"), TEXT("(.y (DoorPlace)) (.x (RiderPlace))")) && Code.Contains(TEXT("(.y (DoorPlace)) (.x (RiderPlace)))  ; n86da42\n")));
    TestTrue(TEXT("nor do two for one"), Older(TEXT("(SetDir (select (>= _returnvalue_7 0) 1.0 -1.0)))  ; n00f9b7"), TEXT("(SetDir 1.0) (SetDir 2.0))")) && !Code.Contains(TEXT("n00f9b7")));
    // Worded as its author wrote it, not as it is read: the lines that hold what it names are shown.
    TestFalse(TEXT("a find worded another way is refused"), Older(TEXT("(SetDir (select (>= (- (.x (RiderPlace)) (.x (DoorPlace))) 0) 1.0 -1.0))"), TEXT("")));
    TestTrue(*FString::Printf(TEXT("with the line that is meant (%s)"), *Error), Error.Contains(TEXT("What it names stands in EventTick as:")) && Error.Contains(TEXT("(SetDir (select (>= _returnvalue_7 0) 1.0 -1.0)))")));
    TestFalse(TEXT("another"), Older(TEXT("(> (.x (DoorPlace)) 5)"), TEXT("")));
    TestTrue(*FString::Printf(TEXT("with those that read the name such a line binds, and no other (%s)"), *Error), Error.Contains(TEXT("(bind _x (.x (DoorPlace)))")) &&
             Error.Contains(TEXT("(- _x_1 _x)")) && !Error.Contains(TEXT("(RiderPlace)")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeEditsTest, "EngineWire.BlueprintGraph.Code.Edits",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A request's edits on a real graph: the statement changed keeps its node, the rest of the graph is not touched, and what
// whole code would be refused for (a path outside the caller's, put together of two pieces) is refused here as well.
bool FMcpGraphCodeEditsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeEdits_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Edits"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
    TArray<FString> Taken;
    TestEqual(TEXT("the graph the edits start from is written"),
              McpGraphCodeTestKit::WriteInto(Blueprint, Events, TEXT("(event EventBeginPlay\n  (Development|PrintString \"/Game/TeamA/Door\"))\n"
                                                                     "(event Custom|Open\n  (Development|PrintString \"Opening\"))"), Taken), FString());
    McpSafeCompileBlueprint(Blueprint);
    const auto Prints = [Events]
    {
        TMap<FGuid, FString> Out;
        for (const UEdGraphNode* Node : Events->Nodes)
        {
            const UEdGraphPin* Said = Cast<UK2Node_CallFunction>(Node) ? Node->FindPin(TEXT("InString")) : nullptr;
            if (Said) Out.Add(Node->NodeGuid, Said->DefaultValue);
        }
        return Out;
    };
    const TMap<FGuid, FString> Before = Prints();
    const int32 Nodes = Events->Nodes.Num();

    McpBlueprintGraphHandlers::FActionContext Context;
    Context.Blueprint = Blueprint;
    Context.TargetGraph = Events;
    FString Code, Error, ErrorCode;
    const auto Ask = [&](const TCHAR* Find, const TCHAR* ReplaceWith, const TCHAR* Entry = nullptr)
    {
        const TSharedPtr<FJsonObject> Edit = MakeShared<FJsonObject>();
        Edit->SetStringField(TEXT("find"), Find);
        Edit->SetStringField(TEXT("replaceWith"), ReplaceWith);
        Context.Payload = MakeShared<FJsonObject>();
        Context.Payload->SetArrayField(TEXT("edits"), {MakeShared<FJsonValueObject>(Edit)});
        if (Entry) Context.Payload->SetStringField(TEXT("entry"), Entry);
        Code.Reset();
        Error.Reset();
        ErrorCode.Reset();
        TArray<FSExpr> Forms;
        return Write::CodeToWrite(Context, Code, Error, ErrorCode, Taken) && ParseSExpr(Code, Forms, Error) && Write::InsideCallersPaths(Forms, Error, ErrorCode);
    };
    FMcpCapabilityPrincipal Caller;
    Caller.Identity = TEXT("scoped:edits-test");
    Caller.bAuthenticated = true;
    Caller.Scopes = {EMcpCapabilityScope::Read, EMcpCapabilityScope::Write};
    Caller.AllowedPathPrefixes = {TEXT("/Game/TeamA")};
    {
        const McpCapabilityPrincipal::FActiveRequestScope As(&Caller);
        TestFalse(TEXT("a path outside the caller's, made of a piece in the graph and one sent, is refused"), Ask(TEXT("TeamA/Door"), TEXT("TeamB/Door")));
        TestEqual(TEXT("as whole code naming it is"), ErrorCode, FString(McpResolvedPaths::RefusalCode()));
        TestTrue(TEXT("though the request alone names nothing outside"), McpResolvedPaths::Refusal(Context.Payload).IsEmpty());
        TestTrue(TEXT("one inside is taken"), Ask(TEXT("TeamA/Door"), TEXT("TeamA/Gate")));
        // Escaped once too often, which the parser takes off: what the check of the request saw was no path.
        const auto Reads = [&](const TCHAR* Path)
        {
            TArray<FSExpr> Forms;
            return ParseSExpr(FString::Printf(TEXT("(event EventBeginPlay (Development|PrintString \\\"%s\\\"))"), Path), Forms, Error) && Write::InsideCallersPaths(Forms, Error, ErrorCode);
        };
        TestTrue(TEXT("a path inside, its quotes escaped, is taken"), Reads(TEXT("/Game/TeamA/Door")));
        TestFalse(TEXT("one outside is refused, whatever else is escaped in it"), Reads(TEXT("\\/Game/TeamB/Door")) || Reads(TEXT("/G\\ame/TeamB/Door")));
    }
    Caller.AllowedPathPrefixes.Reset();
    Caller.Scopes = {EMcpCapabilityScope::Write};
    {
        const McpCapabilityPrincipal::FActiveRequestScope As(&Caller);
        TestFalse(TEXT("write alone does not read the code there is"), Ask(TEXT("TeamA/Door"), TEXT("TeamA/Gate")));
        TestEqual(TEXT("and is told so"), ErrorCode, FString(TEXT("SCOPE_NOT_GRANTED")));
    }
    TestTrue(TEXT("a text that stands in two events is refused"), !Ask(TEXT("Development|PrintString"), TEXT("Development|PrintText")) && ErrorCode == TEXT("EDIT_AMBIGUOUS"));
    TestTrue(TEXT("and taken in the one named"), Ask(TEXT("Development|PrintString"), TEXT("Development|PrintText"), TEXT("Custom|Open")) && Code.Contains(TEXT("PrintText \"Opening\"")) && !Code.Contains(TEXT("Door")));
    TestTrue(TEXT("a name that is no event's lists those there are"), !Ask(TEXT("Development|PrintString"), TEXT(""), TEXT("Custom|Shut")) && ErrorCode == TEXT("ENTRY_NOT_FOUND") && Error.Contains(TEXT("Custom|Open")));
    TestTrue(*FString::Printf(TEXT("the edit gives the event it stands in (%s)"), *Error),
             Ask(TEXT("/Game/TeamA/Door"), TEXT("Door open")) && Code.Contains(TEXT("\"Door open\"")) && !Code.Contains(TEXT("Opening")));
    TestEqual(TEXT("which is written"), McpGraphCodeTestKit::WriteInto(Blueprint, Events, Code, Taken), FString());
    TMap<FGuid, FString> Wanted = Before;
    for (TPair<FGuid, FString>& Each : Wanted)
    {
        Each.Value = Each.Value.Replace(TEXT("/Game/TeamA/Door"), TEXT("Door open"));
    }
    TestTrue(TEXT("both print nodes are the ones that were there, one with the new text"), Wanted.Num() == 2 && Prints().OrderIndependentCompareEqual(Wanted));
    TestEqual(TEXT("and no node was made or left over"), Events->Nodes.Num(), Nodes);
    // The whole statement with another text, the id behind it left out.
    TArray<FString> Lines;
    Code.ParseIntoArrayLines(Lines);
    const FString* const Said = Lines.FindByPredicate([](const FString& Line) { return Line.Contains(TEXT("\"Door open\"")); });
    FString Shut = Said ? *Said : FString();
    Shut = Shut.Left(Shut.Find(TEXT("  ; n"))).Replace(TEXT("Door open"), TEXT("Door shut"));
    for (TPair<FGuid, FString>& Each : Wanted)
    {
        Each.Value = Each.Value.Replace(TEXT("Door open"), TEXT("Door shut"));
    }
    TestTrue(FString::Printf(TEXT("nor by a statement changed without its id (%s)"), *Shut), Said && Ask(**Said, *Shut) && McpGraphCodeTestKit::WriteInto(Blueprint, Events, Code, Taken).IsEmpty() &&
             Prints().OrderIndependentCompareEqual(Wanted) && Events->Nodes.Num() == Nodes);
    // A value of a loop's counter that two statements read: printed above the loop, it was refused when an edit wrote it back.
    TestEqual(TEXT("a loop is written"), McpGraphCodeTestKit::WriteInto(Blueprint, Events, TEXT("(event Custom|Walk\n  (for _i (range 3)\n    (bind _at (Math|Vector|MakeVector (Math|Conversions|ToFloat(Integer) _i) 0 0))\n")
                                                                        TEXT("    (Transformation|SetActorLocation _at)\n    (Transformation|SetActorLocation _at)))"), Taken), FString());
    McpSafeCompileBlueprint(Blueprint);
    const int32 WithLoop = Events->Nodes.Num();
    const bool bRead = Ask(TEXT("(range 3)"), TEXT("(range 4)"));
    Code.ParseIntoArrayLines(Lines);
    TestTrue(FString::Printf(TEXT("it is read with the value inside (%s)\n%s"), *Error, *Code), bRead && Lines.ContainsByPredicate([](const FString& Line) { return Line.StartsWith(TEXT("    (bind ")) && Line.Contains(TEXT(" (Math|Vector|MakeVector ")); }));
    TestEqual(TEXT("written back with the edit"), McpGraphCodeTestKit::WriteInto(Blueprint, Events, Code, Taken), FString());
    TestEqual(TEXT("and has the nodes it had"), Events->Nodes.Num(), WithLoop);

    Context.Payload->SetStringField(TEXT("code"), TEXT("(event EventBeginPlay)"));
    TestFalse(TEXT("code and edits together are refused"), Write::CodeToWrite(Context, Code, Error, ErrorCode, Taken));

    // read_graph_as_code by an event's name in graphName reads that event alone; a name of nothing lists what there is.
    const auto ReadNamed = [Blueprint](const TCHAR* Name)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("subAction"), TEXT("read_graph_as_code"));
        Payload->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
        Payload->SetStringField(TEXT("graphName"), Name);
        const FString Id = TEXT("graph-code-named-test");
        return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr); }, false);
    };
    const FMcpCapturedResponse Opened = ReadNamed(TEXT("Open"));
    const FString OpenedCode = Opened.Result.IsValid() ? GetJsonStringField(Opened.Result, TEXT("code")) : FString();
    TestTrue(FString::Printf(TEXT("the event is read by its name (%s)"), *Opened.Message), OpenedCode.Contains(TEXT("\"Opening\"")) && !OpenedCode.Contains(TEXT("Door open")));
    TestTrue(TEXT("the graph by its own"), ReadNamed(*Events->GetName()).bSuccess);
    Events->SubGraphs.Add(FBlueprintEditorUtils::CreateNewGraph(Events, TEXT("InsideANode"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass())); // as a math node keeps its own
    const FMcpCapturedResponse Missing = ReadNamed(TEXT("NoSuchName"));
    TestTrue(FString::Printf(TEXT("a name of neither lists both, and no graph inside a node (%s)"), *Missing.Message),
             !Missing.bSuccess && Missing.Message.Contains(Events->GetName()) && Missing.Message.Contains(TEXT("Custom|Open")) && !Missing.Message.Contains(TEXT("InsideANode")));

    FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif
