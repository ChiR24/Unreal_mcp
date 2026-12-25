#include "Domains/BlueprintGraph/Code/McpGraphCodeEmit.h"

namespace McpGraphCode
{
namespace Emit
{
bool RunsInFlow(const FNode& Node)
{
    const auto IsExec = [](const FPin& Each) { return Each.bExec; };
    return Node.Ins.ContainsByPredicate(IsExec) || Node.Outs.ContainsByPredicate(IsExec);
}

void FDecompiler::WalkPure(const FPin& Pin, TSet<FKey>& Seen) const
{
    bool bHalted = false;
    const FPinRef From = Pin.Links.Num() > 0 ? FollowDataKnots(Pin.Links[0], bHalted) : FPinRef();
    if (From.Node == INDEX_NONE || bHalted || RunsInFlow(Graph.Nodes[From.Node]) || Seen.Contains(FKey(From.Node, From.Pin)))
    {
        return;
    }
    Seen.Add(FKey(From.Node, From.Pin));
    for (const FPin* In : DataIns(Graph.Nodes[From.Node]))
    {
        WalkPure(*In, Seen);
    }
}

// How many of the nodes that run from From on read each pure output. One printed already is a (goto) here, and reads nothing.
TMap<FKey, int32> FDecompiler::PureReads(int32 From) const
{
    TArray<int32> Queue = {From};
    TSet<int32> Seen;
    TMap<FKey, int32> Readers;
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 At = Queue[Head];
        if (Seen.Contains(At) || Visited.Contains(At))
        {
            continue;
        }
        Seen.Add(At);
        TSet<FKey> Keys;
        for (const FPin* In : DataIns(Graph.Nodes[At]))
        {
            WalkPure(*In, Keys);
        }
        for (const FKey& Key : Keys)
        {
            ++Readers.FindOrAdd(Key);
        }
        for (const FPin& Pin : Graph.Nodes[At].Outs)
        {
            if (Pin.bExec && Pin.Links.Num() > 0)
            {
                Queue.Add(Pin.Links[0].Node);
            }
        }
    }
    return Readers;
}

// Dependencies before dependents, starting in GUID order so two reads of one graph print the same text.
TArray<FKey> FDecompiler::SortHoisted(const TSet<FKey>& Keys) const
{
    TArray<FKey> Starts = Keys.Array();
    Starts.Sort([this](const FKey& A, const FKey& B)
    {
        const int32 Order = Graph.Nodes[A.Key].Guid.Compare(Graph.Nodes[B.Key].Guid, ESearchCase::CaseSensitive);
        return Order != 0 ? Order < 0 : A.Value < B.Value;
    });
    TArray<FKey> Sorted;
    TSet<FKey> Entered;
    TSet<FKey> Done;
    for (const FKey& Start : Starts)
    {
        TArray<TPair<FKey, bool>> Stack = {TPair<FKey, bool>(Start, false)};
        while (Stack.Num() > 0)
        {
            const TPair<FKey, bool> Top = Stack.Pop();
            if (Top.Value && !Done.Contains(Top.Key))
            {
                Done.Add(Top.Key);
                Sorted.Add(Top.Key);
            }
            if (Top.Value || Entered.Contains(Top.Key))
            {
                continue;
            }
            Entered.Add(Top.Key);
            Stack.Add(TPair<FKey, bool>(Top.Key, true));
            for (const FPin* In : DataIns(Graph.Nodes[Top.Key.Key]))
            {
                bool bHalted = false;
                const FPinRef Dep = In->Links.Num() > 0 ? FollowDataKnots(In->Links[0], bHalted) : FPinRef();
                const FKey DepKey(Dep.Node, Dep.Pin);
                if (Dep.Node != INDEX_NONE && !bHalted && Keys.Contains(DepKey) && !Entered.Contains(DepKey))
                {
                    Stack.Add(TPair<FKey, bool>(DepKey, false));
                }
            }
        }
    }
    return Sorted;
}

// The pure values that two or more of the nodes From leads to read, each bound once; Blueprint still works them out again at
// each read. What comes from a loop's counter, or from what a call answered, waits until that has a name: bound above the
// loop, as in Epic's reader, it printed the loop a second time, as an argument, and no edit of that event was taken.
void FDecompiler::Hoist(int32 From, FState& State)
{
    const TMap<FKey, int32> Reads = PureReads(From);
    TSet<FKey> Keys;
    Reads.GetKeys(Keys);
    TSet<int32> Later;
    for (const FKey& Key : SortHoisted(Keys))
    {
        const FNode& Node = Graph.Nodes[Key.Key];
        const bool bLater = DataIns(Node).ContainsByPredicate([this, &State, &Later](const FPin* In)
        {
            bool bHalted = false;
            const FPinRef Of = In->Links.Num() > 0 ? FollowDataKnots(In->Links[0], bHalted) : FPinRef();
            return Of.Node != INDEX_NONE && !bHalted && !State.Bindings.Contains(FKey(Of.Node, Of.Pin)) && (Later.Contains(Of.Node) || RunsInFlow(Graph.Nodes[Of.Node]));
        });
        if (bLater)
        {
            Later.Add(Key.Key);
        }
        // A pure cast stays inline at each read: (bind name (CastTo...)) is written back as a cast that runs in the flow and
        // stops it when the cast fails, so a hoisted one would not survive a round trip through write_graph_from_code.
        else if (Reads[Key] > 1 && !Node.bCast && !State.Bindings.Contains(Key))
        {
            const FString Var = AllocName(Node.Outs[Key.Value].Name, State.Bindings);
            const FString Value = Source(Key.Key, Key.Value, State.Bindings);
            State.Bindings.Add(Key, Var);
            State.Lines.Add(FForm{FString::Printf(TEXT("%s(bind %s %s"), *State.Pad(), *Var, *Value), Node.Id + TEXT(" pure, runs at each read"), {}, 1});
        }
    }
}

FString FDecompiler::Run(TSet<int32>& OutPlaced, TArray<FString>& OutWarnings)
{
    // Entries: nodes the flow starts from (an exec output, no exec input), top to bottom, then by GUID.
    TArray<int32> Entries;
    const auto HasExec = [](const TArray<FPin>& Pins) { return Pins.ContainsByPredicate([](const FPin& Pin) { return Pin.bExec; }); };
    for (int32 At = 0; At < Graph.Nodes.Num(); ++At)
    {
        if (IsEntry(Graph.Nodes[At]))
        {
            Entries.Add(At);
        }
    }
    Entries.StableSort([this](int32 A, int32 B)
    {
        const FNode& Left = Graph.Nodes[A];
        const FNode& Right = Graph.Nodes[B];
        return Left.Y != Right.Y ? Left.Y < Right.Y : Left.Guid.Compare(Right.Guid, ESearchCase::CaseSensitive) < 0;
    });

    // An output of a node that runs (exec in and out) and is read elsewhere gets a name where the node runs.
    TArray<int32> Queue = Entries;
    TSet<int32> Seen;
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 At = Queue[Head];
        if (Seen.Contains(At))
        {
            continue;
        }
        Seen.Add(At);
        const FNode& Node = Graph.Nodes[At];
        const bool bRuns = HasExec(Node.Ins) && HasExec(Node.Outs);
        for (int32 Out = 0; Out < Node.Outs.Num(); ++Out)
        {
            const FPin& Pin = Node.Outs[Out];
            if (bRuns && IsDataOut(Pin) && Pin.Links.Num() > 0)
            {
                Needed.Add(FKey(At, Out));
            }
            if (Pin.bExec && Pin.Links.Num() > 0)
            {
                Queue.Add(Pin.Links[0].Node);
            }
        }
    }

    TArray<FLine> Lines;
    for (const int32 Entry : Entries)
    {
        const FNode& Node = Graph.Nodes[Entry];
        Visited.Add(Entry);
        Placed.Add(Entry);
        const bool bEvent = Node.TypeId.StartsWith(TEXT("AddEvent|"), ESearchCase::CaseSensitive);
        const FString Name = EntryName(Node.TypeId);
        TArray<FString> Params;
        FBindings Bindings;
        for (int32 Out = 0; Out < Node.Outs.Num(); ++Out)
        {
            if (IsDataOut(Node.Outs[Out]))
            {
                Params.Add(Node.Outs[Out].Name);
                Bindings.Add(FKey(Entry, Out), Node.Outs[Out].Name);
            }
        }
        const FString ParamList = TEXT("(") + FString::Join(Params, TEXT(" ")) + TEXT(")");
        const bool bFunction = Node.TypeId.StartsWith(TEXT("|"), ESearchCase::CaseSensitive) && !bEvent;
        Lines.Add({bFunction ? FString::Printf(TEXT("(fn %s %s"), *Name, *ParamList)
                             : Params.Num() > 0 ? FString::Printf(TEXT("(event %s %s"), *Name, *ParamList) : TEXT("(event ") + Name,
                   Node.Id});
        FState State{Bindings, 1, {}};
        const FPinRef Then = FollowExec(Node, TEXT("then"));
        if (Then.Node != INDEX_NONE)
        {
            Hoist(Then.Node, State);
            Stmts(Then, State);
        }
        // An entry with named exec outputs and no then (an Enhanced Input action event: Started, Triggered...) prints one
        // (:Pin ...) per wired output, as a call with continuations does; its body read empty.
        else if (!FindPinNamed(Node.Outs, TEXT("then")))
        {
            State.Lines = Continuations(Entry, FState{Bindings, 0, {}});
        }
        for (const FForm& Form : State.Lines)
        {
            Form.Render(Lines);
        }
        Lines.Last().Text += TEXT(")");
        Lines.Add({});
    }
    OutPlaced.Append(Placed);
    OutWarnings.Append(Warnings);
    TArray<FString> Text;
    for (const FLine& Line : Lines)
    {
        const bool bCommentOnly = Line.Text.TrimEnd().IsEmpty();
        Text.Add(Line.Tag.IsEmpty() ? Line.Text : Line.Text + (bCommentOnly ? TEXT("; ") : TEXT("  ; ")) + Line.Tag);
    }
    return FString::Join(Text, TEXT("\n"));
}
} // namespace Emit

FString Decompile(const FGraph& Graph, TSet<int32>& OutPlaced, TArray<FString>& OutWarnings)
{
    Emit::FDecompiler Decompiler(Graph);
    return Decompiler.Run(OutPlaced, OutWarnings);
}
} // namespace McpGraphCode
