// Copyright (c) 2025 EngineWire Contributors

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Domains/MaterialAuthoring/McpMatMainInputs.h"

#include "Dom/JsonObject.h"
#include "MaterialEditingLibrary.h"
#include "Misc/EngineVersionComparison.h"

#include MCP_MATERIAL_DOMAIN_HEADER
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"

bool UEngineWireSubsystem::HandleGetMaterialStats(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString AssetPath;
  if (!McpReadAssetPathOrReply(this, Socket, RequestId, Payload, AssetPath))
    return true;

  UObject *Asset = McpLoadAsset(AssetPath);
  UMaterialInterface *Material = Cast<UMaterialInterface>(Asset);

  if (!Material) {
    SendAutomationError(Socket, RequestId,
                        TEXT("Asset is not a Material"),
                        TEXT("INVALID_ASSET_TYPE"));
    return true;
  }

  // Ensure material is compiled
#if MCP_HAS_MATERIAL_ENSURE_IS_COMPLETE
  Material->EnsureIsComplete();
#endif

  TSharedPtr<FJsonObject> Stats = McpHandlerUtils::CreateResultObject();

  // Get actual shading model from the material
  FString ShadingModelStr = TEXT("Unknown");
  if (UMaterial *BaseMat = Material->GetMaterial()) {
    if (const UEnum *ShadingEnum = StaticEnum<EMaterialShadingModel>()) {
      ShadingModelStr = ShadingEnum->GetNameStringByValue(
          static_cast<int64>(BaseMat->GetShadingModels().GetFirstShadingModel()));
      ShadingModelStr.RemoveFromStart(TEXT("MSM_"));
    }
  }
  Stats->SetStringField(TEXT("shadingModel"), ShadingModelStr);

  // Blend mode and material domain via the shared UEnum lookup. Each field is
  // only emitted when the enum lookup yields a real name, so a lookup failure
  // leaves the field absent instead of publishing an invented label.
  if (UMaterial *BaseMat = Material->GetMaterial()) {
    if (const UEnum *BlendModeEnum = StaticEnum<EBlendMode>()) {
      const FString BlendModeName = BlendModeEnum->GetNameStringByValue(
          static_cast<int64>(BaseMat->GetBlendMode()));
      if (!BlendModeName.IsEmpty()) {
        Stats->SetStringField(TEXT("blendMode"), BlendModeName);
      }
    }
    if (const UEnum *DomainEnum = StaticEnum<EMaterialDomain>()) {
      const FString DomainName = DomainEnum->GetNameStringByValue(
          static_cast<int64>(BaseMat->MaterialDomain));
      if (!DomainName.IsEmpty()) {
        Stats->SetStringField(TEXT("materialDomain"), DomainName);
      }
    }
  }

  // What it costs to draw, as the material editor's Stats panel counts it. An editor that does not render has no shader to
  // count, and one that does not compile draws as the default material.
  const FMaterialStatistics Cost = UMaterialEditingLibrary::GetStatistics(Material);
  if (Cost.NumPixelShaderInstructions > 0 || Cost.NumVertexShaderInstructions > 0) {
    Stats->SetNumberField(TEXT("pixelShaderInstructions"), Cost.NumPixelShaderInstructions);
    Stats->SetNumberField(TEXT("vertexShaderInstructions"), Cost.NumVertexShaderInstructions);
    Stats->SetNumberField(TEXT("shaderSamplers"), Cost.NumSamplers);
  } else {
    Stats->SetStringField(TEXT("instructionsNotCounted"), TEXT("No compiled shader to count: this editor does not render (-nullrhi), or the material does not compile (material.compile_material says why)."));
  }

  // Graph census: one bounded pass over the material's expression list counts
  // nodes, texture samples, parameters (scalar/vector/texture) and static
  // switches. samplerCount keeps its legacy meaning (texture samples) beside
  // the explicitly named textureSampleCount so existing readers stay valid.
  int32 SamplerCount = 0;
  int32 NodeCount = 0;
  int32 ScalarParameterCount = 0;
  int32 VectorParameterCount = 0;
  int32 TextureParameterCount = 0;
  int32 StaticSwitchCount = 0;
  if (UMaterial *BaseMat = Material->GetMaterial()) {
    for (UMaterialExpression *Expr : MCP_GET_MATERIAL_EXPRESSIONS(BaseMat)) {
      if (!Expr) {
        continue;
      }
      NodeCount++;
      if (Expr->IsA<UMaterialExpressionTextureSample>()) {
        SamplerCount++;
      }
      if (Expr->IsA<UMaterialExpressionTextureSampleParameter>()) {
        TextureParameterCount++;
      }
      if (Expr->IsA<UMaterialExpressionScalarParameter>()) {
        ScalarParameterCount++;
      }
      if (Expr->IsA<UMaterialExpressionVectorParameter>()) {
        VectorParameterCount++;
      }
      if (Expr->IsA<UMaterialExpressionStaticSwitchParameter>() ||
          Expr->IsA<UMaterialExpressionStaticBoolParameter>()) {
        StaticSwitchCount++;
      }
    }
  }
  Stats->SetNumberField(TEXT("nodeCount"), NodeCount);
  Stats->SetNumberField(TEXT("textureSampleCount"), SamplerCount);
  Stats->SetNumberField(TEXT("samplerCount"), SamplerCount);
  Stats->SetNumberField(TEXT("scalarParameterCount"), ScalarParameterCount);
  Stats->SetNumberField(TEXT("vectorParameterCount"), VectorParameterCount);
  Stats->SetNumberField(TEXT("textureParameterCount"), TextureParameterCount);
  Stats->SetNumberField(TEXT("staticSwitchCount"), StaticSwitchCount);
  Stats->SetBoolField(TEXT("hasStaticSwitches"), StaticSwitchCount > 0);

  // Advertise the root output node identity: connect_nodes addresses the
  // material result node only as "Main"; stats is the always-reachable read that
  // must surface it along with its accepted inputs.
  Stats->SetStringField(TEXT("resultNode"), TEXT("Main"));
  TArray<TSharedPtr<FJsonValue>> ResultNodeInputs;
  // The same pin list connect_nodes accepts on "Main".
  if (UMaterial *BaseMat = Material->GetMaterial()) {
    ForEachMainMaterialInput(BaseMat, [&](const TCHAR *Input, FExpressionInput &) {
      ResultNodeInputs.Add(MakeShared<FJsonValueString>(Input));
    });
  }
  Stats->SetArrayField(TEXT("resultNodeInputs"), ResultNodeInputs);

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  // `details` is the field the asset.get_material_stats output contract declares.
  Resp->SetObjectField(TEXT("details"), Stats);
  SendAutomationResponse(Socket, RequestId, true,
                         TEXT("Material stats retrieved"), Resp, FString());
  return true;
}
