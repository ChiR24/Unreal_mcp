#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Core/Security/McpCodeRunningCalls.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPDiag.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpGraphCode
{
namespace WriteHandlerParts
{
// The compiler's messages on the nodes the write made, by the line that made each.
TArray<TSharedPtr<FJsonValue>> MessagesByLine(const TMap<UEdGraphNode*, int32>& Made)
{
    TArray<TPair<int32, FString>> Found;
    for (const TPair<UEdGraphNode*, int32>& Each : Made)
    {
        if (Each.Key->bHasCompilerMessage && Each.Key->ErrorType <= EMessageSeverity::Warning)
        {
            // A node's message holds a line per compiler message, often the same one twice.
            const TCHAR* Severity = Each.Key->ErrorType <= EMessageSeverity::Error ? TEXT("error") : TEXT("warning");
            TArray<FString> Lines;
            Each.Key->ErrorMsg.ParseIntoArrayLines(Lines);
            for (const FString& Text : Lines)
            {
                Found.AddUnique(TPair<int32, FString>(Each.Value, FString(Severity) + TEXT(": ") + Text));
            }
        }
    }
    Found.Sort([](const TPair<int32, FString>& A, const TPair<int32, FString>& B)
               { return A.Key != B.Key ? A.Key < B.Key : A.Value.Compare(B.Value, ESearchCase::CaseSensitive) < 0; });
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const TPair<int32, FString>& Each : Found)
    {
        Rows.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("line %d %s"), Each.Key, *Each.Value)));
    }
    return Rows;
}

// The entries the code wrote read back into Result as read_graph_as_code reads them by entry (code, nodes, links and their
// counts): the whole graphs read back made a one-form edit of a 64-node event graph answer with all 64 nodes. codeOnly
// leaves nodes and links out, as it does for read_graph_as_code: a 200-node function wrote back 25 KB of them.
void ReadBack(UBlueprint* Blueprint, const TArray<Write::FGraphPlan>& Plans, bool bCodeOnly, FJsonObject& Result)
{
    TArray<UEdGraph*> Graphs;
    TArray<FString> Written;
    for (const Write::FGraphPlan& Plan : Plans)
    {
        Graphs.Add(Plan.Graph);
        for (const UEdGraphNode* Entry : Plan.Entries)
        {
            if (const UK2Node* Node = Cast<UK2Node>(Entry))
            {
                Written.Add(EntryName(TypeIdOf(Node)));
            }
        }
    }
    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    TArray<FString> Names;
    ReadAsCode(Blueprint, Graphs, Written, bCodeOnly, *Read, Names);
    for (const TCHAR* Field : {TEXT("code"), TEXT("nodes"), TEXT("links"), TEXT("nodeCount"), TEXT("linkCount"), TEXT("truncated")})
    {
        if (const TSharedPtr<FJsonValue> Value = Read->TryGetField(Field))
        {
            Result.SetField(Field, Value);
        }
    }
}

void Rollback(UBlueprint* Blueprint, const McpBlueprintBehaviour::FSnapshot& Before)
{
    TArray<TSharedPtr<FJsonValue>> Results;
    McpBlueprintBehaviour::UndoBatch(Blueprint, Before, TArray<TSharedPtr<FJsonValue>>(), Results);
}

// The graph each form goes to: an (event) to graphName's event graph (the first by default), an (fn) to its function.
bool RouteForms(const McpBlueprintGraphHandlers::FActionContext& Context, const TArray<FSExpr>& Forms, TArray<Write::FGraphPlan>& Plans)
{
    using namespace Write;
    UBlueprint* Blueprint = Context.Blueprint;
    for (int32 At = 0; At < Forms.Num(); ++At)
    {
        const FString Error = CheckForm(Forms[At]);
        if (!Error.IsEmpty())
        {
            Context.SendError(Error, TEXT("CODE_INVALID"));
            return false;
        }
        const FSExpr& Form = Forms[At];
        const bool bFunction = Form.Items[0].Text == TEXT("fn");
        UEdGraph* Graph = bFunction ? FindFunction(Blueprint, FormName(Form)) : Context.TargetGraph;
        if (bFunction && !Graph)
        {
            Context.SendError(FString::Printf(TEXT("Line %d: %s has no function %s: add it (manage_blueprint add_function), then write its body."),
                                              Form.Line, *Blueprint->GetName(), *FormName(Form)),
                              TEXT("FUNCTION_NOT_FOUND"));
            return false;
        }
        if (!bFunction && !(Graph && Blueprint->UbergraphPages.Contains(Graph)))
        {
            Context.SendError(FString::Printf(TEXT("Line %d: (event %s) goes into an event graph, and %s has none by that name; graphName names "
                                                   "the event graph (the first by default)."),
                                              Form.Line, *FormName(Form), *Blueprint->GetName()),
                              TEXT("GRAPH_NOT_FOUND"));
            return false;
        }
        FGraphPlan* Plan = Plans.FindByPredicate([Graph](const FGraphPlan& Each) { return Each.Graph == Graph; });
        // The event graph's plan is built first: a custom event it makes is then on the menu of each function written after.
        Plan = Plan ? Plan : (bFunction ? &Plans.AddDefaulted_GetRef() : &Plans.InsertDefaulted_GetRef(0));
        Plan->Graph = Graph;
        Plan->Forms.Add(At);
    }
    return true;
}
} // namespace WriteHandlerParts

bool HandleWriteGraphFromCode(const McpBlueprintGraphHandlers::FActionContext& Context)
{
    using namespace WriteHandlerParts;
    using namespace Write;
    if (Context.SubAction != TEXT("write_graph_from_code"))
    {
        return false;
    }
    // A refusal before the compile changed nothing (a build that fails is rolled back first), so it hands the consent
    // grant back: a mistyped node name used to cost a describe for a fresh one.
    const auto Unchanged = [&Context]() { McpPrequeueGate::RefundUnchangedConsent(Context.RequestId); return true; };
    if (GEditor && GEditor->IsPlaySessionInProgress())
    {
        Context.SendError(TEXT("Stop Play In Editor first: compiling a Blueprint during PIE reinstances the running game."), TEXT("PIE_ACTIVE"));
        return Unchanged();
    }
    UBlueprint* Blueprint = Context.Blueprint;
    FString Code;
    FString Error;
    TArray<FSExpr> Forms;
    Context.Payload->TryGetStringField(TEXT("code"), Code);
    if (!ParseSExpr(Code, Forms, Error) || Forms.Num() == 0)
    {
        Context.SendError(Error.IsEmpty() ? TEXT("code holds no form: write (event Name ...) or (fn Name (params) ...).") : Error, TEXT("CODE_PARSE_ERROR"));
        return Unchanged();
    }
    OperatorHeadsToForms(Forms);
    TArray<FGraphPlan> Plans;
    if (!RouteForms(Context, Forms, Plans))
    {
        return Unchanged();
    }
    for (FGraphPlan& Plan : Plans)
    {
        if (!PlanGraph(Forms, Plan, Error))
        {
            Context.SendError(Error, TEXT("CODE_INVALID"));
            return Unchanged();
        }
    }
    const TSet<FString> Titles = CodeTitles(Forms);
    LoadBlueprintsNamedIn(Forms);
    const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Blueprint);
    // After the snapshot: a dirty Blueprint compiles there, and spawners gathered before name its old skeleton's members
    // (BuildForms gathers them again for the same reason after making a custom event).
    TArray<FMenuEntry> Candidates = MenuCandidates(Titles);
    TMap<UEdGraphNode*, int32> Made;
    TArray<TSharedPtr<FJsonValue>> FormRows;
    for (FGraphPlan& Plan : Plans)
    {
        if (!BuildForms(Blueprint, Forms, Candidates, Titles, Plan, Made, FormRows, Error))
        {
            Rollback(Blueprint, Before);
            Context.SendError(Error + TEXT(" Nothing was written."), TEXT("CODE_INVALID"));
            return Unchanged();
        }
        // A function keeps its old return nodes when the code makes none: they hold its return values.
        bool bReturns = false;
        for (const TPair<UEdGraphNode*, int32>& Each : Made)
        {
            bReturns = bReturns || (Each.Key->IsA<UK2Node_FunctionResult>() && Each.Key->GetGraph() == Plan.Graph);
        }
        Plan.Old.RemoveAll([bReturns](const UEdGraphNode* Node) { return !bReturns && Node->IsA<UK2Node_FunctionResult>(); });
    }
    TArray<UEdGraphNode*> MadeNodes;
    Made.GetKeys(MadeNodes);
    const UEdGraphNode* Brought = nullptr;
    FString Why, WhyCode;
    if (McpCodeRunningCalls::RefuseMade(MadeNodes, Why, WhyCode, Brought))
    {
        Rollback(Blueprint, Before);
        Context.SendError(FString::Printf(TEXT("Line %d: %s"), Made.FindRef(const_cast<UEdGraphNode*>(Brought)), *Why), WhyCode);
        return Unchanged();
    }
    // Removing nodes is a delete (replace, destructive scope and its consent); keeping every one is an edit, so the code
    // adds and rewires under write scope. Refused before the compile: the editor's undo history is untouched.
    bool bReplace = false;
    Context.Payload->TryGetBoolField(TEXT("replace"), bReplace);
    if (const TArray<TSharedPtr<FJsonValue>> Doomed = RemovalRows(Plans); Doomed.Num() > 0 && !bReplace)
    {
        Rollback(Blueprint, Before);
        TSharedPtr<FJsonObject> Details = MakeShared<FJsonObject>();
        Details->SetArrayField(TEXT("wouldRemove"), Doomed);
        Context.SendErrorWithDetails(FString::Printf(TEXT("Nothing was written: this code would remove %d node(s) of the bodies it rewrites (wouldRemove). "
                                                          "Keep a node by its id in the ; comment of the statement that stands for it, as read_graph_as_code "
                                                          "prints it, or send replace true to remove them (destructive scope and an explicit consent grant)."),
                                                     Doomed.Num()),
                                     TEXT("REMOVES_NODES"), Details);
        return Unchanged();
    }
    // The old bodies sit out the compile (out of their graphs, links cut) and go only once the new code compiles, so a
    // refusal can put every node back.
    for (FGraphPlan& Plan : Plans)
    {
        for (UEdGraphNode* Node : Plan.Old)
        {
            Plan.Graph->RemoveNode(Node);
        }
    }
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    FString FirstError;
    const bool bCompiled = McpCompileBlueprintWithDiagnostics(Blueprint, Result, FirstError, 12);
    const TEnumAsByte<EBlueprintStatus> CompiledStatus = Blueprint->Status;
    const TArray<TSharedPtr<FJsonValue>> Messages = MessagesByLine(Made);
    for (FGraphPlan& Plan : Plans)
    {
        for (UEdGraphNode* Node : Plan.Old)
        {
            Plan.Graph->AddNode(Node, false, false);
        }
    }
    if (!bCompiled && Before.bCompiled)
    {
        Rollback(Blueprint, Before);
        Result->SetArrayField(TEXT("compileMessages"), Messages);
        Context.SendErrorWithDetails(FString::Printf(TEXT("Nothing was written: the Blueprint compiled before and would not with this code: %s"),
                                                     FirstError.IsEmpty() ? TEXT("no compiler message") : *FirstError),
                                     TEXT("CODE_BREAKS_COMPILE"), Result);
        return true;
    }
    int32 Removed = 0;
    int32 Kept = 0;
    for (FGraphPlan& Plan : Plans)
    {
        Kept += Plan.Kept;
        for (UEdGraphNode* Node : Plan.Old)
        {
            FBlueprintEditorUtils::RemoveNode(Blueprint, Node, /*bDontRecompile=*/true);
            ++Removed;
        }
    }
    // Taking the old bodies out marks the Blueprint changed (the schema's link break does), yet the compile above ran
    // without them, so its status still holds: an expectation "<Blueprint> compiles" read the mark and answered unknown.
    Blueprint->Status = CompiledStatus;
    if (Messages.Num() > 0)
    {
        Result->SetArrayField(TEXT("compileMessages"), Messages);
    }
    // codeOnly unless the caller asks for the lists: one changed statement in a 200-node function still answered 25 KB
    // of them, while the code read back carries every id a later write needs.
    bool bCodeOnly = true;
    Context.Payload->TryGetBoolField(TEXT("codeOnly"), bCodeOnly);
    ReadBack(Blueprint, Plans, bCodeOnly, *Result);
    Result->SetArrayField(TEXT("forms"), FormRows);
    Result->SetNumberField(TEXT("created"), Made.Num() - Kept);
    Result->SetNumberField(TEXT("kept"), Kept);
    Result->SetNumberField(TEXT("removed"), Removed);
    Result->SetBoolField(TEXT("saved"), SaveLoadedAssetThrottled(Blueprint));
    // A material the code gives a skeletal mesh at run time is never drawn there in the editor to get its usage flag.
    McpMaterialUsage::EnsureRunTimeUses(Blueprint, true, *Result);
    Context.NameBlueprint(Result, true);
    // What proves the events run, not only compile: a Play check of what they print, ready to send (checkInPlay).
    if (const TSharedPtr<FJsonObject> Check = bCompiled ? PlayCheck(Forms, Blueprint) : nullptr)
    {
        Result->SetObjectField(TEXT("checkInPlay"), Check);
    }
    // A Blueprint that did not compile before keeps the write: its errors may lie elsewhere.
    const FString StillBroken = bCompiled ? FString() : FString::Printf(TEXT(" It still does not compile (it did not before either): %s"), *FirstError);
    Context.SendResponse(FString::Printf(TEXT("Wrote %d form(s) into %s: %d node(s) made, %d kept, %d removed.%s"), Forms.Num(),
                                         *Blueprint->GetName(), Made.Num() - Kept, Kept, Removed, *StillBroken),
                         Result);
    return true;
}
} // namespace McpGraphCode
