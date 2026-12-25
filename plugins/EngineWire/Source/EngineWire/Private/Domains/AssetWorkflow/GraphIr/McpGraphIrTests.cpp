// Copyright (c) 2025 EngineWire Contributors

#include "Testing/McpIsolatedTest.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

namespace McpGraphIrTestDetail
{
FMcpIrNode Node(const FString& Id, const FString& Kind, TArray<FMcpIrPin> Pins)
{
	FMcpIrNode Out;
	Out.Id = Id;
	Out.Kind = Kind;
	Out.Pins = MoveTemp(Pins);
	return Out;
}

int32 Count(const TArray<FMcpIrOp>& Ops, EMcpIrOp Kind)
{
	return Ops.FilterByPredicate([Kind](const FMcpIrOp& Op) { return Op.Op == Kind; }).Num();
}

// Export both, diff, apply to From, export again: what still differs.
int32 RoundTrip(FAutomationTestBase& Test, UObject& From, UObject& To, int32& OutOps)
{
	IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(From);
	FMcpIrDocument A, B, After;
	FString Error;
	if (!Test.TestNotNull(TEXT("an adapter"), Adapter) || !Test.TestTrue(TEXT("exports"), Adapter->Export(From, A, Error) && Adapter->Export(To, B, Error)))
	{
		return -1;
	}
	TArray<FMcpIrOp> Ops;
	McpGraphIr::FDiffStats Stats;
	McpGraphIr::Diff(A, B, Ops, Stats, [&](const FString& Graph, const FString& Id) { return Adapter->CopyText(To, Graph, Id); });
	OutOps = Ops.Num();
	FMcpIrApplyResult Result;
	Test.TestTrue(FString::Printf(TEXT("applies (%s)"), *Result.Error), Adapter->Apply(From, Ops, Result));
	TArray<FMcpIrOp> Remaining;
	McpGraphIr::FDiffStats Again;
	Adapter->Export(From, After, Error);
	McpGraphIr::Diff(After, B, Remaining, Again, [](const FString&, const FString&) { return FString(); });
	for (const FMcpIrOp& Op : Remaining)
	{
		Test.AddInfo(McpGraphIr::OpToJson(Op)->GetStringField(TEXT("op")) + TEXT(" ") + Op.Node + TEXT(".") + Op.Pin + TEXT(" ") + Op.Value);
	}
	return Remaining.Num();
}
} // namespace McpGraphIrTestDetail

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphIrDiffTest, "EngineWire.AssetWorkflow.GraphIr.Diff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpGraphIrDiffTest::RunTest(const FString&)
{
	using namespace McpGraphIrTestDetail;
	// Two versions of one graph: ids match, so a moved wire and a changed default are the only ops.
	FMcpIrGraph Old;
	Old.Name = TEXT("G");
	Old.Nodes = {Node(TEXT("a"), TEXT("Const"), {{TEXT("out"), true}}), Node(TEXT("b"), TEXT("Add"), {{TEXT("x"), false, TEXT("f"), TEXT("1")}, {TEXT("y"), false}, {TEXT("out"), true}}),
		Node(TEXT("c"), TEXT("Out"), {{TEXT("in"), false}})};
	Old.Edges = {{TEXT("a"), TEXT("out"), TEXT("b"), TEXT("y")}, {TEXT("b"), TEXT("out"), TEXT("c"), TEXT("in")}};
	FMcpIrGraph New = Old;
	New.Nodes[1].Pins[0].Default = TEXT("2");
	New.Edges[0].ToPin = TEXT("x");
	FMcpIrDocument From{TEXT("A"), TEXT("t"), {Old}}, To{TEXT("A"), TEXT("t"), {New}};
	TArray<FMcpIrOp> Ops;
	McpGraphIr::FDiffStats Stats;
	McpGraphIr::Diff(From, To, Ops, Stats, [](const FString&, const FString&) { return FString(); });
	TestEqual(TEXT("all three matched by id"), Stats.MatchedById, 3);
	TestEqual(TEXT("one wire cut, one made"), Count(Ops, EMcpIrOp::Disconnect) + Count(Ops, EMcpIrOp::Connect), 2);
	// x is wired in the new graph, so its default does not matter and is not set.
	TestEqual(TEXT("no default set on a wired pin"), Count(Ops, EMcpIrOp::SetDefault), 0);

	// Another asset with other ids: matched by kind and wiring, and the extra node is added under a new: id.
	FMcpIrGraph Other = Old;
	for (FMcpIrNode& Each : Other.Nodes)
	{
		Each.Id += TEXT("2");
	}
	Other.Edges = {{TEXT("a2"), TEXT("out"), TEXT("b2"), TEXT("y")}, {TEXT("b2"), TEXT("out"), TEXT("c2"), TEXT("in")}};
	Other.Nodes.Add(Node(TEXT("d2"), TEXT("Const"), {{TEXT("out"), true}}));
	Other.Edges.Add({TEXT("d2"), TEXT("out"), TEXT("b2"), TEXT("x")});
	FMcpIrDocument Third{TEXT("B"), TEXT("t"), {Other}};
	Ops.Reset();
	McpGraphIr::FDiffStats Shape;
	McpGraphIr::Diff(From, Third, Ops, Shape, [](const FString&, const FString&) { return FString(); });
	TestEqual(TEXT("three matched by shape"), Shape.MatchedByShape, 3);
	TestEqual(TEXT("the wired constant stays the wired one"), Ops.ContainsByPredicate([](const FMcpIrOp& Op) { return Op.Op == EMcpIrOp::AddNode && Op.Node == TEXT("new:d2"); }), true);
	TestEqual(TEXT("one add, one connect, nothing removed"), Count(Ops, EMcpIrOp::AddNode) * 100 + Count(Ops, EMcpIrOp::Connect) * 10 + Count(Ops, EMcpIrOp::RemoveNode), 110);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphIrRoundTripTest, "EngineWire.AssetWorkflow.GraphIr.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpGraphIrRoundTripTest::RunTest(const FString&)
{
	using namespace McpGraphIrTestDetail;
	// Blueprint: B gets a Print String by kind, wired from BeginPlay with its own text; A is made to match by copy text.
	auto MakeBlueprint = [](const TCHAR* Name)
	{
		return FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), Name),
			BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	};
	// Held from garbage collection: compiling and recompiling between the steps may collect.
	const TStrongObjectPtr<UBlueprint> HeldA(MakeBlueprint(TEXT("BP_McpIrA"))), HeldB(MakeBlueprint(TEXT("BP_McpIrB")));
	UBlueprint* A = HeldA.Get();
	UBlueprint* B = HeldB.Get();
	IMcpGraphIrAdapter* Adapter = A ? IMcpGraphIrAdapter::Find(*A) : nullptr;
	FMcpIrDocument Doc;
	FString Error;
	if (!TestNotNull(TEXT("Blueprint adapter"), Adapter) || !TestEqual(TEXT("family"), Adapter->Family(), FString(TEXT("blueprint"))) || !Adapter->Export(*B, Doc, Error))
	{
		return false;
	}
	const FMcpIrGraph* Event = Doc.FindGraph(TEXT("EventGraph"));
	const FMcpIrNode* BeginPlay = Event ? Event->Nodes.FindByPredicate([](const FMcpIrNode& N) { return N.Kind.Contains(TEXT(":ReceiveBeginPlay")); }) : nullptr;
	if (!TestNotNull(TEXT("BeginPlay in the event graph"), BeginPlay))
	{
		return false;
	}
	const TArray<FMcpIrOp> Edit = {
		{EMcpIrOp::AddNode, TEXT("EventGraph"), TEXT("print"), {}, {}, {}, TEXT("K2Node_CallFunction:/Script/Engine.KismetSystemLibrary:PrintString"), {}, FVector2D(300, 0)},
		{EMcpIrOp::Connect, TEXT("EventGraph"), BeginPlay->Id, TEXT("then"), TEXT("print"), TEXT("execute")},
		{EMcpIrOp::SetDefault, TEXT("EventGraph"), TEXT("print"), TEXT("InString"), {}, {}, {}, TEXT("made by ops")},
	};
	FMcpIrApplyResult Made;
	TestTrue(FString::Printf(TEXT("ops by kind apply (%s)"), *Made.Error), Adapter->Apply(*B, Edit, Made));
	int32 Ops = 0;
	TestEqual(TEXT("Blueprint A matches B after one apply"), RoundTrip(*this, *A, *B, Ops), 0);
	TestTrue(TEXT("the diff had the call, its wire and its text"), Ops >= 2);

	// Material: B's roughness from a constant through a multiply; A starts empty.
	const TStrongObjectPtr<UMaterial> HeldMatA(NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_McpIrA")), RF_Transactional));
	const TStrongObjectPtr<UMaterial> HeldMatB(NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_McpIrB")), RF_Transactional));
	UMaterial* MatA = HeldMatA.Get();
	UMaterial* MatB = HeldMatB.Get();
	IMcpGraphIrAdapter* Material = IMcpGraphIrAdapter::Find(*MatB);
	const TArray<FMcpIrOp> Build = {
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("k"), {}, {}, {}, TEXT("MaterialExpressionConstant"), {}, FVector2D(-400, 0)},
		{EMcpIrOp::SetProp, TEXT("Expressions"), TEXT("k"), TEXT("R"), {}, {}, {}, TEXT("0.25")},
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("m"), {}, {}, {}, TEXT("MaterialExpressionMultiply"), {}, FVector2D(-200, 0)},
		{EMcpIrOp::Connect, TEXT("Expressions"), TEXT("k"), TEXT(""), TEXT("m"), TEXT("A")},
		{EMcpIrOp::Connect, TEXT("Expressions"), TEXT("m"), TEXT(""), TEXT("Material"), TEXT("MP_Roughness")},
	};
	FMcpIrApplyResult Built;
	const bool bBuilt = Material && Material->Apply(*MatB, Build, Built);
	if (!TestNotNull(TEXT("Material adapter"), Material) || !TestTrue(FString::Printf(TEXT("material ops apply (op %d: %s)"), Built.FailedOp, *Built.Error), bBuilt))
	{
		return false;
	}
	TestEqual(TEXT("Material A matches B after one apply"), RoundTrip(*this, *MatA, *MatB, Ops), 0);
	TestTrue(TEXT("the diff made the two expressions and their wires"), Ops >= 4);

	// Expressions that share a guid (copied in an older editor) are still two nodes, wired one to the other.
	TConstArrayView<TObjectPtr<UMaterialExpression>> Exprs = MCP_GET_MATERIAL_EXPRESSIONS(MatB);
	if (!TestEqual(TEXT("two expressions"), Exprs.Num(), 2))
	{
		return false;
	}
	Exprs[1]->MaterialExpressionGuid = Exprs[0]->MaterialExpressionGuid;
	const FString Guid = Exprs[0]->MaterialExpressionGuid.ToString(EGuidFormats::Digits);
	FMcpIrDocument Shared;
	FString ExportError;
	Material->Export(*MatB, Shared, ExportError);
	const FMcpIrGraph& Graph = Shared.Graphs[0];
	TestTrue(TEXT("a shared guid gives two ids"), Graph.FindNode(Guid + TEXT("~1")) && Graph.FindNode(Guid + TEXT("~2")));
	TestTrue(TEXT("and the wire joins the two, not a node to itself"), Graph.Edges.ContainsByPredicate([&Guid](const FMcpIrEdge& Edge)
		{ return Edge.FromNode == Guid + TEXT("~1") && Edge.ToNode == Guid + TEXT("~2"); }) && !Graph.Edges.ContainsByPredicate([](const FMcpIrEdge& Edge) { return Edge.FromNode == Edge.ToNode; }));
	FMcpIrApplyResult Moved;
	Material->Apply(*MatB, {{EMcpIrOp::MoveNode, TEXT("Expressions"), Guid + TEXT("~2"), {}, {}, {}, {}, {}, FVector2D(-100, 64)}}, Moved);
	TestEqual(TEXT("an op on guid~2 reaches the second"), Exprs[1]->MaterialExpressionEditorY, 64);

	// Pins go by the names export gives them: a mask's lone input is Input, a constant's unnamed output None (the
	// editing library's own lookup knows the first only as no name).
	const TStrongObjectPtr<UMaterial> HeldMatC(NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_McpIrC")), RF_Transactional));
	FMcpIrApplyResult Masked;
	const bool bMasked = Material->Apply(*HeldMatC, {
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("k"), {}, {}, {}, TEXT("MaterialExpressionConstant"), {}, FVector2D(-400, 0)},
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("c"), {}, {}, {}, TEXT("MaterialExpressionComponentMask"), {}, FVector2D(-200, 0)},
		{EMcpIrOp::Connect, TEXT("Expressions"), TEXT("k"), TEXT("None"), TEXT("c"), TEXT("Input")},
		{EMcpIrOp::Connect, TEXT("Expressions"), TEXT("c"), TEXT("None"), TEXT("Material"), TEXT("MP_Metallic")}}, Masked);
	TConstArrayView<TObjectPtr<UMaterialExpression>> Wired = MCP_GET_MATERIAL_EXPRESSIONS(HeldMatC);
	TestTrue(FString::Printf(TEXT("a mask's Input and None pins connect (op %d: %s)"), Masked.FailedOp, *Masked.Error),
		bMasked && Wired.Num() == 2 && Wired[1]->GetInput(0)->Expression == Wired[0]
		&& HeldMatC->GetExpressionInputForProperty(MP_Metallic)->Expression == Wired[1]);

	// Outputs with no names of their own (Vertex Color's five) go by their channels, so B is not the first output.
	FMcpIrApplyResult Channel;
	Material->Apply(*HeldMatC, {
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("v"), {}, {}, {}, TEXT("MaterialExpressionVertexColor"), {}, FVector2D(-400, 200)},
		{EMcpIrOp::Connect, TEXT("Expressions"), TEXT("v"), TEXT("B"), TEXT("Material"), TEXT("MP_Roughness")}}, Channel);
	FMcpIrDocument Channels;
	Material->Export(*HeldMatC, Channels, ExportError);
	TestTrue(FString::Printf(TEXT("a vertex colour's B output wires as B (op %d: %s)"), Channel.FailedOp, *Channel.Error),
		HeldMatC->GetExpressionInputForProperty(MP_Roughness)->OutputIndex == 3 && Channels.Graphs[0].Edges.ContainsByPredicate([](const FMcpIrEdge& Edge)
			{ return Edge.FromPin == TEXT("B") && Edge.ToPin == TEXT("MP_Roughness"); }));

	// A named reroute usage carries its declaration, so usages of two declarations are told apart, and set_prop moves one.
	const TStrongObjectPtr<UMaterial> HeldMatD(NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_McpIrD")), RF_Transactional));
	FMcpIrApplyResult Rerouted;
	Material->Apply(*HeldMatD, {
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("d1"), {}, {}, {}, TEXT("MaterialExpressionNamedRerouteDeclaration"), {}, FVector2D(-600, 0)},
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("d2"), {}, {}, {}, TEXT("MaterialExpressionNamedRerouteDeclaration"), {}, FVector2D(-600, 200)},
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("u"), {}, {}, {}, TEXT("MaterialExpressionNamedRerouteUsage"), {}, FVector2D(-300, 0)},
		{EMcpIrOp::SetProp, TEXT("Expressions"), TEXT("u"), TEXT("Declaration"), {}, {}, {}, TEXT("d2")}}, Rerouted);
	TConstArrayView<TObjectPtr<UMaterialExpression>> Reroutes = MCP_GET_MATERIAL_EXPRESSIONS(HeldMatD);
	const UMaterialExpressionNamedRerouteUsage* Usage = Reroutes.Num() == 3 ? Cast<UMaterialExpressionNamedRerouteUsage>(Reroutes[2]) : nullptr;
	FMcpIrDocument RerouteDoc;
	Material->Export(*HeldMatD, RerouteDoc, ExportError);
	const FMcpIrNode* UsageNode = Usage ? RerouteDoc.Graphs[0].FindNode(McpGraphIrMaterial::ExpressionId(*HeldMatD, *Usage)) : nullptr;
	TestTrue(FString::Printf(TEXT("a usage is set to and exports its declaration (op %d: %s)"), Rerouted.FailedOp, *Rerouted.Error),
		Usage && Usage->Declaration == Reroutes[1] && UsageNode && UsageNode->Props.FindRef(TEXT("Declaration")) == McpGraphIrMaterial::ExpressionId(*HeldMatD, *Reroutes[1]));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphIrMaterialUndoTest, "EngineWire.AssetWorkflow.GraphIr.MaterialUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A connect writes into the input of the expression it wires to, so undo after an apply puts back the wire it replaced;
// a set_prop whose text does not read leaves the setting as it was, none of it half written.
bool FMcpGraphIrMaterialUndoTest::RunTest(const FString&)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("No editor transaction buffer; undo cannot be checked here."));
		return false;
	}
	const TStrongObjectPtr<UMaterial> Held(NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_McpIrUndo")), RF_Transactional));
	UMaterial* Mat = Held.Get();
	IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(*Mat);
	FMcpIrApplyResult Built;
	const bool bBuilt = Adapter && Adapter->Apply(*Mat, {
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("k1"), {}, {}, {}, TEXT("MaterialExpressionConstant"), {}, FVector2D(-400, 0)},
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("k2"), {}, {}, {}, TEXT("MaterialExpressionConstant"), {}, FVector2D(-400, 200)},
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("m"), {}, {}, {}, TEXT("MaterialExpressionMultiply"), {}, FVector2D(-200, 0)},
		{EMcpIrOp::AddNode, TEXT("Expressions"), TEXT("c"), {}, {}, {}, TEXT("MaterialExpressionConstant3Vector"), {}, FVector2D(-400, 400)},
		{EMcpIrOp::Connect, TEXT("Expressions"), TEXT("k1"), TEXT("None"), TEXT("m"), TEXT("A")}}, Built);
	TConstArrayView<TObjectPtr<UMaterialExpression>> Made = MCP_GET_MATERIAL_EXPRESSIONS(Mat);
	if (!TestTrue(FString::Printf(TEXT("builds (op %d: %s)"), Built.FailedOp, *Built.Error), bBuilt && Made.Num() == 4))
	{
		return false;
	}
	UMaterialExpression* K1 = Made[0];
	UMaterialExpression* K2 = Made[1];
	UMaterialExpression* M = Made[2];
	UMaterialExpressionConstant3Vector* Color = Cast<UMaterialExpressionConstant3Vector>(Made[3]);
	TestTrue(TEXT("k1 feeds m.A"), M->GetInput(0)->Expression == K1);

	GEditor->Trans->Reset(FText::FromString(TEXT("Mcp graph IR undo test")));
	FMcpIrApplyResult Rewired;
	Adapter->Apply(*Mat, {{EMcpIrOp::Connect, TEXT("Expressions"), McpGraphIrMaterial::ExpressionId(*Mat, *K2), TEXT("None"), McpGraphIrMaterial::ExpressionId(*Mat, *M), TEXT("A")}}, Rewired);
	TestTrue(FString::Printf(TEXT("k2 now feeds m.A (op %d: %s)"), Rewired.FailedOp, *Rewired.Error), M->GetInput(0)->Expression == K2);
	GEditor->UndoTransaction();
	TestTrue(TEXT("undo puts back the wire the connect replaced"), M->GetInput(0)->Expression == K1);

	FMcpIrApplyResult Refused;
	const FLinearColor Was = Color ? Color->Constant : FLinearColor();
	const bool bSet = Color && Adapter->Apply(*Mat, {{EMcpIrOp::SetProp, TEXT("Expressions"), McpGraphIrMaterial::ExpressionId(*Mat, *Color), TEXT("Constant"), {}, {}, {},
		TEXT("not a colour")}}, Refused);
	TestFalse(TEXT("text that does not read is refused"), bSet);
	TestTrue(FString::Printf(TEXT("and changes nothing, R included (%s)"), *Refused.Error), Color && Color->Constant == Was);
	GEditor->Trans->Reset(FText::FromString(TEXT("Mcp graph IR undo test")));
	return true;
}
#endif
