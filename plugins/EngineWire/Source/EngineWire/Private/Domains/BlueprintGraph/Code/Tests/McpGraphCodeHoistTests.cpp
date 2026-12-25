#include "Domains/BlueprintGraph/Code/McpGraphCode.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeHoistTest, "EngineWire.BlueprintGraph.Code.Hoist", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpGraphCode
{
namespace
{
FPin Pin(const TCHAR* Name, bool bExec)
{
    FPin Out;
    Out.Name = Name;
    Out.bExec = bExec;
    return Out;
}

void Link(FGraph& Graph, int32 From, int32 OutAt, int32 To, int32 InAt)
{
    Graph.Nodes[From].Outs[OutAt].Links.Add(FPinRef{To, InAt});
    Graph.Nodes[To].Ins[InAt].Links.Add(FPinRef{From, OutAt});
}

int32 Add(FGraph& Graph, const TCHAR* TypeId, TArray<FPin> Ins, TArray<FPin> Outs)
{
    FNode& Node = Graph.Nodes.AddDefaulted_GetRef();
    Node.TypeId = TypeId;
    Node.Id = FString::Printf(TEXT("n%d"), Graph.Nodes.Num());
    Node.Guid = FString::Printf(TEXT("%08d"), Graph.Nodes.Num());
    Node.Ins = MoveTemp(Ins);
    Node.Outs = MoveTemp(Outs);
    return Graph.Nodes.Num() - 1;
}

// After the exec output From of node At, two prints in a row that both print the first output of Value; then the whole read.
FString ReadTwice(FGraph& Graph, int32 At, int32 From, int32 Value)
{
    for (int32 Each = 0; Each < 2; ++Each)
    {
        const int32 Print = Add(Graph, TEXT("Development|PrintString"), {Pin(TEXT("execute"), true), Pin(TEXT("InString"), false)}, {Pin(TEXT("then"), true)});
        Link(Graph, At, From, Print, 0);
        Link(Graph, Value, 0, Print, 1);
        At = Print;
        From = 0;
    }
    TSet<int32> Placed;
    TArray<FString> Warnings;
    return Decompile(Graph, Placed, Warnings);
}

// An event, then two prints of one pure value: a location, or a cast.
FString ReadShared(bool bCast)
{
    FGraph Graph;
    const int32 Event = Add(Graph, TEXT("AddEvent|Foo"), {}, {Pin(TEXT("then"), true)});
    const int32 Value = Add(Graph, bCast ? TEXT("Utilities|Casting|CastToCharacter") : TEXT("Transformation|GetActorLocation"), {}, {Pin(TEXT("ReturnValue"), false)});
    Graph.Nodes[Value].bCast = bCast;
    return ReadTwice(Graph, Event, 0, Value);
}

// An event, then a node that runs and has an output, and two prints of a pure value of that output: in the body of a loop over
// 0 to 4 for its counter, after a call for its answer.
FString ReadOfWhatRuns(bool bLoop)
{
    FGraph Graph;
    const int32 Event = Add(Graph, TEXT("AddEvent|Foo"), {}, {Pin(TEXT("then"), true)});
    TArray<FPin> Ins = {Pin(TEXT("execute"), true)};
    if (bLoop)
    {
        Ins.Append({Pin(TEXT("FirstIndex"), false), Pin(TEXT("LastIndex"), false)});
        Ins[1].Value = TEXT("0");
        Ins[2].Value = TEXT("4");
    }
    const int32 Runs = Add(Graph, bLoop ? TEXT("Utilities|FlowControl|ForLoop") : TEXT("Game|SpawnActorfromClass"), Ins, {Pin(bLoop ? TEXT("LoopBody") : TEXT("then"), true), Pin(bLoop ? TEXT("Index") : TEXT("ReturnValue"), false)});
    Graph.Nodes[Runs].Kind = bLoop ? EKind::ForLoop : EKind::Call;
    const int32 Value = Add(Graph, bLoop ? TEXT("Math|Conversions|ToFloat(Integer)") : TEXT("Transformation|GetActorLocation"), {Pin(TEXT("In"), false)}, {Pin(TEXT("ReturnValue"), false)});
    Link(Graph, Event, 0, Runs, 0);
    Link(Graph, Runs, 1, Value, 0);
    return ReadTwice(Graph, Runs, 0, Value);
}
} // namespace
} // namespace McpGraphCode

// A pure value two statements read is bound once at the top; a pure cast stays inline at each read, since a bind is
// written back as a cast that runs in the flow and stops it when the cast fails.
bool FMcpGraphCodeHoistTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    const FString Hoisted = ReadShared(false);
    TestTrue(TEXT("a pure value read twice is bound once"), Hoisted.Contains(TEXT("(bind _returnvalue (Transformation|GetActorLocation))")) && Hoisted.Contains(TEXT("pure, runs at each read")));
    const FString Inline = ReadShared(true);
    const int32 FirstCast = Inline.Find(TEXT("CastToCharacter"));
    TestTrue(TEXT("a pure cast read twice stays inline at both reads"),
             !Inline.Contains(TEXT("(bind")) && Inline.Contains(TEXT("(Development|PrintString (Utilities|Casting|CastToCharacter))")) &&
                 FirstCast != Inline.Find(TEXT("CastToCharacter"), ESearchCase::IgnoreCase, ESearchDir::FromEnd));
    TArray<FSExpr> Forms;
    FString Error;
    TestTrue(FString::Printf(TEXT("the inline read parses (%s)"), *Error), ParseSExpr(Inline, Forms, Error) && Forms.Num() == 1);
    // Above what runs, the value printed the loop, or the call, a second time as its argument.
    TestEqual(TEXT("a value of a loop's counter is bound inside the loop"), ReadOfWhatRuns(true),
              FString(TEXT("(event Foo  ; n1\n  (for _index (range 5)  ; n2\n    (bind _returnvalue (Math|Conversions|ToFloat(Integer) _index))  ; n3 pure, runs at each read\n")
                      TEXT("    (Development|PrintString _returnvalue)  ; n4\n    (Development|PrintString _returnvalue)))  ; n5\n")));
    TestEqual(TEXT("one of what a call answered is worked out at each read, after the call"), ReadOfWhatRuns(false),
              FString(TEXT("(event Foo  ; n1\n  (bind _returnvalue (Game|SpawnActorfromClass))  ; n2\n  (Development|PrintString (Transformation|GetActorLocation _returnvalue))  ; n4\n")
                      TEXT("  (Development|PrintString (Transformation|GetActorLocation _returnvalue)))  ; n5\n")));
    return true;
}
#endif
