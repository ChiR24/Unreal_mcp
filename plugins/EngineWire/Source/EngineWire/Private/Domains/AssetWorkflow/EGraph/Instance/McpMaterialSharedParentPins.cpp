// Copyright (c) 2025 EngineWire Contributors
//
// Which output of a material expression carries which components (McpMaterialSharedParent.h), so a constant vector's
// edges move to the vector parameter that replaces it by what they carry rather than by pin name.

#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParent.h"

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionConstant4Vector.h"
#include "Materials/MaterialExpressionVectorParameter.h"

namespace McpMaterialEGraph
{
// The components an expression class's output (by the name export gives it) carries. Output names differ across engines
// (5.0's Constant3Vector has one unnamed output, its whole value; later ones name RGB, R, G, B, A), the masks do not.
bool OutputComponents(UClass& Class, const FString& Pin, FComponents& Out)
{
	UMaterialExpression* Default = Class.GetDefaultObject<UMaterialExpression>();
	const TArray<FExpressionOutput>& Outputs = Default->GetOutputs();
	for (int32 Index = 0; Index < Outputs.Num(); ++Index)
	{
		if (McpGraphIrMaterial::OutputPinName(*Default, Index) != Pin)
		{
			continue;
		}
		const FExpressionOutput& Output = Outputs[Index];
		// An unmasked output is the expression's whole value: two, three or four components by the constant's class.
		const bool bTwo = Class.IsChildOf(UMaterialExpressionConstant2Vector::StaticClass());
		const bool bFour = Class.IsChildOf(UMaterialExpressionConstant4Vector::StaticClass());
		Out = Output.Mask ? FComponents{Output.MaskR != 0, Output.MaskG != 0, Output.MaskB != 0, Output.MaskA != 0} : FComponents{true, true, !bTwo, bFour};
		return true;
	}
	return false;
}

// The vector parameter's output that carries these components, if it has one.
bool VectorParameterPin(const FComponents& Wanted, FString& OutPin)
{
	UMaterialExpressionVectorParameter* Default = GetMutableDefault<UMaterialExpressionVectorParameter>();
	const TArray<FExpressionOutput>& Outputs = Default->GetOutputs();
	for (int32 Index = 0; Index < Outputs.Num(); ++Index)
	{
		FComponents Has;
		if (OutputComponents(*UMaterialExpressionVectorParameter::StaticClass(), McpGraphIrMaterial::OutputPinName(*Default, Index), Has) && Has == Wanted)
		{
			OutPin = McpGraphIrMaterial::OutputPinName(*Default, Index);
			return true;
		}
	}
	return false;
}
} // namespace McpMaterialEGraph
