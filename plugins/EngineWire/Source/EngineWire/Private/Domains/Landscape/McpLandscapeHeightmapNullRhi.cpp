#include "Domains/Landscape/McpLandscapeHeightmapNullRhi.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Dom/JsonObject.h"
#include "Landscape.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpLandscapeHeightmap {
void SendNullRhiValidatedResponse(
    UEngineWireSubsystem& Subsystem, const FString& RequestId,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket, ALandscape* Landscape,
    const FString& Operation, const TSharedPtr<FJsonObject>& Payload) {
  int32 MinX = -1, MinY = -1, MaxX = -1, MaxY = -1;
  const TSharedPtr<FJsonObject> *RegionObj = nullptr;
  const TSharedPtr<FJsonObject> &From =
      Payload->TryGetObjectField(TEXT("region"), RegionObj) && RegionObj ? *RegionObj : Payload;
  From->TryGetNumberField(TEXT("minX"), MinX);
  From->TryGetNumberField(TEXT("minY"), MinY);
  From->TryGetNumberField(TEXT("maxX"), MaxX);
  From->TryGetNumberField(TEXT("maxY"), MaxY);
  const int32 RequestedSizeX = (MinX >= 0 && MaxX >= MinX) ? (MaxX - MinX + 1) : 1;
  const int32 RequestedSizeY = (MinY >= 0 && MaxY >= MinY) ? (MaxY - MinY + 1) : 1;

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetBoolField(TEXT("success"), true);
  Resp->SetStringField(TEXT("landscapePath"),
                       Landscape->GetPackage()->GetPathName());
  Resp->SetStringField(TEXT("landscapeName"), Landscape->GetActorLabel());
  Resp->SetStringField(TEXT("operation"), Operation);
  // No vertex moved: the region's size is regionSizeX/Y (this counted it as moved).
  Resp->SetNumberField(TEXT("modifiedVertices"), 0);
  Resp->SetNumberField(TEXT("regionSizeX"), RequestedSizeX);
  Resp->SetNumberField(TEXT("regionSizeY"), RequestedSizeY);
  Resp->SetBoolField(TEXT("flushSkipped"), true);
  Resp->SetBoolField(TEXT("headlessSafe"), true);
  Resp->SetBoolField(TEXT("heightmapEditSkipped"), true);
  Resp->SetStringField(
      TEXT("skipReason"),
      TEXT("Landscape heightmap edits are unsafe under NullRHI; the landscape, region and heightData were validated."));
  McpHandlerUtils::AddVerification(Resp, Landscape);
  Subsystem.SendAutomationResponse(
      RequestingSocket, RequestId, true,
      TEXT("Heightmap edit validated; landscape write skipped under NullRHI"),
      Resp, FString());
}
}
