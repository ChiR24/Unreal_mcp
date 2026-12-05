// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "UObject/ObjectPtr.h"

class FProperty;
class UMaterialExpression;

// The graph IR over a Material or Material Function: one graph, Expressions, whose nodes are the expressions (id = the
// expression's guid, or guid~n where expressions share one; kind = its class, and for a function call the function it
// calls) and, in a Material, the node
// Material whose inputs are the material's own (MP_BaseColor, ...). An expression's settings are props in export text;
// its inputs take no defaults (a constant is a node). Edits go through UMaterialEditingLibrary.
class FMcpMaterialIrAdapter final : public IMcpGraphIrAdapter
{
public:
	virtual FString Family() const override { return TEXT("material"); }
	virtual bool CanRead(const UObject& Asset) const override;
	virtual bool Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const override;
	virtual bool Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const override;
	virtual void Refresh(UObject& Asset) const override;

private:
	/** Ids holds every expression by its id as the batch began (removing one renumbers the guid~n of the rest). */
	bool ApplyOne(UObject& Asset, const FMcpIrOp& Op, TMap<FString, UMaterialExpression*>& Ids, FMcpIrApplyResult& Result) const;
};

namespace McpGraphIrMaterial
{
extern const TCHAR* const Root;
TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions(UObject& Asset);
/** Each expression's IR id: its guid, or guid~n for the n-th of expressions that share one. */
TMap<const UMaterialExpression*, FString> ExpressionIds(UObject& Asset);
FString ExpressionId(UObject& Asset, const UMaterialExpression& Expression);
UMaterialExpression* FindExpression(UObject& Asset, const FString& Id);
/** An expression setting the IR carries as a prop: editable, saved, not an input. */
bool IsSetting(const FProperty& Property);
FString KindOf(UMaterialExpression& Expression);
/** An output's IR pin name: its own name (None when it has none); outputs that would share a name (Vertex Color's
 *  five are all unnamed) go by their channel mask (RGB, R, G, B, A), else by name~index. */
FString OutputPinName(UMaterialExpression& Expression, int32 Output);
int32 PropertyCount();
FString PropertyName(int32 Property);
} // namespace McpGraphIrMaterial
