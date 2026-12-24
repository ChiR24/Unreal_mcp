// Copyright (c) 2025 EngineWire Contributors
//
// Checking a Blueprint rewrite by running it (McpBlueprintEGraphLive.h): the function graph before and after is called
// on the default objects of two transient twins with the same inputs, and every output is compared; and the twins.

#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraphLive.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Editor.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "K2Node.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_Knot.h"
#include "Math/RandomStream.h"
#include "McpGraphIr.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace McpBlueprintEGraph
{
namespace
{
bool IsValueProperty(const FProperty& Property)
{
	return Property.IsA<FDoubleProperty>() || Property.IsA<FFloatProperty>() || Property.IsA<FIntProperty>() || Property.IsA<FBoolProperty>();
}

bool IsOutput(const FProperty& Property)
{
	return Property.HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm) && !Property.HasAnyPropertyFlags(CPF_ReferenceParm);
}

// The Index-th input value for a property: edge values first, then the stream.
void SetInput(const FProperty& Property, void* Container, int32 Sample, FRandomStream& Stream, bool bTolerant)
{
	static const double Edges[] = {0.0, -0.0, 1.0, -1.0, 0.5, 2.0, -3.75, 1e-300, 1e300, 123456.789, 1.0 / 3.0};
	static const double Unbounded[] = {TNumericLimits<double>::Max() * 2.0, -TNumericLimits<double>::Max() * 2.0, FMath::Sqrt(-1.0)};
	static const int32 IntEdges[] = {0, 1, -1, 2, 7, MAX_int32, MIN_int32};
	void* Value = Property.ContainerPtrToValuePtr<void>(Container);
	if (const FBoolProperty* Bool = CastField<FBoolProperty>(&Property))
	{
		Bool->SetPropertyValue(Value, Sample < 2 ? Sample == 1 : Stream.RandRange(0, 1) == 1);
		return;
	}
	if (const FIntProperty* Int = CastField<FIntProperty>(&Property))
	{
		Int->SetPropertyValue(Value, Sample < UE_ARRAY_COUNT(IntEdges) ? IntEdges[Sample] : Stream.RandRange(-100000, 100000));
		return;
	}
	double D = Sample < UE_ARRAY_COUNT(Edges) ? Edges[Sample] : Stream.FRandRange(-1000.0, 1000.0);
	const int32 Extra = Sample - UE_ARRAY_COUNT(Edges);
	if (!bTolerant && Extra >= 0 && Extra < UE_ARRAY_COUNT(Unbounded))
	{
		D = Unbounded[Extra]; // infinities and NaN: exact rules must hold for them too
	}
	if (const FFloatProperty* Float = CastField<FFloatProperty>(&Property))
	{
		if (bTolerant && !FMath::IsFinite(static_cast<float>(D)))
		{
			D = D < 0.0 ? -1e30 : 1e30; // fast math holds for finite inputs: a huge edge value stays a finite float
		}
		Float->SetPropertyValue(Value, static_cast<float>(D));
	}
	else
	{
		CastField<FDoubleProperty>(&Property)->SetPropertyValue(Value, D);
	}
}

double Read(const FProperty& Property, const void* Container)
{
	const void* Value = Property.ContainerPtrToValuePtr<void>(Container);
	if (const FBoolProperty* Bool = CastField<FBoolProperty>(&Property))
	{
		return Bool->GetPropertyValue(Value) ? 1.0 : 0.0;
	}
	if (const FIntProperty* Int = CastField<FIntProperty>(&Property))
	{
		return Int->GetPropertyValue(Value);
	}
	if (const FFloatProperty* Float = CastField<FFloatProperty>(&Property))
	{
		return Float->GetPropertyValue(Value);
	}
	return CastField<FDoubleProperty>(&Property)->GetPropertyValue(Value);
}

template <typename FVisit>
void ForEachParm(const UFunction& Function, FVisit Visit)
{
	for (TFieldIterator<FProperty> It(&Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		Visit(**It);
	}
}

bool Same(double A, double B, bool bTolerant)
{
	if (FMath::IsNaN(A) || FMath::IsNaN(B))
	{
		return FMath::IsNaN(A) && FMath::IsNaN(B);
	}
	if (!bTolerant)
	{
		return FMemory::Memcmp(&A, &B, sizeof(double)) == 0;
	}
	// An infinity is near nothing but itself: a tolerance taken from it would let any value pass.
	return A == B || (FMath::IsFinite(A) && FMath::IsFinite(B) && FMath::Abs(A - B) <= 1e-9 * FMath::Max3(1.0, FMath::Abs(A), FMath::Abs(B)));
}
} // namespace

bool IsRunnable(const UBlueprint& Blueprint, FName Function, FString& OutWhy)
{
	const UFunction* Found = Blueprint.GeneratedClass ? Blueprint.GeneratedClass->FindFunctionByName(Function) : nullptr;
	const UEdGraph* Graph = nullptr;
	for (const UEdGraph* Each : Blueprint.FunctionGraphs)
	{
		Graph = Each && Each->GetFName() == Function ? Each : Graph;
	}
	if (!Found || !Graph)
	{
		OutWhy = TEXT("not a function graph");
		return false;
	}
	for (TFieldIterator<FProperty> It(Found); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		if (!IsValueProperty(**It) || It->HasAnyPropertyFlags(CPF_ReferenceParm))
		{
			OutWhy = FString::Printf(TEXT("parameter %s is not a double, float, int or bool by value"), *It->GetName());
			return false;
		}
	}
	// Running is a test only when it changes nothing: a node on the exec chain other than the entry, the result and a
	// reroute may set a variable, spawn, print or call out, once per sample.
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		const UK2Node* K2 = Cast<UK2Node>(Node);
		if (K2 && !K2->IsNodePure() && !K2->IsA<UK2Node_FunctionEntry>() && !K2->IsA<UK2Node_FunctionResult>() && !K2->IsA<UK2Node_Knot>())
		{
			OutWhy = FString::Printf(TEXT("%s is not pure, so running the function could change the Blueprint or the editor"),
				*K2->GetNodeTitle(ENodeTitleType::ListView).ToString());
			return false;
		}
	}
	return true;
}

FRunCheck CompareFunction(UClass& Before, UClass& After, FName Function, int32 Samples, bool bTolerant)
{
	FRunCheck Out;
	UFunction* F0 = Before.FindFunctionByName(Function);
	UFunction* F1 = After.FindFunctionByName(Function);
	if (!F0 || !F1 || F0->ParmsSize != F1->ParmsSize)
	{
		Out.Mismatches = 1;
		Out.FirstMismatch = TEXT("the rewritten class does not have the same function");
		return Out;
	}
	// Blueprint script on an actor's default object runs in the editor only under this guard.
	FEditorScriptExecutionGuard Guard;
	FRandomStream Stream0(0x5EED), Stream1(0x5EED);
	TArray<uint8, TAlignedHeapAllocator<16>> B0, B1;
	B0.SetNumZeroed(FMath::Max<int32>(F0->ParmsSize, 1));
	B1.SetNumZeroed(FMath::Max<int32>(F1->ParmsSize, 1));
	for (int32 Sample = 0; Sample < Samples; ++Sample)
	{
		// Only the parameters live in the buffer: InitializeStruct would also construct the function's locals, which sit
		// past ParmsSize (ProcessEvent makes the frame for those itself).
		ForEachParm(*F0, [&B0](const FProperty& P) { P.InitializeValue_InContainer(B0.GetData()); });
		ForEachParm(*F1, [&B1](const FProperty& P) { P.InitializeValue_InContainer(B1.GetData()); });
		for (TFieldIterator<FProperty> It(F0); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			const FProperty* Twin = F1->FindPropertyByName(It->GetFName());
			if (!IsOutput(**It) && Twin)
			{
				SetInput(**It, B0.GetData(), Sample, Stream0, bTolerant);
				SetInput(*Twin, B1.GetData(), Sample, Stream1, bTolerant);
			}
		}
		Before.GetDefaultObject()->ProcessEvent(F0, B0.GetData());
		After.GetDefaultObject()->ProcessEvent(F1, B1.GetData());
		for (TFieldIterator<FProperty> It(F0); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			const FProperty* Twin = F1->FindPropertyByName(It->GetFName());
			if (!IsOutput(**It) || !Twin)
			{
				continue;
			}
			const double A = Read(**It, B0.GetData()), B = Read(*Twin, B1.GetData());
			if (!Same(A, B, bTolerant) && Out.Mismatches++ == 0)
			{
				Out.FirstMismatch = FString::Printf(TEXT("sample %d: %s is %.17g before and %.17g after"), Sample, *It->GetName(), A, B);
			}
		}
		ForEachParm(*F0, [&B0](const FProperty& P) { P.DestroyValue_InContainer(B0.GetData()); });
		ForEachParm(*F1, [&B1](const FProperty& P) { P.DestroyValue_InContainer(B1.GetData()); });
		++Out.Samples;
	}
	return Out;
}

TStrongObjectPtr<UBlueprint> Twin(UBlueprint& Blueprint, const IMcpGraphIrAdapter& Adapter, const TArray<FMcpIrOp>& Ops, FString& OutError)
{
	UPackage* Transient = GetTransientPackage();
	TStrongObjectPtr<UBlueprint> Copy(DuplicateObject<UBlueprint>(&Blueprint, Transient,
		MakeUniqueObjectName(Transient, UBlueprint::StaticClass(), FName(*(Blueprint.GetName() + TEXT("_EGraph"))))));
	if (!Copy)
	{
		OutError = TEXT("the Blueprint could not be copied");
		return Copy;
	}
	Copy->SetFlags(RF_Transient);
	// A duplicated node gets a new NodeGuid (UEdGraphNode::PostDuplicate), and the ops name nodes by it: give each copied
	// node its original's. Duplication keeps every graph's node order.
	TArray<UEdGraph*> Graphs, CopyGraphs;
	Blueprint.GetAllGraphs(Graphs);
	Copy->GetAllGraphs(CopyGraphs);
	for (const UEdGraph* Graph : Graphs)
	{
		UEdGraph* const* CopyGraph = CopyGraphs.FindByPredicate([Graph](const UEdGraph* G) { return G && G->GetFName() == Graph->GetFName(); });
		for (int32 Index = 0; CopyGraph && Index < Graph->Nodes.Num() && Index < (*CopyGraph)->Nodes.Num(); ++Index)
		{
			if (Graph->Nodes[Index] && (*CopyGraph)->Nodes[Index] && Graph->Nodes[Index]->GetClass() == (*CopyGraph)->Nodes[Index]->GetClass())
			{
				(*CopyGraph)->Nodes[Index]->NodeGuid = Graph->Nodes[Index]->NodeGuid;
			}
		}
	}
	FMcpIrApplyResult Result;
	if (!Adapter.Apply(*Copy, Ops, Result))
	{
		OutError = FString::Printf(TEXT("op %d did not apply: %s"), Result.FailedOp, *Result.Error);
		McpLetGoBlueprint(Copy.Get());
		Copy.Reset();
	}
	return Copy;
}
} // namespace McpBlueprintEGraph
