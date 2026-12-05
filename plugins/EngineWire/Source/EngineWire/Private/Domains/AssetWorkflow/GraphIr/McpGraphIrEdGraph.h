// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"

class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;

// The graph IR over EdGraph, the node graph Blueprints (every kind: actor, widget, animation, macro library) and Niagara
// scripts are drawn in. A node's id is its NodeGuid; its kind is its class, plus the member it stands for where the
// class alone does not make it (the function a call calls, the variable a get reads); its copy text is what the
// editor's copy puts on the clipboard, so an add can paste any node the editor can. Edits go through the graph's schema.
class FMcpEdGraphIrAdapter : public IMcpGraphIrAdapter
{
public:
	virtual bool Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const override;
	virtual bool Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const override;
	virtual FString CopyText(UObject& Asset, const FString& Graph, const FString& NodeId) const override;
	virtual void Refresh(UObject& Asset) const override { Finish(Asset); }

protected:
	/** The asset's graphs by their IR name. */
	virtual void Graphs(UObject& Asset, TArray<TPair<FString, UEdGraph*>>& Out) const = 0;
	/** After an apply: compile, or tell the family its graph changed. */
	virtual void Finish(UObject& Asset) const = 0;
	/** The node's kind: its class name, then ':' and the member it stands for where it has one. */
	virtual FString KindOf(const UEdGraphNode& Node) const;
	/** Sets up a node of Class for the member Detail names before its pins are made; false with OutError when it cannot. */
	virtual bool Configure(UObject& Asset, UEdGraphNode& Node, const FString& Detail, FString& OutError) const;
	virtual void Remove(UObject& Asset, UEdGraph& Graph, UEdGraphNode& Node) const;

	UEdGraph* FindGraph(UObject& Asset, const FString& Name) const;
	static UEdGraphNode* FindNode(const UEdGraph& Graph, const FString& Id);
	static UEdGraphPin* FindPin(const UEdGraphNode& Node, const FString& Name, bool bOutput);
	static FString PinDefault(const UEdGraphPin& Pin);
	static FString PinType(const UEdGraphPin& Pin);

private:
	bool ApplyOne(UObject& Asset, UEdGraph& Graph, const FMcpIrOp& Op, FMcpIrApplyResult& Result) const;
	UEdGraphNode* Add(UObject& Asset, UEdGraph& Graph, const FMcpIrOp& Op, FString& OutError) const;
};

class FMcpBlueprintIrAdapter final : public FMcpEdGraphIrAdapter
{
public:
	virtual FString Family() const override { return TEXT("blueprint"); }
	virtual bool CanRead(const UObject& Asset) const override;

protected:
	virtual void Graphs(UObject& Asset, TArray<TPair<FString, UEdGraph*>>& Out) const override;
	virtual void Finish(UObject& Asset) const override;
	virtual FString KindOf(const UEdGraphNode& Node) const override;
	virtual bool Configure(UObject& Asset, UEdGraphNode& Node, const FString& Detail, FString& OutError) const override;
	virtual void Remove(UObject& Asset, UEdGraph& Graph, UEdGraphNode& Node) const override;
};

class FMcpNiagaraIrAdapter final : public FMcpEdGraphIrAdapter
{
public:
	virtual FString Family() const override { return TEXT("niagara"); }
	virtual bool CanRead(const UObject& Asset) const override;

protected:
	virtual void Graphs(UObject& Asset, TArray<TPair<FString, UEdGraph*>>& Out) const override;
	virtual void Finish(UObject& Asset) const override;
	virtual FString KindOf(const UEdGraphNode& Node) const override;
	virtual bool Configure(UObject& Asset, UEdGraphNode& Node, const FString& Detail, FString& OutError) const override;
};
