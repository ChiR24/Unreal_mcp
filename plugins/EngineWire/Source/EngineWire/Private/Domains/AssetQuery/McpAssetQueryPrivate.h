#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
class FMcpBridgeWebSocket;
class UStaticMesh;
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"

namespace McpAssetQueryHandlers
{
bool HandleFindByMetadataTag(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);

bool HandleSearchAssets(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);

/** The classes the call's classNames name, put into Filter. False with OutError for a name no class has. */
bool FilterByClassNames(const TSharedPtr<FJsonObject>& Payload, FARFilter& Filter, FString& OutError);

bool HandleFindText(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);

// Retrieval by content (Retrieval/): a page of thumbnails to look at, captions written after looking, and the search.
bool HandleThumbnailSheet(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          TSharedPtr<FMcpBridgeWebSocket> Socket);
/** Asset as its thumbnail's scene draws it, at most Size by Size: from Payload's yaw and pitch, a material on OnMesh. What the
 *  picture measures; zero when nothing was drawn. */
FIntPoint DrawAssetPreview(UObject& Asset, const FJsonObject& Payload, UStaticMesh* OnMesh, int32 Size, TArray<FColor>& OutPixels);
bool HandlePreviewAsset(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCaptionAssets(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                         TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleFindAssetsLike(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          TSharedPtr<FMcpBridgeWebSocket> Socket);

// find_text reads the open level as one more asset under the searched paths: a search narrowed to /Game/UI read
// every actor of a level elsewhere and buried its few real matches. includeLevel, when given, decides outright.
inline bool FindTextIncludesLevel(const TSharedPtr<FJsonObject>& Payload, const TArray<FName>& Paths, const UWorld* World)
{
    bool bInclude = false;
    if (Payload->TryGetBoolField(TEXT("includeLevel"), bInclude))
    {
        return bInclude;
    }
    const FString Level = World->GetOutermost()->GetName();
    return Paths.ContainsByPredicate([&Level](const FName& Path) { return Level.StartsWith(Path.ToString() + TEXT("/")); });
}
}
