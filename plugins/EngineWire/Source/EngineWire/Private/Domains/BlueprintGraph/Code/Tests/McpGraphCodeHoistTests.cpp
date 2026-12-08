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

// An event, then two prints in a row, both printing one pure value: a location, or a cast.
FString ReadShared(bool bCast)
{
    FGraph Graph;
    const auto Add = [&Graph](const TCHAR* TypeId, TArray<FPin> Ins, TArray<FPin> Outs)
    {
        FNode& Node = Graph.Nodes.AddDefaulted_GetRef();
        Node.TypeId = TypeId;
        Node.Id = FString::Printf(TEXT("n%d"), Graph.Nodes.Num());
        Node.Guid = FString::Printf(TEXT("%08d"), Graph.Nodes.Num());
        Node.Ins = MoveTemp(Ins);
        Node.Outs = MoveTemp(Outs);
        return Graph.Nodes.Num() - 1;
    };
    const int32 Event = Add(TEXT("AddEvent|Foo"), {}, {Pin(TEXT("then"), true)});
    const int32 Value = Add(bCast ? TEXT("Utilities|Casting|CastToCharacter") : TEXT("Transformation|GetActorLocation"), {}, {Pin(TEXT("ReturnValue"), false)});
    Graph.Nodes[Value].bCast = bCast;
    const int32 First = Add(TEXT("Development|PrintString"), {Pin(TEXT("execute"), true), Pin(TEXT("InString"), false)}, {Pin(TEXT("then"), true)});
    const int32 Second = Add(TEXT("Development|PrintString"), {Pin(TEXT("execute"), true), Pin(TEXT("InString"), false)}, {Pin(TEXT("then"), true)});
    Link(Graph, Event, 0, First, 0);
    Link(Graph, First, 0, Second, 0);
    Link(Graph, Value, 0, First, 1);
    Link(Graph, Value, 0, Second, 1);
    TSet<int32> Placed;
    TArray<FString> Warnings;
    return Decompile(Graph, Placed, Warnings);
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
    return true;
}
#endif
