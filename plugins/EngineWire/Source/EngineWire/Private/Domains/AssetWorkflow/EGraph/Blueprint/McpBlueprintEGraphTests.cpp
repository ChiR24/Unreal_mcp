// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraphLive.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

namespace McpBlueprintEGraphTestDetail
{
const TCHAR* const Math = TEXT("K2Node_CallFunction:/Script/Engine.KismetMathLibrary:");

FMcpIrPin Pin(const TCHAR* Name, bool bOutput, const TCHAR* Type, const TCHAR* Default = TEXT(""))
{
	return {Name, bOutput, Type, bOutput ? FString() : FString(Default)};
}

FMcpIrNode Call(const TCHAR* Id, const TCHAR* Function, std::initializer_list<FMcpIrPin> Inputs, const TCHAR* ReturnType = TEXT("real:double"))
{
	FMcpIrNode Node;
	Node.Id = Id;
	Node.Kind = FString(Math) + Function;
	Node.Pins.Append(Inputs);
	Node.Pins.Add(Pin(TEXT("ReturnValue"), true, ReturnType));
	return Node;
}

// Function F(X, Y) -> (R1, R2, R3): R1 = (X * 1) + Y through a knot; R2 = the same sum built a second time (CSE);
// R3 = Lerp(V, V, X) over two reads of one variable, and a random number read twice that must stay two calls.
FMcpIrDocument Redundant()
{
	FMcpIrDocument Doc;
	Doc.Asset = TEXT("/Temp/BP_Test.BP_Test");
	Doc.Family = TEXT("blueprint");
	FMcpIrGraph& G = Doc.Graphs.AddDefaulted_GetRef();
	G.Name = TEXT("F");
	FMcpIrNode Entry;
	Entry.Id = TEXT("Entry");
	Entry.Kind = TEXT("K2Node_FunctionEntry");
	Entry.Pins = {Pin(TEXT("then"), true, TEXT("exec")), Pin(TEXT("X"), true, TEXT("real:double")), Pin(TEXT("Y"), true, TEXT("real:double"))};
	FMcpIrNode Result;
	Result.Id = TEXT("Result");
	Result.Kind = TEXT("K2Node_FunctionResult");
	Result.Pins = {Pin(TEXT("execute"), false, TEXT("exec")), Pin(TEXT("R1"), false, TEXT("real:double")), Pin(TEXT("R2"), false, TEXT("real:double")),
		Pin(TEXT("R3"), false, TEXT("real:double")), Pin(TEXT("R4"), false, TEXT("real:double"))};
	FMcpIrNode Knot;
	Knot.Id = TEXT("Knot");
	Knot.Kind = TEXT("K2Node_Knot");
	Knot.Pins = {Pin(TEXT("InputPin"), false, TEXT("real:double")), Pin(TEXT("OutputPin"), true, TEXT("real:double"))};
	FMcpIrNode V1, V2;
	V1.Id = TEXT("V1");
	V2.Id = TEXT("V2");
	V1.Kind = V2.Kind = TEXT("K2Node_VariableGet:self:Speed");
	V1.Pins = V2.Pins = {Pin(TEXT("Speed"), true, TEXT("real:double"))};
	G.Nodes = {Entry, Result, Knot, V1, V2,
		Call(TEXT("Mul1"), TEXT("Multiply_DoubleDouble"), {Pin(TEXT("A"), false, TEXT("real:double")), Pin(TEXT("B"), false, TEXT("real:double"), TEXT("1.0"))}),
		Call(TEXT("Add1"), TEXT("Add_DoubleDouble"), {Pin(TEXT("A"), false, TEXT("real:double")), Pin(TEXT("B"), false, TEXT("real:double"))}),
		Call(TEXT("Mul2"), TEXT("Multiply_DoubleDouble"), {Pin(TEXT("A"), false, TEXT("real:double")), Pin(TEXT("B"), false, TEXT("real:double"), TEXT("1.0"))}),
		Call(TEXT("Add2"), TEXT("Add_DoubleDouble"), {Pin(TEXT("A"), false, TEXT("real:double")), Pin(TEXT("B"), false, TEXT("real:double"))}),
		Call(TEXT("Lerp"), TEXT("Lerp"), {Pin(TEXT("A"), false, TEXT("real:double")), Pin(TEXT("B"), false, TEXT("real:double")), Pin(TEXT("Alpha"), false, TEXT("real:double"))}),
		Call(TEXT("Rand1"), TEXT("RandomFloat"), {}), Call(TEXT("Rand2"), TEXT("RandomFloat"), {}),
		Call(TEXT("Sub"), TEXT("Subtract_DoubleDouble"), {Pin(TEXT("A"), false, TEXT("real:double")), Pin(TEXT("B"), false, TEXT("real:double"))})};
	auto Edge = [&G](const TCHAR* From, const TCHAR* FromPin, const TCHAR* To, const TCHAR* ToPin) { G.Edges.Add({From, FromPin, To, ToPin}); };
	Edge(TEXT("Entry"), TEXT("then"), TEXT("Result"), TEXT("execute"));
	Edge(TEXT("Entry"), TEXT("X"), TEXT("Mul1"), TEXT("A"));
	Edge(TEXT("Mul1"), TEXT("ReturnValue"), TEXT("Add1"), TEXT("A"));
	Edge(TEXT("Entry"), TEXT("Y"), TEXT("Add1"), TEXT("B"));
	Edge(TEXT("Add1"), TEXT("ReturnValue"), TEXT("Knot"), TEXT("InputPin"));
	Edge(TEXT("Knot"), TEXT("OutputPin"), TEXT("Result"), TEXT("R1"));
	Edge(TEXT("Entry"), TEXT("X"), TEXT("Mul2"), TEXT("A"));
	Edge(TEXT("Mul2"), TEXT("ReturnValue"), TEXT("Add2"), TEXT("A"));
	Edge(TEXT("Entry"), TEXT("Y"), TEXT("Add2"), TEXT("B"));
	Edge(TEXT("Add2"), TEXT("ReturnValue"), TEXT("Result"), TEXT("R2"));
	Edge(TEXT("V1"), TEXT("Speed"), TEXT("Lerp"), TEXT("A"));
	Edge(TEXT("V2"), TEXT("Speed"), TEXT("Lerp"), TEXT("B"));
	Edge(TEXT("Entry"), TEXT("X"), TEXT("Lerp"), TEXT("Alpha"));
	Edge(TEXT("Lerp"), TEXT("ReturnValue"), TEXT("Result"), TEXT("R3"));
	Edge(TEXT("Rand1"), TEXT("ReturnValue"), TEXT("Sub"), TEXT("A"));
	Edge(TEXT("Rand2"), TEXT("ReturnValue"), TEXT("Sub"), TEXT("B"));
	Edge(TEXT("Sub"), TEXT("ReturnValue"), TEXT("Result"), TEXT("R4"));
	return Doc;
}

bool Removes(const TArray<FMcpIrOp>& Ops, const TCHAR* Node)
{
	return Ops.ContainsByPredicate([Node](const FMcpIrOp& Op) { return Op.Op == EMcpIrOp::RemoveNode && Op.Node == Node; });
}
} // namespace McpBlueprintEGraphTestDetail

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBlueprintEGraphRewriteTest, "EngineWire.AssetWorkflow.BlueprintEGraph.Rewrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Exact rules: X * 1 is X; the second (X * 1) + Y is the first (one node, read twice); two reads of one variable are one
// read, so Lerp(V, V, X) has equal ends but stays (lerp of equal ends is not exact for an infinite X); the two random
// numbers stay two calls, so Rand - Rand is not 0. The knot on R1's wire stays, since R1 already reads the sum.
bool FMcpBlueprintEGraphRewriteTest::RunTest(const FString& Parameters)
{
	using namespace McpBlueprintEGraph;
	using namespace McpBlueprintEGraphTestDetail;
	const FMcpIrDocument Doc = Redundant();
	FMcpEGraph Graph(&Analysis());
	FBlueprintLowering Lowering;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("lowers (%s)"), *Error), Lower(Doc, TEXT("F"), Graph, Lowering, Error)))
	{
		return false;
	}
	TestEqual(TEXT("four result inputs are roots"), Lowering.Consumers.Num(), 4);
	TestTrue(TEXT("the two sums are one class by hash-consing"), Graph.Equivalent(Lowering.Consumers[0].Class, Lowering.Consumers[1].Class));
	TestTrue(TEXT("the knot is seen through"), Lowering.Knots.Contains(TEXT("Knot")));
	const FMcpRunReport Report = McpRunEqualitySaturation(Graph, Rules());
	TestEqual(TEXT("no analysis conflict"), Report.Conflicts, 0);
	TArray<FMcpEClassId> Roots;
	for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
	{
		Roots.Add(Consumer.Class);
	}
	const FMcpExtraction Best = McpExtract(Graph, Roots, CostFunction(), EMcpExtractMode::ExactDag);
	TestTrue(FString::Printf(TEXT("extracts (%s)"), *Best.Error), Best.bOk && Best.Terms.Num() == 4);
	const FString Sum = Best.Terms.Num() == 4 ? Best.Terms[0].ToString() : FString();
	TestTrue(FString::Printf(TEXT("R1 is X + Y (%s)"), *Sum), Sum.StartsWith(TEXT("(DAdd")) && !Sum.Contains(TEXT("DMul")));
	TestTrue(FString::Printf(TEXT("random minus random is not 0 (%s)"), Best.Terms.Num() == 4 ? *Best.Terms[3].ToString() : TEXT("")),
		Best.Terms.Num() == 4 && Best.Terms[3].ToString().StartsWith(TEXT("(DSub")));
	// Pure calls: Add, Lerp, Speed, Sub, Rand, Rand (the second Add, both Muls and one Speed read gone).
	TestEqual(TEXT("six pure calls"), Best.DagCost, 6.0);

	TArray<FMcpIrOp> Ops;
	McpIrEGraph::FWriteStats Stats;
	TestTrue(FString::Printf(TEXT("writes (%s)"), *Error), Write(Doc, TEXT("F"), Graph, Lowering, Best, Ops, Stats, Error));
	TestTrue(TEXT("both multiplies go"), Removes(Ops, TEXT("Mul1")) && Removes(Ops, TEXT("Mul2")));
	TestTrue(TEXT("one of the two sums goes"), Removes(Ops, TEXT("Add1")) != Removes(Ops, TEXT("Add2")));
	TestTrue(TEXT("one of the two reads goes"), Removes(Ops, TEXT("V1")) != Removes(Ops, TEXT("V2")));
	TestFalse(TEXT("the random calls stay"), Removes(Ops, TEXT("Rand1")) || Removes(Ops, TEXT("Rand2")));
	TestEqual(TEXT("nothing is added"), Stats.Added, 0);

	// Fast math (for a graph the run check covers): Lerp(V, V, X) is V.
	FMcpEGraph Fast(&Analysis());
	FBlueprintLowering FastLowering;
	Lower(Doc, TEXT("F"), Fast, FastLowering, Error);
	FRuleOptions Options;
	Options.bFastMath = true;
	McpRunEqualitySaturation(Fast, Rules(Options));
	TArray<FMcpEClassId> FastRoots;
	for (const McpIrEGraph::FConsumer& Consumer : FastLowering.Consumers)
	{
		FastRoots.Add(Consumer.Class);
	}
	const FMcpExtraction FastBest = McpExtract(Fast, FastRoots, CostFunction(), EMcpExtractMode::ExactDag);
	TestTrue(FString::Printf(TEXT("with fast math the lerp of equal ends is the variable (%s)"), FastBest.Terms.Num() == 4 ? *FastBest.Terms[2].ToString() : TEXT("")), FastBest.Terms.Num() == 4 && FastBest.Terms[2].ToString().StartsWith(TEXT("(Out (X:K2Node_VariableGet")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBlueprintEGraphAnalysisTest, "EngineWire.AssetWorkflow.BlueprintEGraph.Analysis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Constants fold as KismetMathLibrary computes them: a divide by zero is 0, integers wrap, Sqrt of a negative is 0.
bool FMcpBlueprintEGraphAnalysisTest::RunTest(const FString& Parameters)
{
	using namespace McpBlueprintEGraph;
	FMcpEGraph Graph(&Analysis());
	auto Folds = [&Graph](const TCHAR* Text) -> double
	{
		FMcpTerm Term;
		FString Error;
		FMcpTerm::Parse(Text, Term, Error);
		const FMcpEClassData& Data = Graph.Data(Graph.AddTerm(Term));
		return Data.bConst && Data.Const.Num() == 1 ? Data.Const[0] : -12345.0;
	};
	TestEqual(TEXT("x / 0 is 0"), Folds(TEXT("(DDiv 5 0)")), 0.0);
	TestEqual(TEXT("int32 wraps"), Folds(TEXT("(IAdd 2147483647 1)")), -2147483648.0);
	TestEqual(TEXT("integer division truncates"), Folds(TEXT("(IDiv -7 2)")), -3.0);
	TestEqual(TEXT("sqrt of a negative is 0"), Folds(TEXT("(DSqrt -4)")), 0.0);
	TestEqual(TEXT("lerp is a + t (b - a)"), Folds(TEXT("(DLerp 2 4 0.25)")), 2.5);
	TestEqual(TEXT("select picks A on true"), Folds(TEXT("(DSelect 1 2 1)")), 1.0);
	TestEqual(TEXT("a comparison is a bool"), Folds(TEXT("(ILt 3 4)")), 1.0);
	TestEqual(TEXT("an infinite result does not fold"), Folds(TEXT("(DMul 1e300 1e300)")), -12345.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBlueprintEGraphRunnableTest, "EngineWire.AssetWorkflow.BlueprintEGraph.Runnable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The run check calls a function once per sample, so only a function that changes nothing is run: one that sets a
// variable is not, whatever its parameters; one of entry and result only is.
bool FMcpBlueprintEGraphRunnableTest::RunTest(const FString& Parameters)
{
	using namespace McpBlueprintEGraph;
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpBlueprintEGraphRun_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_EGraphRun"), BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	if (!TestNotNull(TEXT("an Actor Blueprint"), Blueprint))
	{
		Package->MarkAsGarbage();
		return false;
	}
	FEdGraphPinType Int;
	Int.PinCategory = UEdGraphSchema_K2::PC_Int;
	FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Count"), Int);
	UEdGraph* Plain = FBlueprintEditorUtils::CreateNewGraph(Blueprint, TEXT("Plain"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
	FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Plain, true, nullptr);
	UEdGraph* Writes = FBlueprintEditorUtils::CreateNewGraph(Blueprint, TEXT("Writes"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
	FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Writes, true, nullptr);
	FGraphNodeCreator<UK2Node_VariableSet> Creator(*Writes);
	UK2Node_VariableSet* Set = Creator.CreateNode();
	Set->VariableReference.SetSelfMember(TEXT("Count"));
	Creator.Finalize();
	for (UEdGraphNode* Node : Writes->Nodes)
	{
		UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node);
		UEdGraphPin* Then = Entry ? Entry->FindPin(UEdGraphSchema_K2::PN_Then) : nullptr;
		if (Then)
		{
			Then->MakeLinkTo(Set->GetExecPin());
		}
	}
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	McpSafeCompileBlueprint(Blueprint);

	FString Why;
	TestTrue(FString::Printf(TEXT("entry and result only is run (%s)"), *Why), IsRunnable(*Blueprint, TEXT("Plain"), Why));
	Why.Reset();
	TestFalse(TEXT("a function that sets a variable is not run"), IsRunnable(*Blueprint, TEXT("Writes"), Why));
	TestTrue(FString::Printf(TEXT("and says why (%s)"), *Why), Why.Contains(TEXT("not pure")));
	Why.Reset();
	TestFalse(TEXT("an event graph is not a function"), IsRunnable(*Blueprint, TEXT("EventGraph"), Why));

	McpLetGoBlueprint(Blueprint);
	Package->MarkAsGarbage();
	return true;
}
#endif
