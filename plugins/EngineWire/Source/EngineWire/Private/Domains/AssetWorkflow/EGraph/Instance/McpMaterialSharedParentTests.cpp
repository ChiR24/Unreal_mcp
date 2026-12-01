// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEquivalence.h"
#include "Foundation/BridgeHelpers/Assets/McpMaterialRecompile.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialSharedParentTest, "EngineWire.AssetWorkflow.MaterialEGraph.SharedParent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Roughness = r * k + c (or c + k' * r, written the other way round), base colour a constant colour; or r * g.
UMaterial* MakeMaterial(TArray<TStrongObjectPtr<UMaterial>>& Held, int32 Shape, float Scale, float Shift, const FLinearColor& Tint)
{
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_EGraphSharedTest")), RF_Transient);
	Held.Emplace(Material);
	auto Make = [Material](UClass* Class, int32 X, int32 Y = 0) { return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class, X, Y); };
	UMaterialExpression* Color = Make(UMaterialExpressionVertexColor::StaticClass(), -1000);
	UMaterialExpressionMultiply* Scaled = Cast<UMaterialExpressionMultiply>(Make(UMaterialExpressionMultiply::StaticClass(), -700));
	UMaterialExpressionAdd* Sum = Cast<UMaterialExpressionAdd>(Make(UMaterialExpressionAdd::StaticClass(), -400));
	UMaterialExpressionConstant* Constant = Cast<UMaterialExpressionConstant>(Make(UMaterialExpressionConstant::StaticClass(), -700, 200));
	if (Shape == 0)
	{
		// r * k (k the multiply's own B) + c (a Constant expression).
		Scaled->ConstB = Scale;
		Constant->R = Shift;
		UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("R"), Scaled, TEXT("A"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Scaled, TEXT(""), Sum, TEXT("A"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Constant, TEXT(""), Sum, TEXT("B"));
	}
	else if (Shape == 1)
	{
		// c + k * r: both constants Constant expressions, every operand the other way round.
		UMaterialExpressionConstant* Factor = Cast<UMaterialExpressionConstant>(Make(UMaterialExpressionConstant::StaticClass(), -900, 200));
		Factor->R = Scale;
		Constant->R = Shift;
		UMaterialEditingLibrary::ConnectMaterialExpressions(Factor, TEXT(""), Scaled, TEXT("A"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("R"), Scaled, TEXT("B"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Constant, TEXT(""), Sum, TEXT("A"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Scaled, TEXT(""), Sum, TEXT("B"));
	}
	else
	{
		// r * g: not the same thing up to constants.
		UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("R"), Scaled, TEXT("A"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("G"), Scaled, TEXT("B"));
		Sum->ConstB = Shift;
		UMaterialEditingLibrary::ConnectMaterialExpressions(Scaled, TEXT(""), Sum, TEXT("A"));
	}
	UMaterialEditingLibrary::ConnectMaterialProperty(Sum, TEXT(""), MP_Roughness);
	UMaterialExpressionConstant3Vector* Base = Cast<UMaterialExpressionConstant3Vector>(Make(UMaterialExpressionConstant3Vector::StaticClass(), -400, 400));
	Base->Constant = Tint;
	UMaterialEditingLibrary::ConnectMaterialProperty(Base, TEXT(""), MP_BaseColor);
	McpRecompileMaterialHost(Material);
	return Material;
}
} // namespace

// Three materials: r * 0.5 + 0.5 with a red base colour, 0.25 + 0.75 * r (operands swapped, constants in Constant
// expressions) with a green one, and r * g + 0.5. The first, as a pattern over its constants, matches the second in
// the saturated e-graph with the second's values at its sites and does not match the third; the parent gets a scalar
// for each differing constant and one vector for the colour, and compiles; an instance of it setting the second's
// values compiles no permutation of its own.
bool FMcpMaterialSharedParentTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	TArray<TStrongObjectPtr<UMaterial>> Held;
	UMaterial* First = MakeMaterial(Held, 0, 0.5f, 0.5f, FLinearColor(1.0f, 0.0f, 0.0f));
	UMaterial* Second = MakeMaterial(Held, 1, 0.75f, 0.25f, FLinearColor(0.0f, 1.0f, 0.0f));
	UMaterial* Third = MakeMaterial(Held, 2, 0.5f, 0.5f, FLinearColor(1.0f, 0.0f, 0.0f));

	FLowerOptions Loose;
	Loose.bParameterDefaultsInKey = false;
	FMcpEGraph Graph(&Analysis());
	TArray<FRead> Reads;
	FMcpRunReport Report;
	TArray<FString> Skipped;
	FMcpRunnerLimits Limits;
	Limits.MaxIterations = 8;
	ReadAll({First, Second, Third}, Loose, Limits, Graph, Reads, Report, Skipped);
	if (!TestEqual(TEXT("three materials read"), Reads.Num(), 3))
	{
		return false;
	}
	// Equal settings read as equal: no setting names the material itself (its editor-only data is its own subobject).
	TestEqual(TEXT("two materials with the same settings have the same settings text"), Reads[0].Settings, Reads[1].Settings);
	IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(*First);
	FMcpIrDocument Doc;
	FSitePattern Pattern;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("the first lowers as a pattern (%s)"), *Error), Adapter && Adapter->Export(*First, Doc, Error)
		&& LowerPattern(Doc, LiveWidths(*First), Pattern, Error)))
	{
		return false;
	}
	TestEqual(TEXT("sites: the multiply's B, the constant, three colour components"), Pattern.Sites.Num(), 5);
	const FSiteMatch Self = MatchPattern(Pattern, Graph, Reads[0].Lowering);
	const FSiteMatch Other = MatchPattern(Pattern, Graph, Reads[1].Lowering);
	const FSiteMatch Unlike = MatchPattern(Pattern, Graph, Reads[2].Lowering);
	TestTrue(TEXT("the pattern matches its own material"), Self.bMatched);
	TestTrue(FString::Printf(TEXT("the pattern matches the material written the other way round (%s)"), *Other.Why), Other.bMatched);
	TestFalse(TEXT("the pattern does not match r * g"), Unlike.bMatched);
	if (!Other.bMatched)
	{
		return false;
	}
	TSet<int32> Varying;
	TArray<double> Bound;
	for (int32 Site = 0; Site < Pattern.Sites.Num(); ++Site)
	{
		const double* Value = Other.Values.Find(Site);
		Bound.Add(Value ? *Value : -1.0);
		if (Value && *Value != Pattern.Sites[Site].Value)
		{
			Varying.Add(Site);
		}
	}
	Bound.Sort();
	TestEqual(TEXT("the second's values at the sites: 0, 0, 0.25, 0.75, 1"), FString::JoinBy(Bound, TEXT(","), [](double V) { return FString::SanitizeFloat(V); }),
		TEXT("0.0,0.0,0.25,0.75,1.0"));
	TArray<FSharedParameter> Shared;
	TArray<FMcpIrOp> Ops;
	TestTrue(FString::Printf(TEXT("parent ops (%s)"), *Error), ParentOps(*Doc.FindGraph(TEXT("Expressions")), Pattern, Varying, Shared, Ops, Error));
	int32 Scalars = 0, Vectors = 0;
	for (const FSharedParameter& Parameter : Shared)
	{
		(Parameter.bVector ? Vectors : Scalars) += 1;
	}
	TestEqual(TEXT("two scalars and one vector"), Scalars * 10 + Vectors, 21);
	FMcpIrApplyResult Applied;
	const bool bApplied = Adapter->Apply(*First, Ops, Applied); // run first, so the message carries its error
	if (!TestTrue(FString::Printf(TEXT("the ops apply (%s)"), *Applied.Error), bApplied))
	{
		return false;
	}
	McpRecompileMaterialHost(First);
	int32 ScalarParameters = 0, VectorParameters = 0;
	for (UMaterialExpression* Expression : MCP_GET_MATERIAL_EXPRESSIONS(First))
	{
		ScalarParameters += Expression->IsA<UMaterialExpressionScalarParameter>();
		VectorParameters += Expression->IsA<UMaterialExpressionVectorParameter>();
		TestFalse(TEXT("no constant is left"), Expression->IsA<UMaterialExpressionConstant>() || Expression->IsA<UMaterialExpressionConstant3Vector>());
	}
	TestEqual(TEXT("the parent reads two scalar parameters and one vector"), ScalarParameters * 10 + VectorParameters, 21);
	const McpMaterialEGraph::FStats Stats = Measure(*First);
	TestTrue(FString::Printf(TEXT("the parent compiles (%s)"), *FString::Join(Stats.Errors, TEXT("; "))), Stats.Errors.Num() == 0);
	// Each new parameter is one of the constants the two materials differ in.
	for (const FSharedParameter& Parameter : Shared)
	{
		const TArray<double> Value = MemberValue(Parameter, Other.Values);
		TestTrue(FString::Printf(TEXT("%s takes the second's value"), *Parameter.Name), Value != Parameter.Default);
	}
	return true;
}
#endif
