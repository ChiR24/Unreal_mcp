// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialEGraphWriteTest, "EngineWire.AssetWorkflow.MaterialEGraph.Write",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMaterialEGraphWriteTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	FString Error;
	McpIrEGraph::FWriteStats Stats;
	// Two expressions of one kind and settings over different inputs (a transform of a transform) are two values:
	// each keeps its own input, none is written as the other (a cycle the compiler calls reentrant).
	const TStrongObjectPtr<UMaterial> HeldTwice(NewObject<UMaterial>(GetTransientPackage(), TEXT("M_EGraphLiveTwice"), RF_Transient));
	UMaterial* Twice = HeldTwice.Get();
	UMaterialExpression* Inner = UMaterialEditingLibrary::CreateMaterialExpression(Twice, UMaterialExpressionTransform::StaticClass(), -800, 0);
	UMaterialExpression* Outer = UMaterialEditingLibrary::CreateMaterialExpression(Twice, UMaterialExpressionTransform::StaticClass(), -600, 0);
	UMaterialExpressionMultiply* One = Cast<UMaterialExpressionMultiply>(UMaterialEditingLibrary::CreateMaterialExpression(Twice, UMaterialExpressionMultiply::StaticClass(), -400, 0));
	One->ConstB = 1.0f;
	UMaterialEditingLibrary::ConnectMaterialExpressions(UMaterialEditingLibrary::CreateMaterialExpression(Twice, UMaterialExpressionVertexColor::StaticClass(), -1000, 0), TEXT(""), Inner, TEXT(""));
	UMaterialEditingLibrary::ConnectMaterialExpressions(Inner, TEXT(""), Outer, TEXT(""));
	UMaterialEditingLibrary::ConnectMaterialExpressions(Outer, TEXT(""), One, TEXT("A"));
	UMaterialEditingLibrary::ConnectMaterialProperty(One, TEXT(""), MP_EmissiveColor);
	IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(*Twice);
	if (!TestNotNull(TEXT("the material adapter"), Adapter))
	{
		return false;
	}
	FMcpIrDocument TwiceDoc;
	FMcpEGraph TwiceGraph(&Analysis());
	McpIrEGraph::FLowering TwiceLowering;
	TArray<FMcpIrOp> TwiceOps;
	FMcpIrApplyResult TwiceApplied;
	const bool bTwice = Adapter->Export(*Twice, TwiceDoc, Error) && Lower(TwiceDoc, LiveWidths(*Twice), TwiceGraph, TwiceLowering, Error);
	if (!TestTrue(FString::Printf(TEXT("exports and lowers (%s)"), *Error), bTwice && TwiceLowering.Consumers.Num() > 0))
	{
		return false;
	}
	McpRunEqualitySaturation(TwiceGraph, Rules());
	TArray<FMcpEClassId> Roots;
	for (const McpIrEGraph::FConsumer& Consumer : TwiceLowering.Consumers)
	{
		Roots.Add(Consumer.Class);
	}
	const FMcpExtraction TwiceBest = McpExtract(TwiceGraph, Roots, CostFunction(DefaultCosts()), EMcpExtractMode::ExactDag);
	const bool bWritten = TwiceBest.bOk && Write(TwiceDoc, TwiceGraph, TwiceLowering, TwiceBest, FWriteOptions(), TwiceOps, Stats, Error);
	const bool bApplied = bWritten && Adapter->Apply(*Twice, TwiceOps, TwiceApplied);
	TestTrue(FString::Printf(TEXT("extracts, writes and applies (extract %d %s; write %d %s; apply op %d %s)"), TwiceBest.bOk, *TwiceBest.Error,
		bWritten, *Error, TwiceApplied.FailedOp, *TwiceApplied.Error), bApplied);
	TestTrue(TEXT("each transform keeps its own input, and the multiply by one is gone"), Outer->GetInput(0)->Expression == Inner
		&& Inner->GetInput(0)->Expression && Inner->GetInput(0)->Expression->IsA<UMaterialExpressionVertexColor>()
		&& Twice->GetExpressionInputForProperty(MP_EmissiveColor)->Expression == Outer);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialEGraphExactRulesTest, "EngineWire.AssetWorkflow.MaterialEGraph.ExactRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Without fast math only rules exact bit for bit run: sqrt(a * a) overflows to infinity for |a| over 1.8e19 and
// lerp(a, b, 0) is NaN for an infinite b, so neither is rewritten; with fast math both are.
bool FMcpMaterialEGraphExactRulesTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	FString Error;
	FRuleOptions Exact;
	Exact.bFastMath = false;
	FMcpEGraph Inexact(&Analysis());
	FMcpTerm Root, Lerped, Abs0, Turned;
	FMcpTerm::Parse(TEXT("(OneMinus (OneMinus (Mask R (X:MaterialExpressionVertexColor k))))"), Turned, Error);
	FMcpTerm::Parse(TEXT("(Sqrt (Mul (Mask R (X:MaterialExpressionVertexColor k)) (Mask R (X:MaterialExpressionVertexColor k))))"), Root, Error);
	FMcpTerm::Parse(TEXT("(Lerp (Mask R (X:MaterialExpressionVertexColor k)) (Mask G (X:MaterialExpressionVertexColor k)) 0)"), Lerped, Error);
	FMcpTerm::Parse(TEXT("(Abs (Mask R (X:MaterialExpressionVertexColor k)))"), Abs0, Error);
	const FMcpEClassId RootClass = Inexact.AddTerm(Root);
	const FMcpEClassId LerpClass = Inexact.AddTerm(Lerped);
	const FMcpEClassId AbsClass = Inexact.AddTerm(Abs0);
	const FMcpEClassId Source = Inexact.AddTerm(Lerped.Children[0]);
	const FMcpEClassId TurnedClass = Inexact.AddTerm(Turned);
	McpRunEqualitySaturation(Inexact, Rules(Exact));
	TestFalse(TEXT("strict keeps sqrt(a * a)"), Inexact.Equivalent(RootClass, AbsClass));
	TestFalse(TEXT("strict keeps lerp(a, b, 0)"), Inexact.Equivalent(LerpClass, Source));
	TestFalse(TEXT("strict keeps 1 - (1 - a), which loses a small a"), Inexact.Equivalent(TurnedClass, Source));
	McpRunEqualitySaturation(Inexact, Rules());
	TestTrue(TEXT("fast math takes sqrt(a * a) = |a|"), Inexact.Equivalent(RootClass, AbsClass));
	TestTrue(TEXT("fast math takes lerp(a, b, 0) = a"), Inexact.Equivalent(LerpClass, Source));
	TestTrue(TEXT("fast math takes 1 - (1 - a) = a"), Inexact.Equivalent(TurnedClass, Source));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialEGraphSwitchTest, "EngineWire.AssetWorkflow.MaterialEGraph.StaticSwitchDefault",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Two materials that differ in the way a static switch parameter stands draw two different things, in both readings: with
// parameter defaults in the key, and without (an instance of a shared parent does not set the switch).
bool FMcpMaterialEGraphSwitchTest::RunTest(const FString& Parameters)
{
	using namespace McpMaterialEGraph;
	FLowerOptions Loose;
	Loose.bParameterDefaultsInKey = false;
	for (const FLowerOptions& Options : {FLowerOptions(), Loose})
	{
		FMcpEGraph Graph(&Analysis());
		TArray<FMcpEClassId> Emissive;
		FString Error;
		for (const bool bOn : {true, false, true})
		{
			const TStrongObjectPtr<UMaterial> Held(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
			UMaterialExpressionStaticSwitchParameter* Switch = Cast<UMaterialExpressionStaticSwitchParameter>(UMaterialEditingLibrary::CreateMaterialExpression(Held.Get(), UMaterialExpressionStaticSwitchParameter::StaticClass(), -400, 0));
			Switch->ParameterName = TEXT("Wet");
			Switch->DefaultValue = bOn;
			UMaterialEditingLibrary::ConnectMaterialExpressions(UMaterialEditingLibrary::CreateMaterialExpression(Held.Get(), UMaterialExpressionVertexColor::StaticClass(), -800, 0), TEXT(""), Switch, TEXT("True"));
			UMaterialEditingLibrary::ConnectMaterialExpressions(UMaterialEditingLibrary::CreateMaterialExpression(Held.Get(), UMaterialExpressionConstant::StaticClass(), -800, 200), TEXT(""), Switch, TEXT("False"));
			UMaterialEditingLibrary::ConnectMaterialProperty(Switch, TEXT(""), MP_EmissiveColor);
			IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(*Held);
			FMcpIrDocument Doc;
			McpIrEGraph::FLowering Lowering;
			const bool bLowered = Adapter && Adapter->Export(*Held, Doc, Error) && Lower(Doc, LiveWidths(*Held), Graph, Lowering, Error, Options);
			if (!TestTrue(FString::Printf(TEXT("exports and lowers (%s)"), *Error), bLowered && Lowering.Consumers.Num() > 0))
			{
				return false;
			}
			Emissive.Add(Lowering.Consumers[0].Class);
		}
		McpRunEqualitySaturation(Graph, Rules());
		TestFalse(TEXT("on and off are two materials"), Graph.Equivalent(Emissive[0], Emissive[1]));
		TestTrue(TEXT("on and on are one"), Graph.Equivalent(Emissive[0], Emissive[2]));
	}
	return true;
}
#endif
