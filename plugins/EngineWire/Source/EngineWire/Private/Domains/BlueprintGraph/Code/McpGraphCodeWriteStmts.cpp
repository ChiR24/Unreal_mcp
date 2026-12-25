#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Algo/AllOf.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_FunctionResult.h"

namespace McpGraphCode
{
namespace Write
{
bool IsHead(const FSExpr& Form, const TCHAR* Word)
{
    return Form.Type == FSExpr::EType::List && Form.Items.Num() > 0 && Form.Items[0].Type == FSExpr::EType::Symbol &&
           Form.Items[0].Text.Equals(Word, ESearchCase::CaseSensitive);
}

// A form's body starts from its entry's exec output. An entry with named exec outputs and no then (an Enhanced Input
// action event: Started, Triggered...) takes a body of (:Pin ...) cases, one per output, as read_graph_as_code prints it;
// such a body read empty and could not be written back.
bool FTranspiler::EntryBody(UEdGraphNode* Entry, const FSExpr& Form, int32 Start, const FBindings& Bindings)
{
    const TArray<FSExpr> Body(Form.Items.GetData() + Start, Form.Items.Num() - Start);
    const bool bCases = Body.Num() > 0 && !ExecPin(Entry, false, TEXT("then")) && Algo::AllOf(Body, [](const FSExpr& Each)
        { return Each.Type == FSExpr::EType::List && Each.Items.Num() > 0 && Each.Items[0].Text.StartsWith(TEXT(":")); });
    for (int32 At = 0; At < (bCases ? Body.Num() : 1); ++At)
    {
        const FString PinName = bCases ? Body[At].Items[0].Text.Mid(1) : FString();
        UEdGraphPin* Exec = ExecPin(Entry, false, PinName);
        if (!Exec)
        {
            return Fail(FString::Printf(TEXT("%s has no exec output %s to start a body from."), *FormName(Form), *PinName));
        }
        if (bCases && !FreeCase(Exec))
        {
            return false;
        }
        Graph->GetSchema()->BreakPinLinks(*Exec, true);
        FFlow Flow{{Exec}, nullptr};
        TagForExec.Reset();
        if (!(bCases ? Stmts(Body[At].Items, 1, Bindings, Flow) : Stmts(Form.Items, Start, Bindings, Flow)))
        {
            return false;
        }
    }
    return true;
}

bool FTranspiler::FreeCase(const UEdGraphPin* Exec)
{
    bool bTaken = false;
    CasePins.Add(Exec, &bTaken);
    return !bTaken || Fail(FString::Printf(TEXT("(:%s ...) is written twice, and one body runs from it: put the two into one."), *Exec->PinName.ToString()));
}

// Epic's _process_stmts: statement by statement, each wired from where the last left the flow; code after a statement
// that ends the flow (a return, a call with continuations) is refused. After a switch, or an (if) with a side that ends in
// one, it goes on from every case: it ran for the other side alone, without a word. A (goto) there is what the reader prints
// for the other side, and takes that side alone.
bool FTranspiler::Stmts(const TArray<FSExpr>& Body, int32 From, FBindings Bindings, FFlow& Flow)
{
    bool bFlowing = false;
    for (int32 At = From; At < Body.Num(); ++At)
    {
        const FSExpr& Statement = Body[At];
        Line = Statement.Line > 0 ? Statement.Line : Line;
        if (Statement.Type == FSExpr::EType::Symbol && Statement.Text == TEXT("_"))
        {
            continue; // an empty body, as the reader prints one
        }
        if (Statement.Type != FSExpr::EType::List || Statement.Items.Num() == 0)
        {
            return Fail(FString::Printf(TEXT("A statement is a list, got: %s"), *Statement.Text));
        }
        if (!IsHead(Statement, TEXT("goto")) || (At > From && !IsHead(Body[At - 1], TEXT("if"))))
        {
            if (Flow.bInCases)
            {
                return Fail(TEXT("This would not run after every path before it: one ends in a node with (:Pin ...) cases, and its flow goes on "
                                 "inside them. Write it in the case it belongs to, and on the other path."));
            }
            Flow.Pending.Append(Flow.Cases);
        }
        Flow.Cases.Reset();
        Flow.bInCases = false;
        bFlowing |= Flow.Pending.Num() > 0;
        TagForExec = Statement.Tag;
        StatementTag = Statement.Tag;
        if (!Stmt(Statement, Bindings, Flow))
        {
            return false;
        }
        TagForExec.Reset();
        StatementTag.Reset();
        const bool bPrinted = At + 1 < Body.Num() && IsHead(Statement, TEXT("if")) && IsHead(Body[At + 1], TEXT("goto"));
        if (bFlowing && Flow.Pending.Num() == 0 && Flow.Cases.Num() == 0 && At + 1 < Body.Num() && !bPrinted)
        {
            Line = Body[At + 1].Line > 0 ? Body[At + 1].Line : Line;
            return Fail(TEXT("Unreachable code after a branch, return or continuation."));
        }
    }
    return true;
}

bool FTranspiler::Stmt(const FSExpr& Statement, FBindings& Bindings, FFlow& Flow)
{
    if (IsHead(Statement, TEXT("bind")))
    {
        return Bind(Statement, Bindings, Flow);
    }
    if (IsHead(Statement, TEXT("return")))
    {
        return Return(Statement, Bindings, Flow);
    }
    if (IsHead(Statement, TEXT("if")))
    {
        return If(Statement, Bindings, Flow);
    }
    if (IsHead(Statement, TEXT("for")))
    {
        return For(Statement, Bindings, Flow);
    }
    if (IsHead(Statement, TEXT("while")))
    {
        return While(Statement, Bindings, Flow);
    }
    if (IsHead(Statement, TEXT("switch")))
    {
        return Switch(Statement, Bindings, Flow);
    }
    if (IsHead(Statement, TEXT("break")))
    {
        if (!Flow.BreakPin)
        {
            return Fail(TEXT("(break) outside a loop it can break."));
        }
        for (UEdGraphPin* Out : Flow.Pending)
        {
            if (!Connect(Out, Flow.BreakPin))
            {
                return false;
            }
        }
        Flow.Pending.Reset();
        return true;
    }
    if (IsHead(Statement, TEXT("continue")))
    {
        Flow.Pending.Reset(); // this pass of the loop ends here
        return true;
    }
    if (IsHead(Statement, TEXT("goto")))
    {
        // Wired once every form ran: the statement it names may come later in the text.
        if (Statement.Items.Num() < 2)
        {
            return Fail(TEXT("(goto id) names the statement to go on at, by the id its comment carries."));
        }
        Gotos.Add(FGoto{Flow.Pending, Statement.Items[1].Text, Statement.Items.Num() > 2 ? Statement.Items[2].Text : FString(), Line});
        Flow.Pending.Reset();
        return true;
    }
    if (IsHead(Statement, TEXT("elif")) || IsHead(Statement, TEXT("else")))
    {
        return Fail(TEXT("(elif ...) and (else ...) go last inside an (if) or (elif), as its other branch."));
    }
    return CallNode(Statement, Bindings, Flow, {}) != nullptr;
}

// Epic's _process_bind, plus (bind (a b) (Call ...) (:Out ...)) with continuations, which the reader prints for a
// node whose outputs past the first are read; _ holds a place without a name.
bool FTranspiler::Bind(const FSExpr& Statement, FBindings& Bindings, FFlow& Flow)
{
    if (Statement.Items.Num() < 3)
    {
        return Fail(TEXT("(bind) needs a target and an expression."));
    }
    // (bind hit ok (Trace ...)): several names with no list of their own around them, which can mean nothing else.
    const int32 Last = Statement.Items.Num() - 1;
    if (Last > 2 && Statement.Items[Last].Type == FSExpr::EType::List &&
        Algo::AllOf(MakeArrayView(Statement.Items).Slice(1, Last - 1), [](const FSExpr& Name) { return Name.Type == FSExpr::EType::Symbol; }))
    {
        FSExpr Named = Statement;
        Named.Items = {Statement.Items[0], FSExpr(), Statement.Items[Last]};
        Named.Items[1].Items.Append(Statement.Items.GetData() + 1, Last - 1);
        return Bind(Named, Bindings, Flow);
    }
    const FSExpr& Target = Statement.Items[1];
    const FSExpr& Value = Statement.Items[2];
    TArray<FString> Names;
    for (const FSExpr& Name : Target.Type == FSExpr::EType::List ? Target.Items : TArray<FSExpr>{Target})
    {
        if (Name.Text != TEXT("_") && Bindings.Contains(Name.Text))
        {
            return Fail(FString::Printf(TEXT("(bind) cannot bind %s again: a name is bound once."), *Name.Text));
        }
        Names.Add(Name.Text);
    }
    if (Statement.Items.Num() > 3 || Target.Type == FSExpr::EType::List)
    {
        if (Value.Type != FSExpr::EType::List)
        {
            return Fail(TEXT("A bind of several names, or with continuations, takes a node call."));
        }
        FSExpr Call = Value;
        Call.Items.Append(Statement.Items.GetData() + 3, Statement.Items.Num() - 3);
        UEdGraphNode* Node = CallNode(Call, Bindings, Flow, Names);
        const TArray<UEdGraphPin*> Outs = DataPins(Node, false);
        if (Node && Names.Num() > Outs.Num())
        {
            return Fail(FString::Printf(TEXT("%d name(s) for %d output(s)."), Names.Num(), Outs.Num()));
        }
        for (int32 At = 0; Node && Statement.Items.Num() == 3 && At < Names.Num(); ++At)
        {
            if (Names[At] != TEXT("_"))
            {
                Bindings.Add(Names[At], Outs[At]);
            }
        }
        return Node != nullptr;
    }
    UEdGraphPin* Out = nullptr;
    BoundValue = &Value;
    if (!Expr(Value, Bindings, Flow, Out))
    {
        return false;
    }
    if (!Out && Value.Type != FSExpr::EType::List && Value.Type != FSExpr::EType::Symbol)
    {
        // A value under a name, as a Make Literal node that two nodes read is printed: refused, no edit of an event that has
        // one was taken, for a line its caller had not touched.
        Out = MakeLiteral(Value);
    }
    if (!Out)
    {
        return Error.IsEmpty() ? Fail(FString::Printf(TEXT("(bind %s ...) needs a node call with an output, or a value."), *Names[0])) : false;
    }
    Bindings.Add(Names[0], Out);
    return true;
}

// Epic's _process_return: a new return node per (return) in a function; in an event graph the flow just ends.
bool FTranspiler::Return(const FSExpr& Statement, const FBindings& Bindings, FFlow& Flow)
{
    const bool bFunction = Graph->Nodes.ContainsByPredicate([](const UEdGraphNode* Node) { return Node && Node->IsA<UK2Node_FunctionResult>(); });
    if (!bFunction && Statement.Items.Num() > 1)
    {
        return Fail(TEXT("(return value) needs a function with return values; this graph has none."));
    }
    if (!bFunction)
    {
        Flow.Pending.Reset();
        return true;
    }
    UEdGraphNode* Node = Create(TEXT("|AddReturnNode..."));
    if (!Node)
    {
        return false;
    }
    WireExec(Node, Flow);
    Flow.Pending.Reset();
    const TArray<UEdGraphPin*> Ins = DataPins(Node, true);
    if (Statement.Items.Num() - 1 > Ins.Num())
    {
        return Fail(FString::Printf(TEXT("(return) has %d value(s) for %d return pin(s)."), Statement.Items.Num() - 1, Ins.Num()));
    }
    for (int32 At = 1; At < Statement.Items.Num(); ++At)
    {
        if (!WireArg(Statement.Items[At], Ins[At - 1], Bindings, Flow))
        {
            return false;
        }
    }
    return true;
}
} // namespace Write
} // namespace McpGraphCode
