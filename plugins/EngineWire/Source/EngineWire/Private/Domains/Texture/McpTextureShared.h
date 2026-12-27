#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/PackageName.h"
#include "TextureResource.h"


#define TEXTURE_ERROR_RESPONSE(Msg) \
    do \
    { \
        Response->SetBoolField(TEXT("success"), false); \
        Response->SetStringField(TEXT("error"), Msg); \
        return Response; \
    } while (false)

namespace McpTextureHandlers
{

bool ValidateGeneratedTextureDimensions(double WidthValue, double HeightValue,
                                        const TCHAR* WidthName, const TCHAR* HeightName,
                                        int32& OutWidth, int32& OutHeight,
                                        FString& OutError);
bool ValidateTextureIterationCount(double Value, const TCHAR* Name,
                                   int32 MinValue, int32 MaxValue,
                                   int32& OutValue, FString& OutError);
FString NormalizeTexturePath(const FString& Path);
// The texture at RawPath through the shared canonicalizer (OutPath), or null with OutError: "<Field> is required" for an
// empty RawPath, "<Field>: no texture at '<RawPath>'" when no texture is there. Every texture action loads through it.
UTexture2D* LoadTextureAt(const FString& RawPath, const TCHAR* Field, FString& OutPath, FString& OutError);
// RawPath as a texture whose source is 8-bit BGRA or single-channel G8 (channel_extract output);
// null with OutError naming the source format otherwise. bConvertToBGRA8 rewrites a G8 source to
// BGRA8 in the asset, for the operations that edit it in place; the ones that only read use
// ReadSourceBGRA and leave the asset as it is.
UTexture2D* LoadSourceTexture(const FString& RawPath, const TCHAR* Field, FString& OutPath, FString& OutError,
                              bool bConvertToBGRA8 = false, FString* OutErrorCode = nullptr);
// Source mip 0 of a LoadSourceTexture result as a BGRA8 copy (G8 becomes gray in B, G and R,
// alpha 255); empty when the mip cannot be locked.
bool CanWriteDerived(const FString& Path, const FString& Name, const UTexture2D* Input);
TArray<uint8> ReadSourceBGRA(UTexture2D* Texture);
// Where a generated texture goes: outputPath (a full asset path) when given, else path/name.
bool ResolveOutputTarget(const TSharedPtr<FJsonObject>& Params, const FString& DefaultPath, const FString& DefaultName,
                         FString& OutPath, FString& OutName, FString& OutError);
// BGRA byte offsets a channel param names: R|Red, G|Green, B|Blue, A|Alpha, RGBA, or RGB (also when empty). None for any other
// name, which ChannelRefusal words: read as RGB, an edit in place rewrote all three channels and saved them.
TArray<int32> ChannelOffsets(const FString& Channel);
FString ChannelRefusal(const FString& Channel);
FAssetData GetTextureAssetDataByObjectPath(const FString& ObjectPath);
ENGINEWIRE_API UTexture2D* CreateEmptyTexture(const FString& PackagePath, const FString& TextureName, int32 Width, int32 Height, bool bHDR, const uint8* InitialBGRA = nullptr);
ENGINEWIRE_API bool UpdateTextureBGRA8(UTexture2D* Texture, int32 Width, int32 Height, const TArray<uint8>& Pixels);
ENGINEWIRE_API bool SaveTextureAsset(UTexture2D* Texture);
// What every generated texture reads first: its target (path and name, the folder /Game/Textures by default) and its
// size (width and height, 1024 each by default). False with OutError, the refusal, when either is refused.
bool ReadGeneratedTextureTarget(const TSharedPtr<FJsonObject>& Params, FString& OutPath, FString& OutName, int32& OutWidth,
                                int32& OutHeight, FString& OutError);
// A generated texture's last steps: an 8-bit texture at Path/Name holding Pixels (BGRA8, Width x Height), saved, and the
// reply "<Kind> texture '<Name>' created" with its verification; Response refused at the step that failed. Always 8-bit:
// the pixel writer fills BGRA8 source data, so an hdr request made an 8-bit texture labelled HDR, and hdr is not read.
TSharedPtr<FJsonObject> FinishGeneratedTexture(TSharedPtr<FJsonObject> Response, const FString& Path, const FString& Name,
                                               int32 Width, int32 Height, const TArray<uint8>& Pixels, const TCHAR* Kind);
// Why Name is no texture compression setting, and in OutValid those there are. Empty for one, with or without its TC_, which is Out then.
FString ParseCompression(const FString& Name, TextureCompressionSettings& Out, TArray<FString>& OutValid);
// Compresses a texture as Compression, as its editor does: masks and normal maps lose their sRGB with it. Not saved.
void SetCompression(UTexture& Texture, TextureCompressionSettings Compression);
float FBMNoise(float X, float Y, int32 Octaves, float Persistence, float Lacunarity, int32 Seed);

TSharedPtr<FJsonObject> HandleCreateNoiseTexture(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCreateGradientTexture(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCreatePatternTexture(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCreateTextTexture(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCreateVectorTexture(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCreateNormalFromHeight(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCreateAoFromMesh(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleTextureSettingsAction(const FString& SubAction, const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleTextureInfoAction(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleResizeTexture(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleTextureColorAction(const FString& SubAction, const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleTextureFilterAction(const FString& SubAction, const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleChannelPack(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCombineTextures(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleAdjustCurves(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleChannelExtract(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCreateRenderTarget(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleCreateTextureFromRenderTarget(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleExportTexture(const TSharedPtr<FJsonObject>& Params);
}

