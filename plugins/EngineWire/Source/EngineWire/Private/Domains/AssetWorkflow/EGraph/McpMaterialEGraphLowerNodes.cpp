// Copyright (c) 2025 EngineWire Contributors
//
// Lowering one material expression to an e-graph term, by its class, as Unreal's HLSL translator reads it.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLowerer.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"

namespace McpMaterialEGraph
{
FMcpEClassId FLowerer::Lower(const FMcpIrNode& Node, int32 OutputIndex)
{
	const FString Class = ClassOf(Node.Kind);
	auto In = [this, &Node](int32 Index, const TCHAR* Prop = nullptr, double Default = 0.0) { return Input(Node, Index, Prop, Default); };
	auto Bin = [&](FName Op, double DefaultA, double DefaultB) { return Math(Node, Op, {In(0, TEXT("ConstA"), DefaultA), In(1, TEXT("ConstB"), DefaultB)}); };
	auto Un = [&](FName Op) { return IsWired(Node, 0) ? Math(Node, Op, {In(0)}) : Opaque(Node, OutputIndex); };
	if (Class == TEXT("MaterialExpressionAdd")) return Bin(Add, 0.0, 1.0);
	if (Class == TEXT("MaterialExpressionSubtract")) return Bin(Sub, 1.0, 1.0);
	if (Class == TEXT("MaterialExpressionMultiply")) return Bin(Mul, 0.0, 1.0);
	if (Class == TEXT("MaterialExpressionDivide")) return Bin(Div, 1.0, 2.0);
	if (Class == TEXT("MaterialExpressionMin")) return Bin(Min, 0.0, 1.0);
	if (Class == TEXT("MaterialExpressionMax")) return Bin(Max, 0.0, 1.0);
	if (Class == TEXT("MaterialExpressionLinearInterpolate"))
	{
		return Math(Node, Lerp, {In(0, TEXT("ConstA"), 0.0), In(1, TEXT("ConstB"), 1.0), In(2, TEXT("ConstAlpha"), 0.5)});
	}
	if (Class == TEXT("MaterialExpressionClamp"))
	{
		if (!IsWired(Node, 0))
		{
			return Opaque(Node, OutputIndex);
		}
		const FString* Mode = Node.Props.Find(TEXT("ClampMode"));
		const FMcpEClassId X = In(0);
		if (Mode && Mode->Contains(TEXT("ClampMin")))
		{
			return Math(Node, Max, {X, In(1, TEXT("MinDefault"), 0.0)});
		}
		if (Mode && Mode->Contains(TEXT("ClampMax")))
		{
			return Math(Node, Min, {X, In(2, TEXT("MaxDefault"), 1.0)});
		}
		return Math(Node, Clamp, {X, In(1, TEXT("MinDefault"), 0.0), In(2, TEXT("MaxDefault"), 1.0)});
	}
	if (Class == TEXT("MaterialExpressionSaturate")) return Un(Sat);
	if (Class == TEXT("MaterialExpressionAbs")) return Un(Abs);
	if (Class == TEXT("MaterialExpressionOneMinus")) return Un(OneMinus);
	if (Class == TEXT("MaterialExpressionSquareRoot")) return Un(Sqrt);
	if (Class == TEXT("MaterialExpressionFloor")) return Un(Floor);
	if (Class == TEXT("MaterialExpressionCeil")) return Un(Ceil);
	if (Class == TEXT("MaterialExpressionFrac")) return Un(Frac);
	if (Class == TEXT("MaterialExpressionNormalize")) return Un(Norm);
	if (Class == TEXT("MaterialExpressionSine") || Class == TEXT("MaterialExpressionCosine"))
	{
		if (!IsWired(Node, 0))
		{
			return Opaque(Node, OutputIndex);
		}
		const double Period = Prop(Node, TEXT("Period"), 1.0);
		FMcpEClassId X = In(0);
		if (Period > 0.0)
		{
			X = Math(Node, Mul, {X, Graph.AddNum(F32(2.0 * UE_DOUBLE_PI / Period))});
		}
		return Math(Node, Class == TEXT("MaterialExpressionSine") ? Sin : Cos, {X});
	}
	if (Class == TEXT("MaterialExpressionPower"))
	{
		if (!IsWired(Node, 0))
		{
			return Opaque(Node, OutputIndex);
		}
		return Math(Node, PPow, {In(0), In(1, TEXT("ConstExponent"), 2.0)});
	}
	if (Class == TEXT("MaterialExpressionDotProduct") || Class == TEXT("MaterialExpressionAppendVector"))
	{
		if (!IsWired(Node, 0) || !IsWired(Node, 1))
		{
			return Opaque(Node, OutputIndex);
		}
		return Math(Node, Class == TEXT("MaterialExpressionDotProduct") ? Dot : Append, {In(0), In(1)});
	}
	if (Class == TEXT("MaterialExpressionComponentMask"))
	{
		FString Picked;
		for (const TCHAR* Letter : {TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A")})
		{
			if (BoolProp(Node, Letter))
			{
				Picked += Letter;
			}
		}
		if (!IsWired(Node, 0) || Picked.IsEmpty())
		{
			return Opaque(Node, OutputIndex);
		}
		return Math(Node, Mask, {Graph.AddSym(FName(*Picked)), In(0)});
	}
	// A constant, or (with a Site hook) the site it is read from.
	auto Constant = [this, &Node](const TCHAR* Name, int32 Component, double Value)
	{
		return Options.Site ? Options.Site(Graph, Node.Id, Name, FString(), Component, Value) : Graph.AddNum(Value);
	};
	if (Class == TEXT("MaterialExpressionConstant"))
	{
		const FMcpEClassId Made = Constant(TEXT("R"), 0, Prop(Node, TEXT("R"), 0.0));
		Out.Origins.Add(Made, {Node.Id, 0, FMcpTerm::NumOp()});
		return Made;
	}
	if (Class == TEXT("MaterialExpressionConstant2Vector") || Class == TEXT("MaterialExpressionConstant3Vector") || Class == TEXT("MaterialExpressionConstant4Vector"))
	{
		TArray<double> Values = Class == TEXT("MaterialExpressionConstant2Vector")
			? TArray<double>{Prop(Node, TEXT("R"), 0.0), Prop(Node, TEXT("G"), 0.0)} : Color(Node, TEXT("Constant"));
		// Constant3Vector's first output is RGB; its R, G, B outputs (and Constant4Vector's) are components.
		const int32 Width = Class == TEXT("MaterialExpressionConstant2Vector") ? 2 : Class == TEXT("MaterialExpressionConstant3Vector") ? 3 : 4;
		const TCHAR* Holder = Class == TEXT("MaterialExpressionConstant2Vector") ? nullptr : TEXT("Constant");
		auto Component = [&](int32 Index)
		{
			static const TCHAR* Names[] = {TEXT("R"), TEXT("G")};
			return Constant(Holder ? Holder : Names[Index], Holder ? Index : 0, Values[Index]);
		};
		if (OutputIndex > 0)
		{
			return OutputIndex - 1 < Width ? Component(OutputIndex - 1) : Opaque(Node, OutputIndex);
		}
		TArray<FMcpEClassId> Parts;
		for (int32 Index = 0; Index < Width; ++Index)
		{
			Parts.Add(Component(Index));
		}
		const FMcpEClassId Made = Graph.AddOp(Width == 2 ? V2 : Width == 3 ? V3 : V4, Parts);
		Out.Origins.Add(Made, {Node.Id, 0, Width == 2 ? V2 : Width == 3 ? V3 : V4});
		return Made;
	}
	if (Class == TEXT("MaterialExpressionReroute"))
	{
		return IsWired(Node, 0) ? In(0) : Opaque(Node, OutputIndex);
	}
	if (Class == TEXT("MaterialExpressionStaticSwitch") && !IsWired(Node, 2))
	{
		// An unwired Value is the DefaultValue, fixed at compile time: the switch is its chosen branch.
		const int32 Branch = BoolProp(Node, TEXT("DefaultValue")) ? 0 : 1;
		if (IsWired(Node, Branch))
		{
			return In(Branch);
		}
	}
	if (Class == TEXT("MaterialExpressionStaticSwitchParameter") && IsWired(Node, 0) && IsWired(Node, 1))
	{
		const FString* Name = Node.Props.Find(TEXT("ParameterName"));
		// Not kept when unused: a static switch that no longer selects anything still splits material instances
		// into shader permutations while it is in the graph.
		// Its default is part of which switch it is, as for every static parameter (Opaque): the material draws that branch.
		const FString Key = (Name ? *Name : FString(TEXT("None"))) + (BoolProp(Node, TEXT("DefaultValue")) ? TEXT("|on") : TEXT("|off"));
		return Math(Node, SSwitch, {Graph.AddSym(FName(*Key)), In(0), In(1)});
	}
	return Opaque(Node, OutputIndex);
}
} // namespace McpMaterialEGraph
