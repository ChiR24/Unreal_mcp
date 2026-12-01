// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrEdGraph.h"

#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_Event.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_Variable.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpGraphIrBlueprintDetail
{
// A member of the Blueprint's own class is "self": its path names the package the graph was read from, so the asset and
// a copy of its saved file loaded elsewhere (diff against saved) would differ on every self variable and call.
FString OwnerPath(const UClass* Class, const UEdGraphNode& Node)
{
	const UBlueprint* Own = FBlueprintEditorUtils::FindBlueprintForNode(&Node);
	const UClass* Authoritative = Class ? Class->GetAuthoritativeClass() : nullptr;
	if (Own && Authoritative && (Authoritative == Own->GeneratedClass || Authoritative == Own->SkeletonGeneratedClass))
	{
		return TEXT("self");
	}
	return Authoritative ? Authoritative->GetPathName() : FString();
}

// "Owner:Member" -> the owner class and the member's name.
bool SplitMember(const UBlueprint& Blueprint, const FString& Detail, UClass*& OutOwner, FName& OutMember, FString& OutError)
{
	FString Owner, Member;
	if (!Detail.Split(TEXT(":"), &Owner, &Member, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
	{
		OutError = FString::Printf(TEXT("'%s' is not Owner:Member"), *Detail);
		return false;
	}
	OutOwner = Owner == TEXT("self") ? (Blueprint.SkeletonGeneratedClass ? Blueprint.SkeletonGeneratedClass.Get() : Blueprint.GeneratedClass.Get())
		: LoadObject<UClass>(nullptr, *Owner);
	OutMember = FName(*Member);
	if (!OutOwner)
	{
		OutError = FString::Printf(TEXT("class %s does not load"), *Owner);
	}
	return OutOwner != nullptr;
}
} // namespace McpGraphIrBlueprintDetail

bool FMcpBlueprintIrAdapter::CanRead(const UObject& Asset) const
{
	return Asset.IsA<UBlueprint>();
}

void FMcpBlueprintIrAdapter::Graphs(UObject& Asset, TArray<TPair<FString, UEdGraph*>>& Out) const
{
	TArray<UEdGraph*> All;
	CastChecked<UBlueprint>(&Asset)->GetAllGraphs(All);
	for (UEdGraph* Graph : All)
	{
		if (Graph)
		{
			Out.Emplace(Graph->GetName(), Graph);
		}
	}
}

void FMcpBlueprintIrAdapter::Finish(UObject& Asset) const
{
	UBlueprint* Blueprint = CastChecked<UBlueprint>(&Asset);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	McpCompileBlueprint(Blueprint);
}

FString FMcpBlueprintIrAdapter::KindOf(const UEdGraphNode& Node) const
{
	using namespace McpGraphIrBlueprintDetail;
	const FString Class = Node.GetClass()->GetName();
	if (const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(&Node))
	{
		const UFunction* Function = Call->GetTargetFunction();
		return Class + TEXT(":") + (Function ? OwnerPath(Function->GetOwnerClass(), Node) + TEXT(":") + Function->GetName() : Call->FunctionReference.GetMemberName().ToString());
	}
	if (const UK2Node_Variable* Variable = Cast<UK2Node_Variable>(&Node))
	{
		return Class + TEXT(":") + OwnerPath(Variable->GetVariableSourceClass(), Node) + TEXT(":") + Variable->GetVarName().ToString();
	}
	if (const UK2Node_CustomEvent* Custom = Cast<UK2Node_CustomEvent>(&Node))
	{
		return Class + TEXT(":") + Custom->CustomFunctionName.ToString();
	}
	if (const UK2Node_Event* Event = Cast<UK2Node_Event>(&Node))
	{
		return Class + TEXT(":") + OwnerPath(Event->EventReference.GetMemberParentClass(), Node) + TEXT(":") + Event->EventReference.GetMemberName().ToString();
	}
	if (const UK2Node_MacroInstance* Macro = Cast<UK2Node_MacroInstance>(&Node))
	{
		return Class + TEXT(":") + (Macro->GetMacroGraph() ? Macro->GetMacroGraph()->GetPathName() : FString());
	}
	if (const UK2Node_DynamicCast* CastNode = Cast<UK2Node_DynamicCast>(&Node))
	{
		return Class + TEXT(":") + OwnerPath(CastNode->TargetType, Node);
	}
	return Class;
}

bool FMcpBlueprintIrAdapter::Configure(UObject& Asset, UEdGraphNode& Node, const FString& Detail, FString& OutError) const
{
	using namespace McpGraphIrBlueprintDetail;
	UBlueprint* Blueprint = CastChecked<UBlueprint>(&Asset);
	UClass* Owner = nullptr;
	FName Member;
	if (UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(&Node))
	{
		if (!SplitMember(*Blueprint, Detail, Owner, Member, OutError))
		{
			return false;
		}
		const UFunction* Function = Owner->FindFunctionByName(Member);
		if (!Function)
		{
			OutError = FString::Printf(TEXT("%s has no function %s"), *Owner->GetName(), *Member.ToString());
			return false;
		}
		Call->SetFromFunction(Function);
		return true;
	}
	if (UK2Node_Variable* Variable = Cast<UK2Node_Variable>(&Node))
	{
		if (!SplitMember(*Blueprint, Detail, Owner, Member, OutError))
		{
			return false;
		}
		if (Owner == Blueprint->GeneratedClass || Owner == Blueprint->SkeletonGeneratedClass)
		{
			Variable->VariableReference.SetSelfMember(Member);
		}
		else
		{
			Variable->VariableReference.SetExternalMember(Member, Owner);
		}
		return true;
	}
	if (UK2Node_CustomEvent* Custom = Cast<UK2Node_CustomEvent>(&Node))
	{
		Custom->CustomFunctionName = FName(*Detail);
		return !Detail.IsEmpty();
	}
	if (UK2Node_Event* Event = Cast<UK2Node_Event>(&Node))
	{
		if (!SplitMember(*Blueprint, Detail, Owner, Member, OutError))
		{
			return false;
		}
		Event->EventReference.SetExternalMember(Member, Owner);
		Event->bOverrideFunction = true;
		return true;
	}
	if (UK2Node_MacroInstance* Macro = Cast<UK2Node_MacroInstance>(&Node))
	{
		UEdGraph* Graph = LoadObject<UEdGraph>(nullptr, *Detail);
		OutError = Graph ? FString() : FString::Printf(TEXT("macro graph %s does not load"), *Detail);
		Macro->SetMacroGraph(Graph);
		return Graph != nullptr;
	}
	if (UK2Node_DynamicCast* CastNode = Cast<UK2Node_DynamicCast>(&Node))
	{
		CastNode->TargetType = LoadObject<UClass>(nullptr, *Detail);
		OutError = CastNode->TargetType ? FString() : FString::Printf(TEXT("class %s does not load"), *Detail);
		return CastNode->TargetType != nullptr;
	}
	return FMcpEdGraphIrAdapter::Configure(Asset, Node, Detail, OutError);
}

void FMcpBlueprintIrAdapter::Remove(UObject& Asset, UEdGraph& Graph, UEdGraphNode& Node) const
{
	FBlueprintEditorUtils::RemoveNode(CastChecked<UBlueprint>(&Asset), &Node, true);
}
