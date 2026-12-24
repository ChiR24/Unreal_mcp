// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "Foundation/BridgeHelpers/Properties/McpPropImportText.h"
#include "Foundation/BridgeHelpers/Properties/McpPropRefGuard.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialFunction.h"
#include "ScopedTransaction.h"

namespace McpGraphIrMaterialApplyDetail
{
int32 PropertyNamed(const FString& Name)
{
	using namespace McpGraphIrMaterial;
	for (int32 Property = 0; Property < PropertyCount(); ++Property)
	{
		if (PropertyName(Property) == Name)
		{
			return Property;
		}
	}
	return INDEX_NONE;
}

// An expression by its id as the batch began, or (one the batch added) by its id now.
UMaterialExpression* Named(UObject& Asset, const TMap<FString, UMaterialExpression*>& Ids, const FString& Id)
{
	UMaterialExpression* const* Found = Ids.Find(Id);
	return Found ? *Found : McpGraphIrMaterial::FindExpression(Asset, Id);
}

// An input by the names export gives it, and the expression that holds it (null for the material's own pins, which the
// asset holds).
FExpressionInput* InputNamed(UObject& Asset, const TMap<FString, UMaterialExpression*>& Ids, const FString& Node, const FString& Pin, UMaterialExpression*& OutOwner)
{
	OutOwner = nullptr;
	if (Node == McpGraphIrMaterial::Root)
	{
		const int32 Property = PropertyNamed(Pin);
		UMaterial* Material = Cast<UMaterial>(&Asset);
		return Material && Property != INDEX_NONE ? Material->GetExpressionInputForProperty(static_cast<EMaterialProperty>(Property)) : nullptr;
	}
	UMaterialExpression* Expression = Named(Asset, Ids, Node);
	OutOwner = Expression;
	if (Expression && Pin.IsEmpty())
	{
		return Expression->GetInput(0);
	}
	for (int32 Index = 0; Expression && Expression->GetInput(Index); ++Index)
	{
		if (Expression->GetInputName(Index).ToString() == Pin)
		{
			return Expression->GetInput(Index);
		}
	}
	return nullptr;
}

// An output by the name export gives it (an unnamed output reads None); no name is the first output.
int32 OutputNamed(UMaterialExpression& Expression, const FString& Pin)
{
	TArray<FExpressionOutput>& Outputs = Expression.GetOutputs();
	if (Pin.IsEmpty())
	{
		return Outputs.Num() > 0 ? 0 : INDEX_NONE;
	}
	for (int32 Index = 0; Index < Outputs.Num(); ++Index)
	{
		if (McpGraphIrMaterial::OutputPinName(Expression, Index) == Pin)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

UMaterialExpression* Add(UObject& Asset, const FMcpIrOp& Op, FString& OutError)
{
	FString ClassName, Detail;
	if (!Op.Kind.Split(TEXT(":"), &ClassName, &Detail))
	{
		ClassName = Op.Kind;
	}
	UClass* Class = McpGraphIr::FindClass(ClassName, UMaterialExpression::StaticClass());
	if (!Class || !Class->IsChildOf(UMaterialExpression::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = FString::Printf(TEXT("'%s' is not a material expression class"), *ClassName);
		return nullptr;
	}
	UMaterialFunctionInterface* Function = nullptr;
	if (!Detail.IsEmpty())
	{
		Function = LoadObject<UMaterialFunctionInterface>(nullptr, *Detail);
		if (!Function || !Class->IsChildOf(UMaterialExpressionMaterialFunctionCall::StaticClass()))
		{
			OutError = FString::Printf(TEXT("material function %s does not load"), *Detail);
			return nullptr;
		}
	}
	const int32 X = FMath::RoundToInt(Op.Position.X), Y = FMath::RoundToInt(Op.Position.Y);
	UMaterialExpression* Made = Asset.IsA<UMaterial>()
		? UMaterialEditingLibrary::CreateMaterialExpression(Cast<UMaterial>(&Asset), Class, X, Y)
		: UMaterialEditingLibrary::CreateMaterialExpressionInFunction(Cast<UMaterialFunction>(&Asset), Class, X, Y);
	if (Made && Function)
	{
		Cast<UMaterialExpressionMaterialFunctionCall>(Made)->SetMaterialFunction(Function);
	}
	OutError = Made ? FString() : FString::Printf(TEXT("%s was not made"), *ClassName);
	return Made;
}
} // namespace McpGraphIrMaterialApplyDetail

bool FMcpMaterialIrAdapter::ApplyOne(UObject& Asset, const FMcpIrOp& Op, TMap<FString, UMaterialExpression*>& Ids, FMcpIrApplyResult& Result) const
{
	using namespace McpGraphIrMaterialApplyDetail;
	using namespace McpGraphIrMaterial;
	if (Op.Op == EMcpIrOp::AddNode)
	{
		UMaterialExpression* Made = Add(Asset, Op, Result.Error);
		if (Made)
		{
			Result.Added.Add(Op.Node, ExpressionId(Asset, *Made));
		}
		return Made != nullptr;
	}
	const FString Id = Result.Resolve(Op.Node);
	UMaterialExpression* Expression = Named(Asset, Ids, Id);
	if (!Expression)
	{
		Result.Error = FString::Printf(TEXT("no expression %s (the Material node is only ever wired to)"), *Op.Node);
		return false;
	}
	Expression->Modify();
	switch (Op.Op)
	{
	case EMcpIrOp::RemoveNode:
		Ids.Add(Id, nullptr); // gone: a later op on it fails, and no renumbered twin answers for it
		if (UMaterial* Material = Cast<UMaterial>(&Asset))
		{
			UMaterialEditingLibrary::DeleteMaterialExpression(Material, Expression);
		}
		else
		{
			UMaterialEditingLibrary::DeleteMaterialExpressionInFunction(Cast<UMaterialFunction>(&Asset), Expression);
		}
		return true;
	case EMcpIrOp::MoveNode:
		Expression->MaterialExpressionEditorX = FMath::RoundToInt(Op.Position.X);
		Expression->MaterialExpressionEditorY = FMath::RoundToInt(Op.Position.Y);
		return true;
	case EMcpIrOp::SetDefault:
		Result.Error = TEXT("a material input takes no default: set the expression's prop, or connect a constant");
		return false;
	case EMcpIrOp::SetProp:
	{
		UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Expression);
		if (Usage && Op.Pin == TEXT("Declaration"))
		{
			UMaterialExpressionNamedRerouteDeclaration* Declaration = Cast<UMaterialExpressionNamedRerouteDeclaration>(Named(Asset, Ids, Result.Resolve(Op.Value)));
			if (!Declaration)
			{
				Result.Error = FString::Printf(TEXT("%s is not a named reroute declaration"), *Op.Value);
				return false;
			}
			Usage->Modify();
			Usage->Declaration = Declaration;
			Usage->DeclarationGuid = Declaration->VariableGuid;
			return true;
		}
		FProperty* Property = Expression->GetClass()->FindPropertyByName(FName(*Op.Pin));
		if (!Property || !IsSetting(*Property))
		{
			Result.Error = FString::Printf(TEXT("%s has no setting %s"), *Expression->GetClass()->GetName(), *Op.Pin);
			return false;
		}
		// Read into a scratch value: text that does not read leaves the setting as it was and begins no edit, and the
		// edit begins once it has read, before the value is copied in.
		FStringOutputDevice Refusal;
		const McpPropRefGuard::FGuard Refs(Expression, Property); // an object named in the text is held to the caller's paths
		const bool bRead = McpWriteThroughScratch(Property->ContainerPtrToValuePtr<void>(Expression), Property, [&](void* Scratch)
		{
			// A struct's import reads past a member that does not read and only reports it to the error device, so a
			// report there refuses the text as surely as a failed read.
			if (!MCP_PROPERTY_IMPORT_TEXT_TO(Property, *Op.Value, Scratch, Expression, PPF_None, &Refusal) || !Refusal.IsEmpty())
			{
				return false;
			}
			Expression->PreEditChange(Property);
			return true;
		});
		if (!bRead)
		{
			Result.Error = FString::Printf(TEXT("%s does not read as %s%s"), *Op.Value, *Op.Pin, Refusal.IsEmpty() ? TEXT("") : *(TEXT(": ") + Refusal.TrimStartAndEnd()));
			return false;
		}
		const bool bHeld = Refs.Held(Result.Error);
		FPropertyChangedEvent Changed(Property);
		Expression->PostEditChangeProperty(Changed);
		return bHeld;
	}
	case EMcpIrOp::Connect:
	{
		// Pins by the names export gives them. The editing library shortens names as the graph editor draws them
		// (a lone Input pin has none), so a pin export named would not be found there.
		UMaterialExpression* Owner = nullptr;
		FExpressionInput* Input = InputNamed(Asset, Ids, Result.Resolve(Op.ToNode), Op.ToPin, Owner);
		const int32 Output = OutputNamed(*Expression, Op.Pin);
		const bool bDone = Input && Output != INDEX_NONE;
		if (bDone)
		{
			// The input is the target's: recorded with it, so undo takes the wire back (the asset holds its own pins).
			if (Owner)
			{
				Owner->Modify();
			}
			Input->Connect(Output, Expression);
		}
		Result.Error = bDone ? FString() : FString::Printf(TEXT("%s.%s does not connect to %s.%s"), *Op.Node, *Op.Pin, *Op.ToNode, *Op.ToPin);
		return bDone;
	}
	case EMcpIrOp::Disconnect:
	{
		UMaterialExpression* Owner = nullptr;
		FExpressionInput* Input = InputNamed(Asset, Ids, Result.Resolve(Op.ToNode), Op.ToPin, Owner);
		// The wire from that output only: a wire from another output of the same node is not the edge named.
		if (!Input || Input->Expression != Expression || Input->OutputIndex != OutputNamed(*Expression, Op.Pin))
		{
			Result.Error = FString::Printf(TEXT("%s.%s is not wired from %s.%s"), *Op.ToNode, *Op.ToPin, *Op.Node, *Op.Pin);
			return false;
		}
		if (Owner)
		{
			Owner->Modify();
		}
		Input->Expression = nullptr;
		Input->OutputIndex = 0;
		return true;
	}
	default:
		return false;
	}
}

bool FMcpMaterialIrAdapter::Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const
{
	{
		const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "ApplyGraphIrMaterial", "Apply graph IR"));
		Asset.Modify();
		Asset.PreEditChange(nullptr);
		TMap<FString, UMaterialExpression*> Ids;
		for (const TPair<const UMaterialExpression*, FString>& Pair : McpGraphIrMaterial::ExpressionIds(Asset))
		{
			Ids.Add(Pair.Value, const_cast<UMaterialExpression*>(Pair.Key));
		}
		for (int32 Index = 0; Index < Ops.Num(); ++Index)
		{
			if (!ApplyOne(Asset, Ops[Index], Ids, Out))
			{
				Out.FailedOp = Index;
				break;
			}
			++Out.Applied;
		}
		Asset.PostEditChange();
	}
	Refresh(Asset);
	Asset.MarkPackageDirty();
	return Out.FailedOp < 0;
}

