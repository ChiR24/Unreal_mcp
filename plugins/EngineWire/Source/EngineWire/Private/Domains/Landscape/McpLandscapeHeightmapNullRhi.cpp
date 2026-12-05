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
    const FString& Operation, int32 RegionSizeX, int32 RegionSizeY) {
  // The region as the edit resolved it against the landscape's extent, not as the payload spelled it.
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetBoolField(TEXT("success"), true);
  Resp->SetStringField(TEXT("landscapePath"),
                       Landscape->GetPackage()->GetPathName());
  Resp->SetStringField(TEXT("landscapeName"), Landscape->GetActorLabel());
  Resp->SetStringField(TEXT("operation"), Operation);
  // No vertex moved: the region's size is regionSizeX/Y (this counted it as moved).
  Resp->SetNumberField(TEXT("modifiedVertices"), 0);
  Resp->SetNumberField(TEXT("regionSizeX"), RegionSizeX);
  Resp->SetNumberField(TEXT("regionSizeY"), RegionSizeY);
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
