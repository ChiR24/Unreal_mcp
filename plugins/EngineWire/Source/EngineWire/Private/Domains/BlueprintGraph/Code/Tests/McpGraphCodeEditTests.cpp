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
    const auto Edit = [&](const TArray<TPair<FString, FString>>& Edits)
    {
        Code.Reset();
        Error.Reset();
        ErrorCode.Reset();
        return Write::EditForms(Text, Edits, Code, Error, ErrorCode);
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
    const auto Ask = [&](const TCHAR* Find, const TCHAR* ReplaceWith)
    {
        const TSharedPtr<FJsonObject> Edit = MakeShared<FJsonObject>();
        Edit->SetStringField(TEXT("find"), Find);
        Edit->SetStringField(TEXT("replaceWith"), ReplaceWith);
        Context.Payload = MakeShared<FJsonObject>();
        Context.Payload->SetArrayField(TEXT("edits"), {MakeShared<FJsonValueObject>(Edit)});
        Code.Reset();
        Error.Reset();
        ErrorCode.Reset();
        TArray<FSExpr> Forms;
        return Write::CodeToWrite(Context, Code, Error, ErrorCode) && ParseSExpr(Code, Forms, Error) && Write::InsideCallersPaths(Forms, Error, ErrorCode);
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
    Context.Payload->SetStringField(TEXT("code"), TEXT("(event EventBeginPlay)"));
    TestFalse(TEXT("code and edits together are refused"), Write::CodeToWrite(Context, Code, Error, ErrorCode));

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
