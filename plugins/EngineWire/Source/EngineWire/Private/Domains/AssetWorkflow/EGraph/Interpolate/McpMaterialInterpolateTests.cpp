// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/EGraph/Interpolate/McpMaterialInterpolate.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Foundation/BridgeHelpers/Assets/McpMaterialRecompile.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialInterpolateTest, "EngineWire.AssetWorkflow.MaterialEGraph.Interpolate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// frac(uv * 4 + 0.25) and frac(vertex colour * vertex colour): the affine part of the first goes to the vertex shader
// through one Vertex Interpolator; the product of two varying values is not affine and stays per pixel; and the
// material compiles with fewer pixel-shader instructions.
bool FMcpMaterialInterpolateTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	const TStrongObjectPtr<UMaterial> Held(NewObject<UMaterial>(GetTransientPackage(), TEXT("M_EGraphInterpolateTest"), RF_Transient));
	UMaterial* Material = Held.Get();
	auto Make = [Material](UClass* Class, int32 X, int32 Y = 0) { return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class, X, Y); };
	UMaterialExpressionMultiply* Tile = Cast<UMaterialExpressionMultiply>(Make(UMaterialExpressionMultiply::StaticClass(), -800));
	Tile->ConstB = 4.0f;
	UMaterialExpressionAdd* Shift = Cast<UMaterialExpressionAdd>(Make(UMaterialExpressionAdd::StaticClass(), -600));
	Shift->ConstB = 0.25f;
	UMaterialExpression* Fraction = Make(UMaterialExpressionFrac::StaticClass(), -400);
	UMaterialEditingLibrary::ConnectMaterialExpressions(Make(UMaterialExpressionTextureCoordinate::StaticClass(), -1000), TEXT(""), Tile, TEXT("A"));
	UMaterialEditingLibrary::ConnectMaterialExpressions(Tile, TEXT(""), Shift, TEXT("A"));
	UMaterialEditingLibrary::ConnectMaterialExpressions(Shift, TEXT(""), Fraction, TEXT(""));
	UMaterialEditingLibrary::ConnectMaterialProperty(Fraction, TEXT(""), MP_EmissiveColor);
	UMaterialExpression* Color = Make(UMaterialExpressionVertexColor::StaticClass(), -1000, 300);
	UMaterialExpression* Square = Make(UMaterialExpressionMultiply::StaticClass(), -600, 300);
	UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("R"), Square, TEXT("A"));
	UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("R"), Square, TEXT("B"));
	UMaterialEditingLibrary::ConnectMaterialProperty(Square, TEXT(""), MP_Roughness);
	McpRecompileMaterialHost(Material);
	const FMaterialStatistics Before = UMaterialEditingLibrary::GetStatistics(Material);

	IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(*Material);
	FMcpIrDocument Doc;
	FString Error;
	FMcpEGraph Graph(&Analysis());
	McpIrEGraph::FLowering Lowering;
	if (!TestNotNull(TEXT("the material adapter"), Adapter) || !TestTrue(FString::Printf(TEXT("exports and lowers (%s)"), *Error),
		Adapter->Export(*Material, Doc, Error) && Lower(Doc, LiveWidths(*Material), Graph, Lowering, Error)))
	{
		return false;
	}
	TArray<FMcpEClassId> Roots;
	for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
	{
		Roots.Add(Consumer.Class);
	}
	const FMcpNodeCost Cost = CostFunction(DefaultCosts());
	const FMcpExtraction Best = McpExtract(Graph, Roots, Cost, EMcpExtractMode::ExactDag);
	FWriteOptions Options;
	const FInterpolatePlan Plan = PlanInterpolation(*Doc.FindGraph(TEXT("Expressions")), Graph, Lowering, Best, Cost, 8, 1.0);
	Options.Interpolate = Plan.Classes;
	TestEqual(TEXT("one value interpolated (uv * 4 + 0.25), two components"), Plan.Classes.Num() * 10 + Plan.Components, 12);
	TArray<FMcpIrOp> Ops;
	McpIrEGraph::FWriteStats Stats;
	FMcpIrApplyResult Applied;
	TestTrue(FString::Printf(TEXT("writes and applies (%s%s)"), *Error, *Applied.Error),
		Write(Doc, Graph, Lowering, Best, Options, Ops, Stats, Error) && Adapter->Apply(*Material, Ops, Applied));
	UMaterialExpressionVertexInterpolator* Interpolator = nullptr;
	for (UMaterialExpression* Expression : MCP_GET_MATERIAL_EXPRESSIONS(Material))
	{
		Interpolator = Interpolator ? Interpolator : Cast<UMaterialExpressionVertexInterpolator>(Expression);
	}
	TestTrue(TEXT("frac reads a vertex interpolator fed by the affine uv math"), Interpolator && Fraction->GetInput(0)->Expression == Interpolator
		&& Interpolator->GetInput(0)->Expression == Shift);
	TestTrue(TEXT("roughness still squares the vertex colour per pixel"), Material->GetExpressionInputForProperty(MP_Roughness)->Expression == Square);
	const FMaterialStatistics After = UMaterialEditingLibrary::GetStatistics(Material);
	if (Before.NumPixelShaderInstructions > 0)
	{
		TestTrue(FString::Printf(TEXT("fewer pixel-shader instructions (%d -> %d)"), Before.NumPixelShaderInstructions, After.NumPixelShaderInstructions),
			After.NumPixelShaderInstructions < Before.NumPixelShaderInstructions);
	}
	return true;
}
#endif
