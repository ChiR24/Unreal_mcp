// Copyright (c) 2025 EngineWire Contributors
//
// The interpolation planner: classifies each chosen e-class as uniform, affine in interpolated attributes, or other,
// and prices the pixel work left once a set of affine values is computed per vertex instead.

#pragma once

#include "Domains/AssetWorkflow/EGraph/Interpolate/McpMaterialInterpolate.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"

namespace McpMaterialEGraph::Interpolation
{
enum class EVary : uint8
{
	Other,
	Uniform, // the same for every vertex and pixel of a draw
	Affine,  // affine in interpolated attributes, with uniform coefficients
};

inline bool IsVertexInput(const FString& Pin)
{
	return Pin == TEXT("MP_WorldPositionOffset") || Pin.StartsWith(TEXT("MP_CustomizedUVs")) || Pin == TEXT("MP_WorldDisplacement")
		|| Pin == TEXT("MP_TessellationMultiplier");
}

class FPlanner
{
public:
	FPlanner(const FMcpIrGraph& InIr, const FMcpEGraph& InGraph, const McpIrEGraph::FLowering& InLowering, const FMcpExtraction& InExtraction, const FMcpNodeCost& InCost)
		: Ir(InIr), Graph(InGraph), Lowering(InLowering), Extraction(InExtraction), Cost(InCost)
	{
	}

	const FMcpENode* Chosen(FMcpEClassId Class) const { return Extraction.Choice.Find(Graph.Find(Class)); }

	EVary Vary(FMcpEClassId ClassIn)
	{
		const FMcpEClassId Class = Graph.Find(ClassIn);
		if (const EVary* Known = Memo.Find(Class))
		{
			return *Known;
		}
		Memo.Add(Class, EVary::Other); // the choice is acyclic; this only guards a malformed one
		const EVary Made = Classify(Class);
		Memo.Add(Class, Made);
		return Made;
	}

	// Pixel cost of the choice from the pixel roots, a planned class costing nothing past its interpolant read.
	double PixelCost(const TSet<FMcpEClassId>& Planned) const
	{
		TSet<FMcpEClassId> Seen;
		TArray<FMcpEClassId> Todo = PixelRoots;
		double Total = 0.0;
		while (Todo.Num() > 0)
		{
			const FMcpEClassId Class = Graph.Find(Todo.Pop());
			const FMcpENode* Node = Chosen(Class);
			if (Seen.Contains(Class) || !Node)
			{
				continue;
			}
			Seen.Add(Class);
			if (Planned.Contains(Class))
			{
				continue;
			}
			Total += FMath::Max(0.0, Cost(Graph, *Node));
			Todo.Append(Node->Children);
		}
		return Total;
	}

	// Whether the value computes something per pixel: arithmetic, a panner or a rotator somewhere below it. A
	// texture coordinate or vertex colour (or a swizzle of one) is an interpolant already.
	bool Computes(FMcpEClassId ClassIn)
	{
		const FMcpENode* Node = Chosen(ClassIn);
		if (!Node || Node->IsNum() || Node->IsSym())
		{
			return false;
		}
		if (IsOpaqueOp(Node->Op))
		{
			const FString Kind = Node->Op.ToString().Mid(FCString::Strlen(OpaquePrefix));
			return Kind == TEXT("MaterialExpressionPanner") || Kind == TEXT("MaterialExpressionRotator");
		}
		if (Node->Op != Mask && Node->Op != Append && Node->Op != V2 && Node->Op != V3 && Node->Op != V4)
		{
			return true;
		}
		for (FMcpEClassId Child : Node->Children)
		{
			if (Computes(Child))
			{
				return true;
			}
		}
		return false;
	}

	TArray<FMcpEClassId> PixelRoots;
	TSet<FMcpEClassId> VertexSide;

private:
	// A setting of the opaque expression that computes Class (expressions of one key share their settings).
	FString Prop(FMcpEClassId Class, const TCHAR* Name) const
	{
		for (const TPair<FMcpEClassId, McpIrEGraph::FOrigin>& Item : Lowering.Origins)
		{
			const FMcpIrNode* Node = Graph.Find(Item.Key) == Class ? Ir.FindNode(Item.Value.Node) : nullptr;
			if (Node && IsOpaqueOp(Item.Value.Op))
			{
				return Node->Props.FindRef(Name);
			}
		}
		return FString();
	}

	// An input of an opaque expression: unwired takes the expression's own default.
	bool InputIs(const FMcpENode& Node, int32 Input, std::initializer_list<EVary> Allowed, bool bUnwiredOk)
	{
		if (!Node.Children.IsValidIndex(Input + 1))
		{
			return bUnwiredOk;
		}
		const FMcpENode* Child = Chosen(Node.Children[Input + 1]);
		if (Child && Child->Op == None)
		{
			return bUnwiredOk;
		}
		const EVary Got = Vary(Node.Children[Input + 1]);
		for (EVary Ok : Allowed)
		{
			if (Got == Ok)
			{
				return true;
			}
		}
		return false;
	}

	EVary Classify(FMcpEClassId Class)
	{
		const FMcpENode* Node = Chosen(Class);
		if (!Node || Node->Op == None)
		{
			return EVary::Other;
		}
		if ((Graph.Data(Class).Flags & Uniform) || Node->IsNum())
		{
			return EVary::Uniform;
		}
		if (IsOpaqueOp(Node->Op))
		{
			const FString Kind = Node->Op.ToString().Mid(FCString::Strlen(OpaquePrefix));
			const bool bUnMirrored = Prop(Class, TEXT("UnMirrorU")) == TEXT("True") || Prop(Class, TEXT("UnMirrorV")) == TEXT("True");
			if ((Kind == TEXT("MaterialExpressionTextureCoordinate") && !bUnMirrored) || Kind == TEXT("MaterialExpressionVertexColor"))
			{
				return EVary::Affine;
			}
			if (Kind == TEXT("MaterialExpressionTime"))
			{
				return EVary::Uniform;
			}
			// Panner: coordinate + speed * time (affine unless it keeps only the fractional part). Rotator: a rotation
			// of the coordinate about a fixed centre by an angle of time (affine in the coordinate).
			const bool bCoordinate = InputIs(*Node, 0, {EVary::Affine, EVary::Uniform}, true);
			const bool bTime = InputIs(*Node, 1, {EVary::Uniform}, true);
			if (Kind == TEXT("MaterialExpressionPanner") && bCoordinate && bTime && InputIs(*Node, 2, {EVary::Uniform}, true)
				&& Prop(Class, TEXT("bFractionalPart")) != TEXT("True"))
			{
				return EVary::Affine;
			}
			return Kind == TEXT("MaterialExpressionRotator") && bCoordinate && bTime ? EVary::Affine : EVary::Other;
		}
		TArray<EVary, TInlineAllocator<4>> In;
		bool bAllUniform = true, bAllAffineOrUniform = true;
		for (FMcpEClassId Child : Node->Children)
		{
			const bool bSym = Graph.Class(Graph.Find(Child)).Nodes.ContainsByPredicate([](const FMcpENode& Each) { return Each.IsSym(); });
			In.Add(bSym ? EVary::Uniform : Vary(Child)); // a mask's channel letters
			bAllUniform &= In.Last() == EVary::Uniform;
			bAllAffineOrUniform &= In.Last() != EVary::Other;
		}
		if (bAllUniform)
		{
			return EVary::Uniform;
		}
		const FName Op = Node->Op;
		if ((Op == Add || Op == Sub || Op == OneMinus || Op == Mask || Op == Append || Op == V2 || Op == V3 || Op == V4) && bAllAffineOrUniform)
		{
			return EVary::Affine;
		}
		if (Op == Mul && In.Num() == 2 && bAllAffineOrUniform && (In[0] == EVary::Uniform || In[1] == EVary::Uniform))
		{
			return EVary::Affine;
		}
		if ((Op == Div || Op == Dot) && In.Num() == 2 && bAllAffineOrUniform && In[1] == EVary::Uniform)
		{
			return EVary::Affine;
		}
		if (Op == Dot && In.Num() == 2 && In[0] == EVary::Uniform && In[1] == EVary::Affine)
		{
			return EVary::Affine;
		}
		return Op == Lerp && In.Num() == 3 && bAllAffineOrUniform && In[2] == EVary::Uniform ? EVary::Affine : EVary::Other;
	}

	const FMcpIrGraph& Ir;
	const FMcpEGraph& Graph;
	const McpIrEGraph::FLowering& Lowering;
	const FMcpExtraction& Extraction;
	const FMcpNodeCost& Cost;
	TMap<FMcpEClassId, EVary> Memo;
};
} // namespace McpMaterialEGraph::Interpolation
