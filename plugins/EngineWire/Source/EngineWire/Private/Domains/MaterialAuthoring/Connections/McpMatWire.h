#pragma once

#include "CoreMinimal.h"
#include "MaterialExpressionIO.h"
#include "Materials/MaterialExpression.h"

namespace McpMaterialAuthoringHandlers
{
// Whether Part (a wire, or another output) has just the channels Output gives.
template <typename TPart>
bool McpSameChannels(const FExpressionOutput& Output, const TPart& Part)
{
  return Output.Mask && Part.Mask && !Output.MaskR == !Part.MaskR && !Output.MaskG == !Part.MaskG && !Output.MaskB == !Part.MaskB &&
         !Output.MaskA == !Part.MaskA;
}

// The channels a wire carries ("A", "RG"), empty when it is the whole of its source's default output. A wire from Vertex
// Color's alpha and one from its color both read sourceOutputIndex 0, so whether a mask was there could not be seen.
inline FString McpWireChannels(const FExpressionInput& Input)
{
  FString Channels;
  if (!Input.Expression || !Input.Mask) {
    return Channels;
  }
  const TArray<FExpressionOutput>& Outputs = Input.Expression->GetOutputs();
  if (Input.OutputIndex == 0 && Outputs.Num() > 0 && McpSameChannels(Outputs[0], Input)) {
    return Channels;
  }
  Channels += Input.MaskR ? TEXT("R") : TEXT("");
  Channels += Input.MaskG ? TEXT("G") : TEXT("");
  Channels += Input.MaskB ? TEXT("B") : TEXT("");
  Channels += Input.MaskA ? TEXT("A") : TEXT("");
  return Channels;
}
} // namespace McpMaterialAuthoringHandlers
