// Copyright (c) 2025 EngineWire Contributors
//
// The run check behind a Blueprint rewrite (CompareFunction): with fast math two results may differ a little, and an
// infinity on one side is not a little. Taken as a tolerance it let any value pass.

#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraphLive.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBlueprintEGraphRunTest, "EngineWire.AssetWorkflow.BlueprintEGraph.RunCheck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpBlueprintEGraphRunTest
{
UK2Node_CallFunction* MathCall(UEdGraph* Graph, const TCHAR* Function)
{
	FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
	UK2Node_CallFunction* Call = Creator.CreateNode();
	Call->SetFromFunction(UKismetMathLibrary::StaticClass()->FindFunctionByName(Function));
	Creator.Finalize();
	return Call;
}

// A Blueprint with Grow(X), which gives X * X, held to at most Most when that is given. Null when it did not compile.
UBlueprint* Growing(UPackage* Package, const TCHAR* Name, const TCHAR* Most)
{
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, Name, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	UEdGraph* Graph = Blueprint ? FBlueprintEditorUtils::CreateNewGraph(Blueprint, TEXT("Grow"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass()) : nullptr;
	if (!Graph)
	{
		return nullptr;
	}
	FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Graph, true, nullptr);
	TArray<UK2Node_FunctionEntry*> Entries;
	Graph->GetNodesOfClass(Entries);
	UK2Node_FunctionResult* Result = Entries.Num() == 1 ? FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entries[0]) : nullptr;
	if (!Result)
	{
		return nullptr;
	}
	FEdGraphPinType Real;
	Real.PinCategory = UEdGraphSchema_K2::PC_Real;
	Real.PinSubCategory = UEdGraphSchema_K2::PC_Double;
	UEdGraphPin* X = Entries[0]->CreateUserDefinedPin(TEXT("X"), Real, EGPD_Output);
	UEdGraphPin* Out = Result->CreateUserDefinedPin(TEXT("Out"), Real, EGPD_Input);
	UK2Node_CallFunction* Square = MathCall(Graph, TEXT("Multiply_DoubleDouble"));
	X->MakeLinkTo(Square->FindPinChecked(TEXT("A")));
	X->MakeLinkTo(Square->FindPinChecked(TEXT("B")));
	UEdGraphPin* Value = Square->GetReturnValuePin();
	if (Most)
	{
		UK2Node_CallFunction* Held = MathCall(Graph, TEXT("FMin"));
		Value->MakeLinkTo(Held->FindPinChecked(TEXT("A")));
		Held->FindPinChecked(TEXT("B"))->DefaultValue = Most;
		Value = Held->GetReturnValuePin();
	}
	Value->MakeLinkTo(Out);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	return McpSafeCompileBlueprint(Blueprint) ? Blueprint : nullptr;
}
} // namespace McpBlueprintEGraphRunTest

bool FMcpBlueprintEGraphRunTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpBlueprintEGraphRunTest;
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpBlueprintEGraphGrow_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	UBlueprint* Free = Growing(Package, TEXT("BP_GrowFree"), nullptr);
	UBlueprint* Again = Growing(Package, TEXT("BP_GrowAgain"), nullptr);
	UBlueprint* Held = Growing(Package, TEXT("BP_GrowHeld"), TEXT("1.0e307"));
	if (TestTrue(TEXT("three Blueprints with Grow"), Free && Again && Held))
	{
		// One of the edge samples is 1e300: squared, an infinity on one side and 1e307 on the other.
		const McpBlueprintEGraph::FRunCheck Same = McpBlueprintEGraph::CompareFunction(*Free->GeneratedClass.Get(), *Again->GeneratedClass.Get(), TEXT("Grow"), 32, true);
		TestTrue(TEXT("the same function agrees with itself, infinity and all: ") + Same.FirstMismatch, Same.Samples == 32 && Same.Mismatches == 0);
		const McpBlueprintEGraph::FRunCheck Other = McpBlueprintEGraph::CompareFunction(*Free->GeneratedClass.Get(), *Held->GeneratedClass.Get(), TEXT("Grow"), 32, true);
		TestTrue(TEXT("an infinity that became a number is a mismatch: ") + Other.FirstMismatch, Other.Mismatches > 0 && Other.FirstMismatch.Contains(TEXT("inf")));
	}
	for (UBlueprint* Each : {Free, Again, Held})
	{
		McpLetGoBlueprint(Each);
	}
	Package->MarkAsGarbage();
	return true;
}
#endif
