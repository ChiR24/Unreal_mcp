#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Security/McpCodeRunningCalls.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Domains/Blueprint/McpHoldCompiles.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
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

// Puts the Blueprint back as Before. Its compile can clear the editor's undo history (it held an object of a class the
// compile replaced): Details, made when none is given, then gets undoBufferReset and the undo block saying so.
TSharedPtr<FJsonObject> Rollback(UBlueprint* Blueprint, const McpBlueprintBehaviour::FSnapshot& Before, TSharedPtr<FJsonObject> Details = nullptr)
{
    TArray<TSharedPtr<FJsonValue>> Results;
    const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
    McpBlueprintBehaviour::UndoBatch(Blueprint, Before, TArray<TSharedPtr<FJsonValue>>(), Results, Report);
    if (Report->GetBoolField(TEXT("rolledBack"))) McpChangeJournal::NotePutBack(*Blueprint);
    else {
        if (!Details) Details = MakeShared<FJsonObject>();
        Details->SetBoolField(TEXT("rolledBack"), false);
        Details->SetObjectField(TEXT("afterRollback"), Report->GetObjectField(TEXT("afterRollback")));
    }
    if (Report->HasField(TEXT("undoBufferReset")))
    {
        Details = Details.IsValid() ? Details : TSharedPtr<FJsonObject>(MakeShared<FJsonObject>());
        Details->SetBoolField(TEXT("undoBufferReset"), true);
        Details->SetObjectField(TEXT("undo"), Report->GetObjectField(TEXT("undo")));
    }
    return Details;
}

// A refusal after Rollback, with its details when it has any.
bool RefuseRolledBack(const McpBlueprintGraphHandlers::FActionContext& Context, const FString& Message, const FString& Code,
                      const TSharedPtr<FJsonObject>& Details)
{
    bool bRestored = true;
    if (Details && Details->TryGetBoolField(TEXT("rolledBack"), bRestored) && !bRestored) {
        Context.SendErrorWithDetails(TEXT("Rollback incomplete. Inspect the Blueprint before saving or retrying."), TEXT("ROLLBACK_INCOMPLETE"), Details);
        return true;
    }
    const FString Said = Message + McpPrequeueGate::RefundUnchangedConsent(Context.RequestId);
    if (Details) Context.SendErrorWithDetails(Said, Code, Details);
    else Context.SendError(Said, Code);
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
    const auto Refuse = [&Context](const FString& Message, const FString& Why) { return RefuseRolledBack(Context, Message, Why, nullptr); };
    if (GEditor && GEditor->IsPlaySessionInProgress())
    {
        return Refuse(TEXT("Stop Play In Editor first: compiling a Blueprint during PIE reinstances the running game."), TEXT("PIE_ACTIVE"));
    }
    UBlueprint* Blueprint = Context.Blueprint;
    FString Code, ErrorCode = TEXT("CODE_PARSE_ERROR");
    FString Error;
    TArray<FSExpr> Forms;
    TArray<FString> Taken;
    if (!CodeToWrite(Context, Code, Error, ErrorCode, Taken) || !ParseSExpr(Code, Forms, Error) || Forms.Num() == 0 || !InsideCallersPaths(Forms, Error, ErrorCode))
    {
        return Refuse(Error.IsEmpty() ? FString(TEXT("code holds no form: write (event Name ...) or (fn Name (params) ...).")) : Error, ErrorCode);
    }
    OperatorHeadsToForms(Forms);
    TOptional<McpBlueprintBehaviour::FSnapshot> Early; // from before the functions this write makes, when it makes any
    TArray<FGraphPlan> Plans;
    bool bPlanned = MakeFunctions(Context, Forms, Early, Error, ErrorCode) && RouteForms(Context, Forms, Plans, Error, ErrorCode);
    for (FGraphPlan& Plan : Plans)
    {
        Plan.bMade = Early.IsSet() && !Early->Graphs.Contains(Plan.Graph);
        if (bPlanned && !PlanGraph(Forms, Plan, Error))
        {
            bPlanned = false;
            ErrorCode = TEXT("CODE_INVALID");
        }
    }
    if (!bPlanned)
    {
        return RefuseRolledBack(Context, Error, ErrorCode, Early.IsSet() ? Rollback(Blueprint, *Early) : nullptr);
    }
    const TSet<FString> Titles = CodeTitles(Forms);
    LoadBlueprintsNamedIn(Forms);
    const McpBlueprintBehaviour::FSnapshot Before = Early.IsSet() ? *Early : McpBlueprintBehaviour::TakeSnapshot(Blueprint);
    if (!Before.bRecoveryReady) {
        return Refuse(TEXT("Could not preserve the prior Blueprint. No code was written."), TEXT("BACKUP_FAILED"));
    }
    const TSet<FName> Overridden = OwnEvents(Blueprint);
    // After the snapshot: a dirty Blueprint compiles there, and spawners gathered before name its old skeleton's members
    // (FollowMenu reads the Blueprint's own again for the same reason).
    TArray<FMenuEntry> Candidates = MenuCandidates(Titles);
    TMap<UEdGraphNode*, int32> Made;
    TArray<TSharedPtr<FJsonValue>> FormRows;
    for (FGraphPlan& Plan : Plans)
    {
        if (!BuildForms(Blueprint, Forms, Candidates, Titles, Plan, Made, FormRows, Error))
        {
            return RefuseRolledBack(Context, Error + TEXT(" Nothing was written."), TEXT("CODE_INVALID"), Rollback(Blueprint, Before));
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
        const int32 Line = Made.FindRef(const_cast<UEdGraphNode*>(Brought));
        return RefuseRolledBack(Context, FString::Printf(TEXT("Line %d: %s"), Line, *Why), WhyCode, Rollback(Blueprint, Before));
    }
    // A value node wired to nothing never runs, and no later rewrite of its event reaches it to take it out: a bound name
    // no statement read ((bind c (pure call)) with c unused) left one behind in the graph. Only nodes without an exec pin
    // are values: an entry with an empty body (an event, an input action's event, a function's entry) is wired to nothing
    // either and stays.
    for (const TPair<UEdGraphNode*, int32>& Each : Made)
    {
        const bool bWired = Each.Key->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin && Pin->LinkedTo.Num() > 0; });
        const bool bValue = !Each.Key->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec; });
        if (!bWired && bValue)
        {
            return RefuseRolledBack(Context, FString::Printf(TEXT("Line %d: this makes a value no statement reads, a node that would never run "
                "(bind a name only where it is used). Nothing was written."), Each.Value), TEXT("CODE_INVALID"), Rollback(Blueprint, Before));
        }
    }
    // Removing nodes is a delete (replace, destructive scope and its consent); keeping every one is an edit, so the code
    // adds and rewires under write scope. Refused before the write's compile; the compile that puts the Blueprint back can
    // still clear the editor's undo history, and the refusal then says so (Rollback).
    bool bReplace = false;
    Context.Payload->TryGetBoolField(TEXT("replace"), bReplace);
    if (const TArray<TSharedPtr<FJsonValue>> Doomed = RemovalRows(Plans); Doomed.Num() > 0 && !bReplace)
    {
        const TSharedPtr<FJsonObject> Details = Rollback(Blueprint, Before, MakeShared<FJsonObject>());
        Details->SetArrayField(TEXT("wouldRemove"), Doomed);
        return RefuseRolledBack(Context, FString::Printf(TEXT("Nothing was written: this code would remove %d node(s) of the bodies it rewrites (wouldRemove). "
                                                          "Keep a node by its id in the ; comment behind the statement that stands for it, each on a line of its own, as read_graph_as_code "
                                                          "prints it (what the statement is given may change), or send replace true to remove them (destructive scope and an explicit consent grant)."),
                                                     Doomed.Num()),
                                     TEXT("REMOVES_NODES"), Details);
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
        Rollback(Blueprint, Before, Result);
        Result->SetArrayField(TEXT("compileMessages"), Messages);
        if (Result->HasField(TEXT("rolledBack")) && !Result->GetBoolField(TEXT("rolledBack")))
            return RefuseRolledBack(Context, FirstError, TEXT("CODE_BREAKS_COMPILE"), Result);
        Context.SendErrorWithDetails(FString::Printf(TEXT("Nothing was written: the Blueprint compiled before and would not with this code: %s"),
                                                     FirstError.IsEmpty() ? TEXT("no compiler message") : *FirstError),
                                     TEXT("CODE_BREAKS_COMPILE"), Result);
        return true;
    }
    int32 Removed = 0;
    int32 Kept = 0;
    {
        const FMcpHoldMarks Hold(*Blueprint);
        for (FGraphPlan& Plan : Plans)
        {
            Kept += Plan.Kept;
            for (UEdGraphNode* Node : Plan.Old)
            {
                FBlueprintEditorUtils::RemoveNode(Blueprint, Node, /*bDontRecompile=*/true);
                ++Removed;
            }
        }
    }
    // Taking the old bodies out marks the Blueprint changed (Hold does at its end), yet the compile above ran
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
    if (Taken.Num() > 0)
    {
        McpHandlerUtils::AppendWarning(Result, FString::Join(Taken, TEXT(", ")) + TEXT(" by now, and was taken so: values are numbered anew each time the code is read."));
    }
    if (const FString Lost = ParentsCutOff(Blueprint, Overridden); !Lost.IsEmpty())
    {
        McpHandlerUtils::AppendWarning(Result, Lost);
    }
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
