// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/EGraph/Library/McpMaterialLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Assets/McpMaterialRecompile.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialLibraryTest, "EngineWire.AssetWorkflow.MaterialEGraph.Library",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Four real materials remap a vertex colour channel from [-1, 1] to [0, 1] (x * 0.5 + 0.5) and scale it by a constant
// k of their own, one of them written 0.5 + 0.5 * x. Saturation distributes and folds (x * 0.5 + 0.5) * k into
// x * c + c with c = 0.5 k, so library learning finds one function of one input, the vertex colour inside it, over all
// four; the set is smaller as graphs with its body counted once.
bool FMcpMaterialLibraryTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	TArray<TStrongObjectPtr<UMaterial>> Held;
	TArray<UMaterial*> Materials;
	const float Scales[] = {0.2f, 0.3f, 0.7f, 0.9f};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_EGraphLibraryTest")), RF_Transient);
		Held.Emplace(Material);
		Materials.Add(Material);
		auto Make = [Material](UClass* Class, int32 X) { return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class, X, 0); };
		auto Constant = [&Make](float Value, int32 X)
		{
			UMaterialExpressionConstant* Made = Cast<UMaterialExpressionConstant>(Make(UMaterialExpressionConstant::StaticClass(), X));
			Made->R = Value;
			return Made;
		};
		UMaterialExpression* Color = Make(UMaterialExpressionVertexColor::StaticClass(), -1000);
		UMaterialExpression* Half = Make(UMaterialExpressionMultiply::StaticClass(), -800);
		UMaterialExpression* Shift = Make(UMaterialExpressionAdd::StaticClass(), -600);
		UMaterialExpression* Scale = Make(UMaterialExpressionMultiply::StaticClass(), -400);
		const bool bSwapped = Index == 3;
		UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("R"), Half, bSwapped ? TEXT("B") : TEXT("A"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Constant(0.5f, -900), TEXT(""), Half, bSwapped ? TEXT("A") : TEXT("B"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Half, TEXT(""), Shift, bSwapped ? TEXT("B") : TEXT("A"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Constant(0.5f, -700), TEXT(""), Shift, bSwapped ? TEXT("A") : TEXT("B"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Shift, TEXT(""), Scale, TEXT("A"));
		UMaterialEditingLibrary::ConnectMaterialExpressions(Constant(Scales[Index], -500), TEXT(""), Scale, TEXT("B"));
		UMaterialEditingLibrary::ConnectMaterialProperty(Scale, TEXT(""), MP_Roughness);
		McpRecompileMaterialHost(Material);
	}
	FLearned Learned;
	FString Error;
	FMcpRunnerLimits Limits;
	Limits.MaxIterations = 8;
	if (!TestTrue(FString::Printf(TEXT("learns (%s)"), *Error), LearnMaterialFunctions(Materials, MaterialLibraryOptions(), Limits, Learned, Error)))
	{
		return false;
	}
	const FMcpLibrary* Remap = Learned.Library.Libraries.FindByPredicate([&Learned](const FMcpLibrary& Library)
	{
		TSet<int32> Users;
		for (int32 Root : Library.Roots)
		{
			Users.Add(Learned.RootMaterial[Root]);
		}
		return Users.Num() == 4 && Library.Arity == 1 && Library.Body.ToString().Contains(TEXT("VertexColor"));
	});
	FString Found;
	for (const FMcpLibrary& Library : Learned.Library.Libraries)
	{
		Found += FString::Printf(TEXT(" %s in %d root(s);"), *Library.Body.ToString(), Library.Roots.Num());
	}
	TestNotNull(FString::Printf(TEXT("one function of one input used by all four materials, the swapped one too (found:%s)"), *Found), Remap);
	TestTrue(FString::Printf(TEXT("the set is smaller as graphs (%.0f to %.0f)"), Learned.Library.DagBefore, Learned.Library.DagAfter),
		Learned.Library.DagAfter < Learned.Library.DagBefore);
	return true;
}
#endif
