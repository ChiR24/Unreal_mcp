// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"
#include "Foundation/BridgeHelpers/Assets/McpMaterialRecompile.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionPower.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace McpMaterialEGraphTestDetail
{
FMcpIrNode Node(const TCHAR* Id, const TCHAR* Kind, std::initializer_list<const TCHAR*> Inputs, std::initializer_list<const TCHAR*> Outputs,
	TMap<FString, FString> Props = {})
{
	FMcpIrNode Out;
	Out.Id = Id;
	Out.Kind = Kind;
	for (const TCHAR* Input : Inputs)
	{
		Out.Pins.Add({Input, false, TEXT("input"), FString()});
	}
	for (const TCHAR* Output : Outputs)
	{
		Out.Pins.Add({Output, true, TEXT("output"), FString()});
	}
	Out.Props = MoveTemp(Props);
	return Out;
}

int32 Count(const TArray<FMcpIrOp>& Ops, EMcpIrOp Kind, const FString& Detail = FString())
{
	return Ops.FilterByPredicate([&](const FMcpIrOp& Op) { return Op.Op == Kind && (Detail.IsEmpty() || Op.Kind == Detail || Op.Node == Detail); }).Num();
}

// P and Q are scalar parameters, V a vertex colour (R is output 1); Roughness = lerp(P * 1, P * 1, Q); Metallic =
// pow(V.R, 2); Specular = (V.R * 0.5) / 0.25 + 0 (an Add with an unwired B and ConstB 0).
FMcpIrDocument Redundant()
{
	FMcpIrDocument Doc;
	Doc.Asset = TEXT("/Temp/M_Test.M_Test");
	Doc.Family = TEXT("material");
	FMcpIrGraph& G = Doc.Graphs.AddDefaulted_GetRef();
	G.Name = TEXT("Expressions");
	G.Nodes.Add(Node(TEXT("P"), TEXT("MaterialExpressionScalarParameter"), {}, {TEXT("")}, {{TEXT("ParameterName"), TEXT("Rough")}, {TEXT("DefaultValue"), TEXT("0.5")}}));
	G.Nodes.Add(Node(TEXT("Q"), TEXT("MaterialExpressionScalarParameter"), {}, {TEXT("")}, {{TEXT("ParameterName"), TEXT("Blend")}, {TEXT("DefaultValue"), TEXT("0.2")}}));
	G.Nodes.Add(Node(TEXT("V"), TEXT("MaterialExpressionVertexColor"), {}, {TEXT(""), TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A")}));
	G.Nodes.Add(Node(TEXT("M1"), TEXT("MaterialExpressionMultiply"), {TEXT("A"), TEXT("B")}, {TEXT("")}, {{TEXT("ConstA"), TEXT("0")}, {TEXT("ConstB"), TEXT("1")}}));
	G.Nodes.Add(Node(TEXT("M2"), TEXT("MaterialExpressionMultiply"), {TEXT("A"), TEXT("B")}, {TEXT("")}, {{TEXT("ConstA"), TEXT("0")}, {TEXT("ConstB"), TEXT("1")}}));
	G.Nodes.Add(Node(TEXT("L"), TEXT("MaterialExpressionLinearInterpolate"), {TEXT("A"), TEXT("B"), TEXT("Alpha")}, {TEXT("")}));
	G.Nodes.Add(Node(TEXT("Pow"), TEXT("MaterialExpressionPower"), {TEXT("Base"), TEXT("Exp")}, {TEXT("")}, {{TEXT("ConstExponent"), TEXT("2")}}));
	G.Nodes.Add(Node(TEXT("Half"), TEXT("MaterialExpressionMultiply"), {TEXT("A"), TEXT("B")}, {TEXT("")}, {{TEXT("ConstA"), TEXT("0")}, {TEXT("ConstB"), TEXT("0.5")}}));
	G.Nodes.Add(Node(TEXT("Quarter"), TEXT("MaterialExpressionDivide"), {TEXT("A"), TEXT("B")}, {TEXT("")}, {{TEXT("ConstA"), TEXT("1")}, {TEXT("ConstB"), TEXT("0.25")}}));
	G.Nodes.Add(Node(TEXT("Plus0"), TEXT("MaterialExpressionAdd"), {TEXT("A"), TEXT("B")}, {TEXT("")}, {{TEXT("ConstA"), TEXT("0")}, {TEXT("ConstB"), TEXT("0")}}));
	G.Nodes.Add(Node(TEXT("Material"), TEXT("MaterialOutput"), {TEXT("MP_Roughness"), TEXT("MP_Metallic"), TEXT("MP_Specular")}, {}));
	auto Edge = [&G](const TCHAR* From, const TCHAR* FromPin, const TCHAR* To, const TCHAR* ToPin) { G.Edges.Add({From, FromPin, To, ToPin}); };
	Edge(TEXT("P"), TEXT(""), TEXT("M1"), TEXT("A"));
	Edge(TEXT("P"), TEXT(""), TEXT("M2"), TEXT("A"));
	Edge(TEXT("M1"), TEXT(""), TEXT("L"), TEXT("A"));
	Edge(TEXT("M2"), TEXT(""), TEXT("L"), TEXT("B"));
	Edge(TEXT("Q"), TEXT(""), TEXT("L"), TEXT("Alpha"));
	Edge(TEXT("L"), TEXT(""), TEXT("Material"), TEXT("MP_Roughness"));
	Edge(TEXT("V"), TEXT("R"), TEXT("Pow"), TEXT("Base"));
	Edge(TEXT("Pow"), TEXT(""), TEXT("Material"), TEXT("MP_Metallic"));
	Edge(TEXT("V"), TEXT("R"), TEXT("Half"), TEXT("A"));
	Edge(TEXT("Half"), TEXT(""), TEXT("Quarter"), TEXT("A"));
	Edge(TEXT("Quarter"), TEXT(""), TEXT("Plus0"), TEXT("A"));
	Edge(TEXT("Plus0"), TEXT(""), TEXT("Material"), TEXT("MP_Specular"));
	return Doc;
}

McpMaterialEGraph::FWidthOf Widths()
{
	return [](const FString& Node, int32 Output) { return Node == TEXT("V") && Output == 0 ? 3 : 1; };
}
} // namespace McpMaterialEGraphTestDetail

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialEGraphRewriteTest, "EngineWire.AssetWorkflow.MaterialEGraph.Rewrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Lowering reads the translator's semantics (unwired inputs are their Const props); saturation finds lerp(a, a, t) =
// a through two multiplies by one, pow(x, 2) = max(x, 0)^2 and (x * 0.5) / 0.25 + 0 = x * 2; the exact extractor
// picks those, and the writer keeps the parameter, rewires the outputs and removes what no longer feeds anything.
bool FMcpMaterialEGraphRewriteTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	using namespace McpMaterialEGraphTestDetail;
	const FMcpIrDocument Doc = Redundant();
	FMcpEGraph Graph(&Analysis());
	McpIrEGraph::FLowering Lowering;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("lowers (%s)"), *Error), Lower(Doc, Widths(), Graph, Lowering, Error)))
	{
		return false;
	}
	TestEqual(TEXT("three material outputs read"), Lowering.Consumers.FilterByPredicate([](const McpIrEGraph::FConsumer& C) { return C.Node == TEXT("Material"); }).Num(), 3);
	TestTrue(TEXT("the two P * 1 are one class already (hash-consing)"), Lowering.Reachable.Contains(TEXT("M2")));
	TestTrue(TEXT("parameters are uniform"), (Graph.Data(Lowering.Consumers[0].Class).Flags & Uniform) != 0);

	const FMcpNodeCost Cost = CostFunction(DefaultCosts());
	TArray<FMcpEClassId> Roots;
	for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
	{
		Roots.Add(Consumer.Class);
	}
	const double Before = McpExtract(Graph, Roots, Cost, EMcpExtractMode::GreedyDag).DagCost;
	const FMcpRunReport Report = McpRunEqualitySaturation(Graph, Rules());
	TArray<FString> Conflicting;
	for (const TPair<FName, int32>& Each : Report.ConflictsByReason)
	{
		Conflicting.Add(FString::Printf(TEXT("%s x%d"), *Each.Key.ToString(), Each.Value));
	}
	TestEqual(FString::Printf(TEXT("no analysis conflict, so no wrong rewrite (%s; %s)"), *FString::Join(Conflicting, TEXT(", ")),
		*FString::Join(Graph.ConflictNotes(), TEXT(" | "))), Report.Conflicts, 0);
	const FMcpExtraction Best = McpExtract(Graph, Roots, Cost, EMcpExtractMode::ExactDag);
	TestTrue(FString::Printf(TEXT("extracts (%s)"), *Best.Error), Best.bOk && Best.Terms.Num() == 3);
	TestTrue(FString::Printf(TEXT("cheaper: %.2f -> %.2f"), Before, Best.DagCost), Best.DagCost < Before);
	const FString Roughness = Best.Terms.Num() == 3 ? Best.Terms[0].ToString() : FString();
	const FString Metallic = Best.Terms.Num() == 3 ? Best.Terms[1].ToString() : FString();
	const FString Specular = Best.Terms.Num() == 3 ? Best.Terms[2].ToString() : FString();
	TestTrue(FString::Printf(TEXT("roughness is the parameter (%s)"), *Roughness), Roughness.StartsWith(TEXT("(X:MaterialExpressionScalarParameter")));
	TestTrue(FString::Printf(TEXT("metallic squares instead of pow (%s)"), *Metallic), Metallic.StartsWith(TEXT("(Mul")) && !Metallic.Contains(TEXT("PPow")));
	TestTrue(FString::Printf(TEXT("specular is one multiply by 2 (%s)"), *Specular), Specular.StartsWith(TEXT("(Mul")) && Specular.Contains(TEXT(" 2)")) && !Specular.Contains(TEXT("Div")));

	TArray<FMcpIrOp> Ops;
	McpIrEGraph::FWriteStats Stats;
	TestTrue(FString::Printf(TEXT("writes (%s)"), *Error), Write(Doc, Graph, Lowering, Best, FWriteOptions(), Ops, Stats, Error));
	TestTrue(TEXT("P feeds roughness directly"), Ops.ContainsByPredicate([](const FMcpIrOp& Op) { return Op.Op == EMcpIrOp::Connect && Op.Node == TEXT("P") && Op.ToPin == TEXT("MP_Roughness"); }));
	TestEqual(TEXT("the lerp goes"), Count(Ops, EMcpIrOp::RemoveNode, TEXT("L")), 1);
	TestEqual(TEXT("the divide goes"), Count(Ops, EMcpIrOp::RemoveNode, TEXT("Quarter")), 1);
	TestEqual(TEXT("the power goes"), Count(Ops, EMcpIrOp::RemoveNode, TEXT("Pow")), 1);
	TestEqual(TEXT("the parameters stay"), Count(Ops, EMcpIrOp::RemoveNode, TEXT("P")) + Count(Ops, EMcpIrOp::RemoveNode, TEXT("Q")), 0);
	TestTrue(TEXT("a multiply is kept rather than made where one computed the class"), Stats.Kept >= 2);

	// Without fast math, x / 0.25 stays a division and (x * 0.5) / 0.25 is not regrouped.
	FMcpEGraph Strict(&Analysis());
	McpIrEGraph::FLowering StrictLowering;
	Lower(Doc, Widths(), Strict, StrictLowering, Error);
	FRuleOptions Exact;
	Exact.bFastMath = false;
	McpRunEqualitySaturation(Strict, Rules(Exact));
	TArray<FMcpEClassId> StrictRoots;
	for (const McpIrEGraph::FConsumer& Consumer : StrictLowering.Consumers)
	{
		StrictRoots.Add(Consumer.Class);
	}
	const FMcpExtraction StrictBest = McpExtract(Strict, StrictRoots, Cost, EMcpExtractMode::ExactDag);
	TestTrue(TEXT("strict keeps the division"), StrictBest.Terms.Num() == 3 && StrictBest.Terms[2].ToString().Contains(TEXT("Div")));
	TestTrue(TEXT("strict keeps lerp(a, a, t): an infinite a or t makes it NaN"), StrictBest.Terms.Num() == 3 && StrictBest.Terms[0].ToString().Contains(TEXT("Lerp")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialEGraphAnalysisTest, "EngineWire.AssetWorkflow.MaterialEGraph.Analysis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Constants fold as float32 like the translator's; vectors broadcast; masks pick components; intervals prove
// saturate(x) = x for x in [0, 1]; a large-world position is never reassociated.
bool FMcpMaterialEGraphAnalysisTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	FMcpEGraph Graph(&Analysis());
	auto Term = [this](const TCHAR* Text)
	{
		FMcpTerm Out;
		FString Error;
		TestTrue(Text, FMcpTerm::Parse(Text, Out, Error));
		return Out;
	};
	const FMcpEClassId Sum = Graph.AddTerm(Term(TEXT("(Add (V3 1 2 3) 0.5)")));
	Graph.Rebuild();
	TestTrue(TEXT("a vector plus a scalar folds"), Graph.Data(Sum).bConst && Graph.Data(Sum).Const.Num() == 3 && Graph.Data(Sum).Const[2] == 3.5);
	TestEqual(TEXT("and has width 3"), Graph.Data(Sum).Width, 3);
	const FMcpEClassId Picked = Graph.AddTerm(Term(TEXT("(Mask GB (V3 1 2 3))")));
	Graph.Rebuild();
	TestTrue(TEXT("a mask of a constant folds"), Graph.Data(Picked).bConst && Graph.Data(Picked).Const == TArray<double, TInlineAllocator<4>>{2.0, 3.0});
	const FMcpEClassId Third = Graph.AddTerm(Term(TEXT("(Div 1 3)")));
	Graph.Rebuild();
	TestEqual(TEXT("folds in float32"), Graph.Data(Third).Const[0], static_cast<double>(1.0f / 3.0f));

	// sat(frac(x)) is frac(x): frac lies in [0, 1].
	FMcpEGraph Range(&Analysis());
	const FMcpEClassId SatClass = Range.AddTerm(Term(TEXT("(Sat (Frac (X:MaterialExpressionVertexColor k)))")));
	const FMcpEClassId FracClass = Range.AddTerm(Term(TEXT("(Frac (X:MaterialExpressionVertexColor k))")));
	McpRunEqualitySaturation(Range, Rules());
	TestTrue(TEXT("sat of a frac is the frac"), Range.Equivalent(SatClass, FracClass));

	// (a + b) + c with a a world position is not regrouped; with a vertex colour it is.
	FMcpEGraph Lwc(&Analysis());
	const FMcpEClassId World = Lwc.AddTerm(Term(TEXT("(Add (Add (X:MaterialExpressionWorldPosition w) (X:MaterialExpressionVertexColor b)) (X:MaterialExpressionVertexColor c))")));
	const FMcpEClassId Regrouped = Lwc.AddTerm(Term(TEXT("(Add (X:MaterialExpressionWorldPosition w) (Add (X:MaterialExpressionVertexColor b) (X:MaterialExpressionVertexColor c)))")));
	McpRunEqualitySaturation(Lwc, Rules());
	TestFalse(TEXT("a large-world sum keeps its order"), Lwc.Equivalent(World, Regrouped));
	FMcpEGraph Plain(&Analysis());
	const FMcpEClassId Left = Plain.AddTerm(Term(TEXT("(Add (Add (X:MaterialExpressionVertexColor a) (X:MaterialExpressionVertexColor b)) (X:MaterialExpressionVertexColor c))")));
	const FMcpEClassId Right = Plain.AddTerm(Term(TEXT("(Add (X:MaterialExpressionVertexColor a) (Add (X:MaterialExpressionVertexColor b) (X:MaterialExpressionVertexColor c)))")));
	McpRunEqualitySaturation(Plain, Rules());
	TestTrue(TEXT("an ordinary sum regroups"), Plain.Equivalent(Left, Right));

	// x = x / 2 + 0.25 with x in [0, 1]: the interval closes on 0.5 step by step; the narrowing stops it in a few.
	FMcpEGraph Cycle(&Analysis());
	const FMcpEClassId X = Cycle.AddTerm(Term(TEXT("(Sat (X:MaterialExpressionVertexColor k))")));
	Cycle.Union(X, Cycle.AddOp(Add, {Cycle.AddOp(Mul, {X, Cycle.AddTerm(FMcpTerm::Num(0.5))}), Cycle.AddTerm(FMcpTerm::Num(0.25))}), TEXT("test"));
	Cycle.Rebuild();
	const FMcpEClassData& Narrowed = Cycle.Data(X);
	TestTrue(TEXT("a cycle narrows a bounded number of times"), Narrowed.Narrowings <= 8 && Narrowed.Lo > 0.0 && Narrowed.Lo <= 0.5 && Narrowed.Hi >= 0.5);

	// clamp(x, lo, 1) with x in [0, 0.6] and lo a vertex colour reaches 1 (a larger lo wins), so min(that, 0.6) and
	// saturate(that) stay; clamp(x, 0.8, 0.5) is 0.5, under lo's bound.
	FMcpEGraph Clamped(&Analysis());
	const FMcpEClassId ClampClass = Clamped.AddTerm(Term(TEXT("(Clamp (Mul (Sat (Mask R (X:MaterialExpressionVertexColor k))) 0.6) (Mask G (X:MaterialExpressionVertexColor k)) 1)")));
	const FMcpEClassId Capped = Clamped.AddOp(Min, {ClampClass, Clamped.AddNum(0.6)});
	const FMcpEClassId Saturated = Clamped.AddOp(Sat, {ClampClass});
	const FMcpEClassId Inverted = Clamped.AddTerm(Term(TEXT("(Clamp (Sat (Mask R (X:MaterialExpressionVertexColor k))) 0.8 0.5)")));
	McpRunEqualitySaturation(Clamped, Rules());
	TestTrue(TEXT("a clamp's upper bound follows a wired lo"), Clamped.Data(ClampClass).Hi >= 1.0);
	TestFalse(TEXT("min(clamp, 0.6) is not the clamp"), Clamped.Equivalent(Capped, ClampClass));
	TestTrue(TEXT("saturate of a clamp below 1 is the clamp"), Clamped.Equivalent(Saturated, ClampClass));
	TestTrue(TEXT("a clamp whose hi is under its lo lies at hi"), Clamped.Data(Inverted).Lo == 0.5 && Clamped.Data(Inverted).Hi == 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialEGraphLiveTest, "EngineWire.AssetWorkflow.MaterialEGraph.Live",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// On a real material: the graph IR export lowers, the rewrite applies through the material adapter, and the result
// compiles with no more pixel-shader instructions than the redundant original.
bool FMcpMaterialEGraphLiveTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	// Held against garbage collection: the adapter's apply recompiles through the editing library, which collects it.
	const TStrongObjectPtr<UMaterial> Held(NewObject<UMaterial>(GetTransientPackage(), TEXT("M_EGraphLiveTest"), RF_Transient));
	UMaterial* Material = Held.Get();
	auto Make = [Material](UClass* Class, int32 X) { return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class, X, 0); };
	UMaterialExpression* Color = Make(UMaterialExpressionVertexColor::StaticClass(), -1200);
	UMaterialExpressionPower* Pow = Cast<UMaterialExpressionPower>(Make(UMaterialExpressionPower::StaticClass(), -800));
	Pow->ConstExponent = 2.0f;
	UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("R"), Pow, TEXT("Base"));
	UMaterialExpressionLinearInterpolate* LerpNode = Cast<UMaterialExpressionLinearInterpolate>(Make(UMaterialExpressionLinearInterpolate::StaticClass(), -400));
	UMaterialEditingLibrary::ConnectMaterialExpressions(Pow, TEXT(""), LerpNode, TEXT("A"));
	UMaterialEditingLibrary::ConnectMaterialExpressions(Pow, TEXT(""), LerpNode, TEXT("B"));
	UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("G"), LerpNode, TEXT("Alpha"));
	UMaterialEditingLibrary::ConnectMaterialProperty(LerpNode, TEXT(""), MP_BaseColor);
	McpRecompileMaterialHost(Material);
	const FMaterialStatistics Before = UMaterialEditingLibrary::GetStatistics(Material);

	IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(*Material);
	FMcpIrDocument Doc;
	FString Error;
	if (!TestNotNull(TEXT("the material adapter"), Adapter) || !TestTrue(TEXT("exports"), Adapter->Export(*Material, Doc, Error)))
	{
		return false;
	}
	FMcpEGraph Graph(&Analysis());
	McpIrEGraph::FLowering Lowering;
	TestTrue(FString::Printf(TEXT("lowers (%s)"), *Error), Lower(Doc, LiveWidths(*Material), Graph, Lowering, Error));
	McpRunEqualitySaturation(Graph, Rules());
	TArray<FMcpEClassId> Roots;
	for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
	{
		Roots.Add(Consumer.Class);
	}
	const FMcpExtraction Best = McpExtract(Graph, Roots, CostFunction(DefaultCosts()), EMcpExtractMode::ExactDag);
	TArray<FMcpIrOp> Ops;
	McpIrEGraph::FWriteStats Stats;
	TestTrue(FString::Printf(TEXT("writes (%s)"), *Error), Write(Doc, Graph, Lowering, Best, FWriteOptions(), Ops, Stats, Error));
	FMcpIrApplyResult Applied;
	TestTrue(FString::Printf(TEXT("applies (%s)"), *Applied.Error), Adapter->Apply(*Material, Ops, Applied));
	const FMaterialStatistics After = UMaterialEditingLibrary::GetStatistics(Material);
	TestTrue(TEXT("the lerp is gone"), !MCP_GET_MATERIAL_EXPRESSIONS(Material).ContainsByPredicate([](const UMaterialExpression* E) { return E && E->IsA<UMaterialExpressionLinearInterpolate>(); }));
	TestTrue(TEXT("the power is gone"), !MCP_GET_MATERIAL_EXPRESSIONS(Material).ContainsByPredicate([](const UMaterialExpression* E) { return E && E->IsA<UMaterialExpressionPower>(); }));
	TestTrue(TEXT("base colour is wired"), Material->GetExpressionInputForProperty(MP_BaseColor)->Expression != nullptr);
	if (Before.NumPixelShaderInstructions > 0)
	{
		// No more, not fewer: a shader compiler may already fold lerp(a, a, t) (Vulkan's does; the graph still loses two nodes).
		TestTrue(FString::Printf(TEXT("no more pixel-shader instructions (%d -> %d)"), Before.NumPixelShaderInstructions, After.NumPixelShaderInstructions),
			After.NumPixelShaderInstructions <= Before.NumPixelShaderInstructions);
	}
	else
	{
		AddWarning(TEXT("this editor reports no shader statistics; the instruction count was not compared"));
	}
	Material->MarkAsGarbage();
	return true;
}
#endif
