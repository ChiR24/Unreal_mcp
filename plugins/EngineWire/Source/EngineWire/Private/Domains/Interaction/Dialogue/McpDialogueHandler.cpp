// Copyright (c) 2025 EngineWire Contributors
//
// manage_interaction verify_dialogue (McpDialogueHandler.h): the nodes read, the graph checked, the reply.

#include "Domains/Interaction/Dialogue/McpDialogueHandler.h"

#include "Domains/Interaction/Dialogue/McpDialogueGraph.h"
#include "EngineWireSubsystem.h"
#include "Foundation/Data/McpTableFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"

namespace McpDialogue
{
namespace
{
int32 FlagOf(TArray<FString>& Flags, const FString& Name)
{
    const int32 Known = Flags.IndexOfByPredicate([&Name](const FString& Flag) { return Flag.Equals(Name, ESearchCase::IgnoreCase); });
    return Known != INDEX_NONE ? Known : Flags.Add(Name);
}

TArray<int32> FlagsOf(TArray<FString>& Flags, const TArray<FString>& Names)
{
    TArray<int32> Out;
    for (const FString& Name : Names)
    {
        Out.AddUnique(FlagOf(Flags, Name));
    }
    return Out;
}

TArray<TSharedPtr<FJsonValue>> PlayOf(const McpDialogueGraph::FProblem& Problem, const TArray<McpDialogueGraph::FStep>& Steps)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const McpDialogueGraph::FStep& Step : Steps)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        if (Step.Choice == INDEX_NONE)
        {
            Row->SetStringField(TEXT("assume"), Problem.Flags[Step.Flag]);
        }
        else
        {
            const McpDialogueGraph::FChoice& Choice = Problem.Nodes[Step.Node].Choices[Step.Choice];
            Row->SetStringField(TEXT("node"), Problem.Nodes[Step.Node].Id);
            Row->SetNumberField(TEXT("choice"), Step.Choice);
            Row->SetStringField(TEXT("text"), Choice.Text);
        }
        Out.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Out;
}

TArray<TSharedPtr<FJsonValue>> NodeIds(const McpDialogueGraph::FProblem& Problem, const TArray<int32>& Nodes)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const int32 Node : Nodes)
    {
        Out.Add(MakeShared<FJsonValueString>(Problem.Nodes[Node].Id));
    }
    return Out;
}

bool Read(const TSharedPtr<FJsonObject>& Payload, McpDialogueGraph::FProblem& Problem, FString& OutMessage, FString& OutCode)
{
    TArray<TSharedPtr<FJsonObject>> Items;
    if (!McpTableFields::ItemsFrom(Payload, TEXT("nodes"), Items, OutMessage, OutCode))
    {
        return false;
    }
    for (const TSharedPtr<FJsonObject>& Item : Items)
    {
        McpDialogueGraph::FNode& Node = Problem.Nodes.AddDefaulted_GetRef();
        Node.Id = McpTableFields::GetText(Item, TEXT("id"));
        Node.Id = Node.Id.IsEmpty() ? McpTableFields::GetText(Item, TEXT("name")) : Node.Id;
        Node.Speaker = McpTableFields::GetText(Item, TEXT("speaker"));
        Node.Line = McpTableFields::GetText(Item, TEXT("line"));
        const TSharedPtr<FJsonValue> End = McpTableFields::Get(Item, TEXT("end"));
        Node.bEnd = End.IsValid() && End->Type == EJson::Boolean && End->AsBool();
        // A choice names its next node by id, and "end" (or no next) ends the conversation: every id is needed, once.
        const bool bTaken = Problem.Nodes.ContainsByPredicate([&Node](const McpDialogueGraph::FNode& Other) { return &Other != &Node && Other.Id.Equals(Node.Id, ESearchCase::IgnoreCase); });
        if (Node.Id.IsEmpty() || Node.Id.Equals(TEXT("end"), ESearchCase::IgnoreCase) || bTaken)
        {
            OutMessage = Node.Id.IsEmpty() ? FString::Printf(TEXT("Node %d has no id: give each node an id."), Problem.Nodes.Num() - 1)
                : bTaken ? FString::Printf(TEXT("Two nodes have the id %s: give each node its own id."), *Node.Id)
                         : FString(TEXT("A node cannot have the id end: a choice whose next is end ends the conversation."));
            OutCode = TEXT("INVALID_ARGUMENT");
            return false;
        }
    }
    // Choices name their next node by id: read them once every node is known.
    for (int32 Index = 0; Index < Items.Num(); ++Index)
    {
        const TSharedPtr<FJsonValue> Choices = McpTableFields::Get(Items[Index], TEXT("choices"));
        const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
        if (!Choices.IsValid() || !Choices->TryGetArray(Array) || !Array)
        {
            continue;
        }
        for (const TSharedPtr<FJsonValue>& Value : *Array)
        {
            const TSharedPtr<FJsonObject>* Object = nullptr;
            if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object)
            {
                continue;
            }
            McpDialogueGraph::FChoice& Choice = Problem.Nodes[Index].Choices.AddDefaulted_GetRef();
            Choice.Text = McpTableFields::GetText(*Object, TEXT("text"));
            Choice.Requires = FlagsOf(Problem.Flags, McpTableFields::GetList(*Object, TEXT("requires")));
            Choice.Forbids = FlagsOf(Problem.Flags, McpTableFields::GetList(*Object, TEXT("forbids")));
            Choice.Sets = FlagsOf(Problem.Flags, McpTableFields::GetList(*Object, TEXT("sets")));
            Choice.Clears = FlagsOf(Problem.Flags, McpTableFields::GetList(*Object, TEXT("clears")));
            const FString Next = McpTableFields::GetText(*Object, TEXT("next"));
            const bool bEnds = Next.IsEmpty() || Next.Equals(TEXT("end"), ESearchCase::IgnoreCase);
            Choice.Next = bEnds ? INDEX_NONE : Problem.Nodes.IndexOfByPredicate([&Next](const McpDialogueGraph::FNode& Node) { return Node.Id.Equals(Next, ESearchCase::IgnoreCase); });
            if (!bEnds && Choice.Next == INDEX_NONE)
            {
                OutMessage = FString::Printf(TEXT("A choice of node %s leads to %s, which is no node (give a node id, or end)."), *Problem.Nodes[Index].Id, *Next);
                OutCode = TEXT("INVALID_ARGUMENT");
                return false;
            }
        }
    }
    const FString Start = McpTableFields::GetText(Payload, TEXT("startNode"));
    Problem.Start = Start.IsEmpty() ? 0 : Problem.Nodes.IndexOfByPredicate([&Start](const McpDialogueGraph::FNode& Node) { return Node.Id.Equals(Start, ESearchCase::IgnoreCase); });
    if (Problem.Nodes.Num() == 0 || Problem.Nodes.Num() > 2000 || Problem.Start == INDEX_NONE)
    {
        OutMessage = Problem.Start == INDEX_NONE ? FString::Printf(TEXT("startNode %s is no node."), *Start)
                                                 : FString::Printf(TEXT("%d nodes: give 1 to 2000."), Problem.Nodes.Num());
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    Problem.StartFlags = FlagsOf(Problem.Flags, McpHandlerUtils::GetStringArrayField(Payload, TEXT("startFlags")));
    Problem.FreeFlags = FlagsOf(Problem.Flags, McpHandlerUtils::GetStringArrayField(Payload, TEXT("freeFlags")));
    double MaxStates = 1000000.0;
    Payload->TryGetNumberField(TEXT("maxStates"), MaxStates);
    Problem.MaxStates = int32(FMath::Clamp(MaxStates, 1000.0, 4000000.0));
    return true;
}
} // namespace

bool Verify(const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage, FString& OutCode)
{
    const double Began = FPlatformTime::Seconds();
    McpDialogueGraph::FProblem Problem;
    if (!Read(Payload, Problem, OutMessage, OutCode))
    {
        return false;
    }
    const McpDialogueGraph::FResult Result = McpDialogueGraph::Check(Problem);
    if (!Result.Error.IsEmpty())
    {
        OutMessage = Result.Error;
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    double MaxLine = 0.0;
    Payload->TryGetNumberField(TEXT("maxLineChars"), MaxLine);
    TArray<TSharedPtr<FJsonValue>> Long;
    for (const McpDialogueGraph::FNode& Node : Problem.Nodes)
    {
        if (MaxLine > 0.0 && Node.Line.Len() > int32(MaxLine))
        {
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("node"), Node.Id);
            Row->SetNumberField(TEXT("chars"), Node.Line.Len());
            Long.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    OutResult = MakeShared<FJsonObject>();
    const bool bProblem = Result.Unreached.Num() > 0 || Result.DeadEnds > 0 || Result.bTrap || Long.Num() > 0;
    OutResult->SetStringField(TEXT("verdict"), !Result.bExhausted ? TEXT("inconclusive") : bProblem ? TEXT("issues") : TEXT("sound"));
    OutResult->SetArrayField(TEXT("unreached"), NodeIds(Problem, Result.Unreached));
    OutResult->SetNumberField(TEXT("deadEnds"), Result.DeadEnds);
    if (Result.DeadEnds > 0)
    {
        OutResult->SetStringField(TEXT("deadEndNode"), Problem.Nodes[Result.DeadEndNode].Id);
        OutResult->SetArrayField(TEXT("deadEndPlay"), PlayOf(Problem, Result.DeadEnd));
    }
    if (Result.bTrap)
    {
        OutResult->SetArrayField(TEXT("trapPlay"), PlayOf(Problem, Result.Trap));
    }
    OutResult->SetArrayField(TEXT("endings"), NodeIds(Problem, Result.Endings));
    OutResult->SetArrayField(TEXT("unreachedEndings"), NodeIds(Problem, Result.UnreachedEndings));
    OutResult->SetArrayField(TEXT("longLines"), Long);
    OutResult->SetNumberField(TEXT("nodes"), Problem.Nodes.Num());
    OutResult->SetNumberField(TEXT("flags"), Problem.Flags.Num());
    OutResult->SetNumberField(TEXT("states"), Result.States);
    OutResult->SetBoolField(TEXT("exhausted"), Result.bExhausted);
    OutResult->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    OutMessage = !Result.bExhausted
        ? FString::Printf(TEXT("Inconclusive: the search stopped at %d states."), Result.States)
        : FString::Printf(TEXT("%d node(s) unreached, %d dead end(s), %s, %d of %d ending(s) reached, %d line(s) over the cap."),
                          Result.Unreached.Num(), Result.DeadEnds, Result.bTrap ? TEXT("a loop the player cannot leave") : TEXT("no trap"),
                          Result.Endings.Num(), Result.Endings.Num() + Result.UnreachedEndings.Num(), Long.Num());
    return true;
}

bool HandleDialogueAction(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction,
                          const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (SubAction != TEXT("verify_dialogue"))
    {
        return false;
    }
    TSharedPtr<FJsonObject> Result;
    FString Message;
    FString Code;
    if (!Verify(Payload, Result, Message, Code))
    {
        Bridge->SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    }
    Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}
} // namespace McpDialogue
