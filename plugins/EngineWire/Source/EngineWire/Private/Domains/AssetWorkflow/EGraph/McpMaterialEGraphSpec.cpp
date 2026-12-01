// Copyright (c) 2025 EngineWire Contributors
//
// Which material expression computes each e-graph operator, with its inputs and settings (for the writer).

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphWriter.h"

namespace McpMaterialEGraph
{
FString FloatText(double Value)
{
	return FString::Printf(TEXT("%.9g"), static_cast<float>(Value));
}

bool SpecFor(const FMcpEGraph& Graph, const FMcpENode& Node, FExpressionSpec& Out)
{
	const FName Op = Node.Op;
	auto Binary = [&](const TCHAR* Class)
	{
		Out.Class = Class;
		Out.InputOf = {0, 1};
		Out.ConstPropOf = {TEXT("ConstA"), TEXT("ConstB")};
		return true;
	};
	if (Op == Add) return Binary(TEXT("MaterialExpressionAdd"));
	if (Op == Sub) return Binary(TEXT("MaterialExpressionSubtract"));
	if (Op == Mul) return Binary(TEXT("MaterialExpressionMultiply"));
	if (Op == Div) return Binary(TEXT("MaterialExpressionDivide"));
	if (Op == Min) return Binary(TEXT("MaterialExpressionMin"));
	if (Op == Max) return Binary(TEXT("MaterialExpressionMax"));
	if (Op == Lerp)
	{
		Out.Class = TEXT("MaterialExpressionLinearInterpolate");
		Out.InputOf = {0, 1, 2};
		Out.ConstPropOf = {TEXT("ConstA"), TEXT("ConstB"), TEXT("ConstAlpha")};
		return true;
	}
	if (Op == Clamp)
	{
		Out.Class = TEXT("MaterialExpressionClamp");
		Out.InputOf = {0, 1, 2};
		Out.ConstPropOf = {FString(), TEXT("MinDefault"), TEXT("MaxDefault")};
		Out.Props.Add(TEXT("ClampMode"), TEXT("CMODE_Clamp"));
		return true;
	}
	if (Op == PPow)
	{
		Out.Class = TEXT("MaterialExpressionPower");
		Out.InputOf = {0, 1};
		Out.ConstPropOf = {FString(), TEXT("ConstExponent")};
		return true;
	}
	auto Unary = [&](const TCHAR* Class)
	{
		Out.Class = Class;
		Out.InputOf = {0};
		Out.ConstPropOf = {FString()};
		return true;
	};
	if (Op == Sat) return Unary(TEXT("MaterialExpressionSaturate"));
	if (Op == Abs) return Unary(TEXT("MaterialExpressionAbs"));
	if (Op == OneMinus) return Unary(TEXT("MaterialExpressionOneMinus"));
	if (Op == Sqrt) return Unary(TEXT("MaterialExpressionSquareRoot"));
	if (Op == Floor) return Unary(TEXT("MaterialExpressionFloor"));
	if (Op == Ceil) return Unary(TEXT("MaterialExpressionCeil"));
	if (Op == Frac) return Unary(TEXT("MaterialExpressionFrac"));
	if (Op == Norm) return Unary(TEXT("MaterialExpressionNormalize"));
	if (Op == Sin || Op == Cos)
	{
		// Period 0: the raw function of the input (a Sine's 2 pi / Period scale is a Mul the writer folds back in).
		Unary(Op == Sin ? TEXT("MaterialExpressionSine") : TEXT("MaterialExpressionCosine"));
		Out.Props.Add(TEXT("Period"), TEXT("0"));
		return true;
	}
	if (Op == Dot || Op == Append)
	{
		Out.Class = Op == Dot ? TEXT("MaterialExpressionDotProduct") : TEXT("MaterialExpressionAppendVector");
		Out.InputOf = {0, 1};
		Out.ConstPropOf = {FString(), FString()};
		return true;
	}
	if (Op == SSwitch)
	{
		// (SSwitch name whenTrue whenFalse): written only onto the parameter it came from (FWriter::Emit), whose name,
		// default and group stay; its two inputs are the branches.
		Out.Class = TEXT("MaterialExpressionStaticSwitchParameter");
		Out.InputOf = {INDEX_NONE, 0, 1};
		Out.ConstPropOf = {FString(), FString(), FString()};
		return true;
	}
	if (Op == Mask)
	{
		const FString Picked = Letters(Graph, Node.Children[0]);
		Out.Class = TEXT("MaterialExpressionComponentMask");
		Out.InputOf = {INDEX_NONE, 0};
		Out.ConstPropOf = {FString(), FString()};
		for (const TCHAR* Letter : {TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A")})
		{
			Out.Props.Add(Letter, Picked.Contains(Letter) ? TEXT("True") : TEXT("False"));
		}
		return true;
	}
	if (Node.IsNum())
	{
		Out.Class = TEXT("MaterialExpressionConstant");
		Out.Props.Add(TEXT("R"), FloatText(Node.Value));
		return true;
	}
	if (Op == V2 || Op == V3 || Op == V4)
	{
		TArray<double> Values;
		for (FMcpEClassId Child : Node.Children)
		{
			const FMcpEClassData& Data = Graph.Data(Child);
			Values.Add(Data.bConst && Data.Const.Num() == 1 ? Data.Const[0] : 0.0);
		}
		Out.InputOf.Init(INDEX_NONE, Values.Num());
		Out.ConstPropOf.Init(FString(), Values.Num());
		if (Op == V2)
		{
			Out.Class = TEXT("MaterialExpressionConstant2Vector");
			Out.Props.Add(TEXT("R"), FloatText(Values[0]));
			Out.Props.Add(TEXT("G"), FloatText(Values[1]));
		}
		else
		{
			Out.Class = Op == V3 ? TEXT("MaterialExpressionConstant3Vector") : TEXT("MaterialExpressionConstant4Vector");
			Out.Props.Add(TEXT("Constant"), FString::Printf(TEXT("(R=%s,G=%s,B=%s,A=%s)"), *FloatText(Values[0]), *FloatText(Values[1]),
				*FloatText(Values[2]), *FloatText(Values.IsValidIndex(3) ? Values[3] : (Op == V3 ? 1.0 : 0.0))));
		}
		return true;
	}
	return false;
}
} // namespace McpMaterialEGraph
