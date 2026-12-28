#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Landscape/McpLandscapeShared.h"

#include "Dom/JsonObject.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeEdit.h"
#include "LandscapeInfo.h"
#include "LandscapeLayerInfoObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

bool UEngineWireSubsystem::HandlePaintLandscapeLayer(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  FString LayerName;
  if (!Payload->TryGetStringField(TEXT("layerName"), LayerName) ||
      LayerName.IsEmpty()) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("layerName required"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  // Three shapes: a brush disc (location + radius in world units), a vertex region,
  // or neither for the whole landscape. The brush used to be ignored, so a disc
  // call painted wherever the default region fell.
  const bool bBrush = Payload->HasField(TEXT("location"));
  const double BrushRadius = GetJsonNumberField(Payload, TEXT("radius"));
  if (bBrush && BrushRadius <= 0.0) {
    SendAutomationError(RequestingSocket, RequestId,
                        TEXT("radius (world units, above 0) is required with location"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }
  double Strength = GetJsonNumberField(Payload, TEXT("strength"), 1.0);
  Strength = FMath::Clamp(Strength, 0.0, 1.0);
  bool bSkipFlush = false;
  Payload->TryGetBoolField(TEXT("skipFlush"), bSkipFlush);

  ULandscapeInfo *LandscapeInfo = nullptr;
  ALandscape *Landscape = McpLandscapeHandlers::ResolveLandscapeOrReply(
      *this, RequestId, Payload, RequestingSocket, &LandscapeInfo);
  if (!Landscape) {
    return true;
  }

  ULandscapeLayerInfoObject *LayerInfo = nullptr;
  for (const FLandscapeInfoLayerSettings &Layer :
       LandscapeInfo->Layers) {
    if (Layer.LayerName == FName(*LayerName)) {
      LayerInfo = Layer.LayerInfoObj;
      break;
    }
  }
  // Holes are a layer of the engine's own: what is drawn finds it by its name, the collision by its object alone. A layer info made here
  // under that name (for a landscape not loaded from a file yet) cut a hole one could look through and not go through. And over a material
  // without the mask the engine paints none, and says nothing.
  const FLandscapeInfoLayerSettings Holes(ALandscapeProxy::VisibilityLayer, Landscape);
  if (ALandscapeProxy::VisibilityLayer && Holes.LayerName == FName(*LayerName)) {
    bool bCuts = false;
    for (const auto &Each : LandscapeInfo->XYtoComponentMap) { // every part of it that is loaded
      bCuts = bCuts || (Each.Value && Each.Value->IsLandscapeHoleMaterialValid());
    }
    if (!bCuts) {
      SendAutomationError(RequestingSocket, RequestId,
                          FString::Printf(TEXT("The material of %s cuts no holes, so none was painted: it needs blend mode Masked and a LandscapeVisibilityMask node "
                                               "wired to Opacity Mask (material.add_material_node, material.set_material_property)."), *Landscape->GetActorLabel()),
                          TEXT("INVALID_MATERIAL"));
      return true;
    }
    if (LayerInfo != ALandscapeProxy::VisibilityLayer) {
      LandscapeInfo->Layers.RemoveAll([&Holes](const FLandscapeInfoLayerSettings &Layer) { return Layer.LayerName == Holes.LayerName; });
      LandscapeInfo->Layers.Add(Holes);
      LayerInfo = ALandscapeProxy::VisibilityLayer;
    }
  }
  // A layer the landscape lacks takes the layer info asset at layerInfoPath when given,
  // rather than a transient object that lives only inside this landscape.
  const FString LayerInfoPath = GetJsonStringField(Payload, TEXT("layerInfoPath"));
  if (!LayerInfo && !LayerInfoPath.IsEmpty()) {
    LayerInfo = LoadObject<ULandscapeLayerInfoObject>(nullptr, *LayerInfoPath);
    if (!LayerInfo) {
      SendAutomationError(RequestingSocket, RequestId,
                          FString::Printf(TEXT("Landscape layer info not found: %s"), *LayerInfoPath),
                          TEXT("ASSET_NOT_FOUND"));
      return true;
    }
    // The asset names its own layer; a mismatch would add a second layer under another name.
    const FLandscapeInfoLayerSettings AssetLayer(LayerInfo, Landscape);
    if (AssetLayer.LayerName != FName(*LayerName)) {
      SendAutomationError(RequestingSocket, RequestId,
                          FString::Printf(TEXT("%s is the layer info of layer '%s', not '%s'"), *LayerInfoPath,
                                          *AssetLayer.LayerName.ToString(), *LayerName),
                          TEXT("INVALID_ARGUMENT"));
      return true;
    }
    LandscapeInfo->Layers.Add(AssetLayer);
  }
  if (!LayerInfo) {
    ULandscapeLayerInfoObject *NewLayerInfo =
        NewObject<ULandscapeLayerInfoObject>(
            Landscape,
            FName(*FString::Printf(TEXT("LayerInfo_%s"),
                                   *LayerName)),
            RF_Public | RF_Transactional);
    McpLandscapeHandlers::SetLayerInfoName(NewLayerInfo, FName(*LayerName));
    LandscapeInfo->Layers.Add(
        FLandscapeInfoLayerSettings(NewLayerInfo, Landscape));
    LayerInfo = NewLayerInfo;
  }

  int32 PaintMinX = 0, PaintMinY = 0, PaintMaxX = 0, PaintMaxY = 0;
  FVector BrushCenter = FVector::ZeroVector;
  double BrushRadiusQuads = 0.0;
  if (bBrush) {
    BrushCenter = Landscape->GetActorTransform().InverseTransformPosition(
        ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector));
    BrushRadiusQuads = BrushRadius / FMath::Max(FMath::Abs(Landscape->GetActorScale3D().X), 1.0e-4);
    PaintMinX = FMath::FloorToInt(BrushCenter.X - BrushRadiusQuads);
    PaintMinY = FMath::FloorToInt(BrushCenter.Y - BrushRadiusQuads);
    PaintMaxX = FMath::CeilToInt(BrushCenter.X + BrushRadiusQuads);
    PaintMaxY = FMath::CeilToInt(BrushCenter.Y + BrushRadiusQuads);
  }
  int32 LMinX, LMinY, LMaxX, LMaxY;
  // No extent (a World Partition landscape with nothing loaded) left the region as sent: unclamped, its pixel count
  // overflows the size test below. Refused as the heightmap and erosion edits refuse it.
  if (!LandscapeInfo->GetLandscapeExtent(LMinX, LMinY, LMaxX, LMaxY)) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("Failed to get landscape extent"), TEXT("INVALID_LANDSCAPE"));
    return true;
  }
  if (!bBrush) {
    // The region, each bound left out at the landscape's extent (a region with one bound sent kept the other three at
    // -1, clamped to where min > max), else the whole landscape: the heightmap actions' reader.
    McpLandscapeHandlers::McpApplyHeightmapRegionFromPayload(Payload, LMinX, LMinY, LMaxX, LMaxY, PaintMinX, PaintMinY,
                                                             PaintMaxX, PaintMaxY);
  }
  if (bBrush && (PaintMaxX < LMinX || PaintMinX > LMaxX || PaintMaxY < LMinY || PaintMinY > LMaxY)) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("Brush lies outside the landscape"),
                        TEXT("OUT_OF_BOUNDS"));
    return true;
  }
  PaintMinX = FMath::Clamp(PaintMinX, LMinX, LMaxX);
  PaintMinY = FMath::Clamp(PaintMinY, LMinY, LMaxY);
  PaintMaxX = FMath::Clamp(PaintMaxX, LMinX, LMaxX);
  PaintMaxY = FMath::Clamp(PaintMaxY, LMinY, LMaxY);
  if (PaintMinX > PaintMaxX || PaintMinY > PaintMaxY) {
    SendAutomationError(
        RequestingSocket, RequestId,
        TEXT("Invalid paint region: min > max after clamping"),
        TEXT("INVALID_REGION"));
    return true;
  }

  const uint8 PaintValue =
      static_cast<uint8>(Strength * 255.0);
  const int32 RegionSizeX = PaintMaxX - PaintMinX + 1;
  const int32 RegionSizeY = PaintMaxY - PaintMinY + 1;
  constexpr int32 MaxRegionPixels = 16777216;
  if (RegionSizeX * RegionSizeY > MaxRegionPixels) {
    SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(
            TEXT("Paint region too large: %dx%d (%d pixels). Maximum: %d"),
            RegionSizeX, RegionSizeY, RegionSizeX * RegionSizeY,
            MaxRegionPixels),
        TEXT("REGION_TOO_LARGE"));
    return true;
  }

  // Without a layer and the upload (false), the paint never showed and the next layer merge wrote over it.
  const McpLandscapeHandlers::FMcpLandscapeEditScope Edit(Landscape, TEXT("Paint Landscape Layer"), bSkipFlush);
  FLandscapeEditDataInterface LandscapeEdit(LandscapeInfo);
  TArray<uint8> AlphaData;
  AlphaData.Init(bBrush ? 0 : PaintValue, RegionSizeX * RegionSizeY);
  if (bBrush) {
    // Outside the disc the current weights are written back unchanged.
    LandscapeEdit.GetWeightDataFast(LayerInfo, PaintMinX, PaintMinY, PaintMaxX, PaintMaxY,
                                    AlphaData.GetData(), RegionSizeX);
    for (int32 Y = PaintMinY; Y <= PaintMaxY; ++Y) {
      for (int32 X = PaintMinX; X <= PaintMaxX; ++X) {
        if (FVector2D::Distance(FVector2D(X, Y), FVector2D(BrushCenter.X, BrushCenter.Y)) <= BrushRadiusQuads) {
          AlphaData[(Y - PaintMinY) * RegionSizeX + (X - PaintMinX)] = PaintValue;
        }
      }
    }
  }
  LandscapeEdit.SetAlphaData(LayerInfo, PaintMinX, PaintMinY,
                             PaintMaxX, PaintMaxY,
                             AlphaData.GetData(), RegionSizeX);
  if (!bSkipFlush) {
    LandscapeEdit.Flush();
  }
  Landscape->MarkPackageDirty();

  TSharedPtr<FJsonObject> Resp =
      McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("landscapePath"),
                       Landscape->GetPackage()->GetPathName());
  Resp->SetStringField(TEXT("landscapeName"),
                       Landscape->GetActorLabel());
  Resp->SetStringField(TEXT("layerName"), LayerName);
  Resp->SetNumberField(TEXT("strength"), Strength);
  Resp->SetStringField(TEXT("layerInfoPath"), LayerInfo->GetPathName());
  Resp->SetNumberField(TEXT("regionMinX"), PaintMinX);
  Resp->SetNumberField(TEXT("regionMinY"), PaintMinY);
  Resp->SetNumberField(TEXT("regionMaxX"), PaintMaxX);
  Resp->SetNumberField(TEXT("regionMaxY"), PaintMaxY);
  Edit.DescribeInto(Resp);
  McpHandlerUtils::AddVerification(Resp, Landscape);
  SendAutomationResponse(
      RequestingSocket, RequestId, true,
      TEXT("Layer painted successfully"), Resp, FString());
  return true;
}
