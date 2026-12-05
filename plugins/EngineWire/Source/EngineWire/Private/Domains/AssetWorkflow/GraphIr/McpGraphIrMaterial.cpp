// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialFunction.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/UObjectIterator.h"

namespace McpGraphIrMaterial
{
const TCHAR* const Root = TEXT("Material");

TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions(UObject& Asset)
{
	if (const UMaterial* Material = Cast<UMaterial>(&Asset))
	{
		return MCP_GET_MATERIAL_EXPRESSIONS(Material);
	}
	return MCP_GET_FUNCTION_EXPRESSIONS(CastChecked<UMaterialFunction>(&Asset));
}

TMap<const UMaterialExpression*, FString> ExpressionIds(UObject& Asset)
{
	// The guid alone where it is unique. Real assets do not always keep it so (expressions copied in older editors share
	// one), so the n-th expression of a shared guid, in the asset's order, is guid~n.
	TMap<FGuid, int32> Shared;
	for (const UMaterialExpression* Expression : Expressions(Asset))
	{
		if (Expression)
		{
			++Shared.FindOrAdd(Expression->MaterialExpressionGuid);
		}
	}
	TMap<FGuid, int32> Seen;
	TMap<const UMaterialExpression*, FString> Out;
	for (const UMaterialExpression* Expression : Expressions(Asset))
	{
		if (Expression)
		{
			const FGuid& Guid = Expression->MaterialExpressionGuid;
			const int32 Rank = ++Seen.FindOrAdd(Guid);
			Out.Add(Expression, Shared[Guid] > 1 ? FString::Printf(TEXT("%s~%d"), *Guid.ToString(EGuidFormats::Digits), Rank) : Guid.ToString(EGuidFormats::Digits));
		}
	}
	return Out;
}

FString ExpressionId(UObject& Asset, const UMaterialExpression& Expression)
{
	const TMap<const UMaterialExpression*, FString> Ids = ExpressionIds(Asset);
	const FString* Id = Ids.Find(&Expression);
	return Id ? *Id : FString();
}

UMaterialExpression* FindExpression(UObject& Asset, const FString& Id)
{
	for (const TPair<const UMaterialExpression*, FString>& Pair : ExpressionIds(Asset))
	{
		if (Pair.Value == Id)
		{
			return const_cast<UMaterialExpression*>(Pair.Key);
		}
	}
	return nullptr;
}

bool IsSetting(const FProperty& Property)
{
	static const UScriptStruct* Input = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.ExpressionInput"));
	const FStructProperty* Struct = CastField<FStructProperty>(&Property);
	return Property.HasAnyPropertyFlags(CPF_Edit) && !Property.HasAnyPropertyFlags(CPF_Transient | CPF_EditConst) &&
		Property.GetOwnerClass() != UMaterialExpression::StaticClass() && !(Struct && Input && Struct->Struct->IsChildOf(Input));
}

FString OutputPinName(UMaterialExpression& Expression, int32 Output)
{
	const TArray<FExpressionOutput>& Outputs = Expression.GetOutputs();
	if (!Outputs.IsValidIndex(Output))
	{
		return FString();
	}
	auto Plain = [&Outputs](int32 Index) { return Outputs[Index].OutputName.ToString(); };
	auto Masked = [&Outputs](int32 Index)
	{
		const FExpressionOutput& Out = Outputs[Index];
		FString Letters;
		Letters += Out.Mask && Out.MaskR ? TEXT("R") : TEXT("");
		Letters += Out.Mask && Out.MaskG ? TEXT("G") : TEXT("");
		Letters += Out.Mask && Out.MaskB ? TEXT("B") : TEXT("");
		Letters += Out.Mask && Out.MaskA ? TEXT("A") : TEXT("");
		return Letters;
	};
	const FString Name = Plain(Output);
	bool bShared = false, bMasksDistinct = !Masked(Output).IsEmpty();
	for (int32 Index = 0; Index < Outputs.Num(); ++Index)
	{
		bShared |= Index != Output && Plain(Index) == Name;
		bMasksDistinct &= Index == Output || Masked(Index) != Masked(Output);
	}
	return !bShared ? Name : bMasksDistinct ? Masked(Output) : FString::Printf(TEXT("%s~%d"), *Name, Output);
}

FString KindOf(UMaterialExpression& Expression)
{
	const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(&Expression);
	return Call && Call->MaterialFunction ? Expression.GetClass()->GetName() + TEXT(":") + Call->MaterialFunction->GetPathName() : Expression.GetClass()->GetName();
}

int32 PropertyCount()
{
	return static_cast<int32>(MP_MAX);
}

FString PropertyName(int32 Property)
{
	return StaticEnum<EMaterialProperty>()->GetNameStringByValue(Property);
}
} // namespace McpGraphIrMaterial

bool FMcpMaterialIrAdapter::CanRead(const UObject& Asset) const
{
	return Asset.IsA<UMaterial>() || Asset.IsA<UMaterialFunction>();
}

bool FMcpMaterialIrAdapter::Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const
{
	using namespace McpGraphIrMaterial;
	Out.Asset = Asset.GetPathName();
	Out.Family = Family();
	FMcpIrGraph& Graph = Out.Graphs.AddDefaulted_GetRef();
	Graph.Name = TEXT("Expressions");
	const TMap<const UMaterialExpression*, FString> Ids = ExpressionIds(Asset);
	auto AddEdge = [&Graph, &Ids](const FExpressionInput& Input, const FString& To, const FString& ToPin)
	{
		if (Input.Expression)
		{
			const FString FromPin = OutputPinName(*Input.Expression, Input.OutputIndex);
			const FString* From = Ids.Find(Input.Expression);
			Graph.Edges.Add({From ? *From : Input.Expression->MaterialExpressionGuid.ToString(EGuidFormats::Digits), FromPin, To, ToPin});
		}
	};
	for (UMaterialExpression* Expression : Expressions(Asset))
	{
		if (!Expression)
		{
			continue;
		}
		FMcpIrNode& Node = Graph.Nodes.AddDefaulted_GetRef();
		Node.Id = Ids[Expression];
		Node.Kind = KindOf(*Expression);
		TArray<FString> Captions;
		Expression->GetCaption(Captions);
		Node.Title = Captions.Num() > 0 ? Captions[0] : Expression->GetClass()->GetName();
		Node.Position = FVector2D(Expression->MaterialExpressionEditorX, Expression->MaterialExpressionEditorY);
		for (int32 Index = 0; FExpressionInput* Input = Expression->GetInput(Index); ++Index)
		{
			const FString Name = Expression->GetInputName(Index).ToString();
			Node.Pins.Add({Name, false, TEXT("input"), FString()});
			AddEdge(*Input, Node.Id, Name);
		}
		for (int32 Output = 0; Output < Expression->GetOutputs().Num(); ++Output)
		{
			Node.Pins.Add({OutputPinName(*Expression, Output), true, TEXT("output"), FString()});
		}
		for (TFieldIterator<FProperty> It(Expression->GetClass()); It; ++It)
		{
			if (IsSetting(**It))
			{
				FString Text;
				MCP_PROPERTY_EXPORT_TEXT(It, Text, It->ContainerPtrToValuePtr<void>(Expression), nullptr, Expression, PPF_None);
				Node.Props.Add(It->GetName(), Text);
			}
		}
		// A named reroute usage reads its declaration's input through a link that is no setting: carried as a prop, so
		// usages of two declarations are two values.
		const UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Expression);
		if (Usage && Usage->Declaration && Ids.Contains(Usage->Declaration.Get()))
		{
			Node.Props.Add(TEXT("Declaration"), Ids[Usage->Declaration.Get()]);
		}
	}
	// The material's own inputs (Base Color, Roughness, ...) as one node every chain ends at.
	if (UMaterial* Material = Cast<UMaterial>(&Asset))
	{
		FMcpIrNode& Node = Graph.Nodes.AddDefaulted_GetRef();
		Node.Id = Root;
		Node.Kind = TEXT("MaterialOutput");
		Node.Title = Material->GetName();
		for (int32 Property = 0; Property < PropertyCount(); ++Property)
		{
			if (const FExpressionInput* Input = Material->GetExpressionInputForProperty(static_cast<EMaterialProperty>(Property)))
			{
				Node.Pins.Add({PropertyName(Property), false, TEXT("input"), FString()});
				AddEdge(*Input, Root, PropertyName(Property));
			}
		}
	}
	return true;
}

void FMcpMaterialIrAdapter::Refresh(UObject& Asset) const
{
	if (UMaterial* Material = Cast<UMaterial>(&Asset))
	{
		// RecompileMaterial collects garbage; a transient material the caller holds only by pointer would go with it.
		FGCObjectScopeGuard Keep(Material);
		UMaterialEditingLibrary::RecompileMaterial(Material);
	}
	else
	{
		UMaterialEditingLibrary::UpdateMaterialFunction(Cast<UMaterialFunction>(&Asset));
	}
}
