// McpFinish.h: process_asset process=finish, a crafted surface for models in plain colours. One even colour over every form reads as
// clay; paint worn off at the rims, dirt in the cracks, a grain and something to reflect make it a made thing. One shared material reads
// the masks McpMeshMasks bakes into a mesh, and each plain material gets an instance of it that keeps its colour.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UMaterial;
class UMaterialInstanceConstant;
class UMaterialInterface;

namespace McpFinish
{
/** What a plain material looks like. */
struct FLook
{
    FLinearColor Color = FLinearColor::Gray;
    FLinearColor Glow = FLinearColor::Black;
    float Metal = 0.0f;
    float Rough = 0.5f;
};

/** Why Material has no look an instance could keep (textures, see-through, a colour its graph works out), or nothing. */
FString ReadLook(UMaterialInterface& Material, FLook& Out);

/** The shared material, made or brought up to date; null with why. */
UMaterial* SharedMaterial(FString& OutWhy);

/** Look as parameters of Instance, with what follows from it: the colours of worn paint and dirt, and how much of the lamps shows. */
void WriteLook(UMaterialInstanceConstant& Instance, const FLook& Look);

bool HandleFinishModel(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFinish
