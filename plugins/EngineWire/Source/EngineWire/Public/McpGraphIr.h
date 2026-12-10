// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

/**
 * One graph IR for every node-graph asset the editor authors: Blueprint (and every other EdGraph asset), Material,
 * Control Rig (RigVM), MetaSound, Niagara and PCG. An asset is a document of graphs; a graph is nodes with pins and
 * edges from an output pin to an input pin. Each family keeps its own ids (an EdGraph node's guid, a material
 * expression's guid, a RigVM node's name, a MetaSound node's id, a PCG node's name), so ids are stable within one asset
 * and a diff of two versions of it matches nodes by id; across assets the diff matches by kind and wiring.
 *
 * A node's Kind is what the family needs to make one: an EdGraph node class plus its member reference, a material
 * expression class, a RigVM unit struct, a MetaSound class name and major version, a PCG settings class. Edits are
 * ops (FMcpIrOp), the same for every family; an adapter applies them through the family's own editing API (the
 * schema, UMaterialEditingLibrary, URigVMController, the MetaSound document builder, UPCGGraph), so every edit
 * undoes and compiles like one made in that family's editor.
 *
 * Adapters register as a modular feature: core registers its own at startup, and a pack whose engine plugin core does
 * not link (EngineWirePCG) registers its adapter from its StartupModule. Game thread only.
 */
struct FMcpIrPin
{
	FString Name;
	bool bOutput = false;
	FString Type;
	/** An input's own value when nothing is wired to it, in the family's text form; empty for outputs. */
	FString Default;
};

struct FMcpIrNode
{
	FString Id;
	FString Kind;
	FString Title;
	/** Settings that are not pins (a material constant's value, a PCG node's settings), as exported text. */
	TMap<FString, FString> Props;
	TArray<FMcpIrPin> Pins;
	FVector2D Position = FVector2D::ZeroVector;

	const FMcpIrPin* FindPin(const FString& PinName, bool bOutput) const
	{
		return Pins.FindByPredicate([&](const FMcpIrPin& Pin) { return Pin.bOutput == bOutput && Pin.Name == PinName; });
	}
};

struct FMcpIrEdge
{
	FString FromNode, FromPin, ToNode, ToPin;
	bool operator==(const FMcpIrEdge& Other) const
	{
		return FromNode == Other.FromNode && FromPin == Other.FromPin && ToNode == Other.ToNode && ToPin == Other.ToPin;
	}
};

struct FMcpIrGraph
{
	/** The graph's name below the asset (EventGraph, a function's name, RigVMModel, a Niagara script's usage). */
	FString Name;
	TArray<FMcpIrNode> Nodes;
	TArray<FMcpIrEdge> Edges;

	const FMcpIrNode* FindNode(const FString& Id) const
	{
		return Nodes.FindByPredicate([&](const FMcpIrNode& Node) { return Node.Id == Id; });
	}
};

struct FMcpIrDocument
{
	FString Asset;
	FString Family;
	TArray<FMcpIrGraph> Graphs;

	const FMcpIrGraph* FindGraph(const FString& Name) const
	{
		return Graphs.FindByPredicate([&](const FMcpIrGraph& Graph) { return Graph.Name == Name; });
	}
};

enum class EMcpIrOp : uint8
{
	AddNode,
	RemoveNode,
	Connect,
	Disconnect,
	SetDefault,
	SetProp,
	MoveNode,
};

/**
 * One edit. AddNode names the new node with a caller id (Node) that later ops in the same apply may use; the adapter
 * reports the id the family gave it. Connect and Disconnect go from Node.Pin (an output) to ToNode.ToPin (an input).
 * SetDefault sets input Pin of Node to Value; SetProp sets prop Pin of Node to Value. An AddNode may carry Value: the
 * family's own copy text for the node (what the editor's copy puts on the clipboard), which makes any node the family
 * can paste, not only the kinds it can name.
 */
struct FMcpIrOp
{
	EMcpIrOp Op = EMcpIrOp::AddNode;
	FString Graph;
	FString Node, Pin, ToNode, ToPin;
	FString Kind, Value;
	FVector2D Position = FVector2D::ZeroVector;
};

struct FMcpIrApplyResult
{
	/** Caller id of each added node -> the id the family gave it. */
	TMap<FString, FString> Added;
	int32 Applied = 0;
	/** The op that failed (-1 when all applied) and why. */
	int32 FailedOp = -1;
	FString Error;
	/** The failed op's error code when it was refused rather than failing (REMOTE_NOT_PERMITTED, ...); empty otherwise. */
	FString ErrorCode;

	/** An op's node id as the family knows it: the id an earlier AddNode of this apply made for it, else the id itself. */
	FString Resolve(const FString& Id) const
	{
		const FString* Made = Added.Find(Id);
		return Made ? *Made : Id;
	}
};

class IMcpGraphIrAdapter : public IModularFeature
{
public:
	static FName FeatureName() { return FName(TEXT("McpGraphIrAdapter")); }

	virtual ~IMcpGraphIrAdapter() = default;

	/** blueprint, material, control_rig, metasound, niagara, pcg. */
	virtual FString Family() const = 0;
	virtual bool CanRead(const UObject& Asset) const = 0;
	/** Above 0 for an adapter of a kind of asset another adapter also reads: a Control Rig is a Blueprint too, and its
	 *  graph is its RigVM model, so the RigVM adapter answers before the Blueprint one. */
	virtual int32 Specificity() const { return 0; }
	virtual bool Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const = 0;
	/** Applies Ops in order inside one transaction and stops at the first that fails; leaves the asset compiled and dirty.
	 *  Callers that change a user's asset go through McpGraphIr::ApplyAllOrNone, which undoes a failed apply whole. */
	virtual bool Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const = 0;
	/** After an undo took an apply back: brings what the family builds from the graph (a compiled Blueprint, a material's
	 *  shaders) in line with the graph again. Nothing where the family's own undo handling does it. */
	virtual void Refresh(UObject& Asset) const {}
	/** The family's copy text for one node (FMcpIrOp::Value of an AddNode), or empty where the family has none. */
	virtual FString CopyText(UObject& Asset, const FString& Graph, const FString& NodeId) const { return FString(); }

	/** The adapter that reads Asset, or null: of those that read it, the most specific. */
	static IMcpGraphIrAdapter* Find(const UObject& Asset)
	{
		// The most specific adapter that reads it: modular features come back in no promised order.
		IModularFeatures& Features = IModularFeatures::Get();
		const int32 Count = Features.GetModularFeatureImplementationCount(FeatureName());
		IMcpGraphIrAdapter* Best = nullptr;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			IMcpGraphIrAdapter* Adapter = static_cast<IMcpGraphIrAdapter*>(Features.GetModularFeatureImplementation(FeatureName(), Index));
			if (Adapter && Adapter->CanRead(Asset) && (!Best || Adapter->Specificity() > Best->Specificity()))
			{
				Best = Adapter;
			}
		}
		return Best;
	}
};
