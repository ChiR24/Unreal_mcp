// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPathsResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonObject.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/Paths.h"

#include "ObjectTools.h"

bool UEngineWireSubsystem::HandleGenerateThumbnail(
    const FString &RequestId,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  FString AssetPath;
  if (!Payload->TryGetStringField(TEXT("assetPath"), AssetPath) ||
      AssetPath.IsEmpty()) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("assetPath required"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  // SECURITY: Validate asset path
  FString SafeAssetPath = SanitizeProjectRelativePath(AssetPath);
  if (SafeAssetPath.IsEmpty()) {
    SendAutomationError(RequestingSocket, RequestId,
        McpPathRefusalMessage(TEXT("path"), AssetPath),
        TEXT("SECURITY_VIOLATION"));
    return true;
  }

  const int32 Width = GetJsonIntField(Payload, TEXT("width"), 512);
  const int32 Height = GetJsonIntField(Payload, TEXT("height"), 512);
  if (Width < 1 || Height < 1 || Width > 4096 || Height > 4096) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("width and height must be between 1 and 4096"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  FString OutputPath;
  Payload->TryGetStringField(TEXT("outputPath"), OutputPath);
  // Resolved before anything renders: refused after, the thumbnail was already cached into the asset's package. A
  // .png only: any project file was writable here, so a config or source file could be replaced with image bytes.
  FString AbsolutePath;
  if (!OutputPath.IsEmpty()) {
    FString SafeOutputPath, ResolveError;
    if (!McpResolveProjectFilePath(OutputPath, AbsolutePath, SafeOutputPath, ResolveError) ||
        !SafeOutputPath.EndsWith(TEXT(".png"), ESearchCase::IgnoreCase)) {
      SendAutomationError(RequestingSocket, RequestId,
          FString::Printf(TEXT("outputPath must name a .png file inside the project: %s"), *OutputPath), TEXT("SECURITY_VIOLATION"));
      return true;
    }
    // Under Saved, where the editor keeps what it makes, the next picture replaces the last. A file anywhere else in the
    // project can be a piece of source art: it is replaced only when asked, as export_texture does.
    const bool bMadeFile = FPaths::IsUnderDirectory(AbsolutePath, FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()));
    if (!bMadeFile && FPaths::FileExists(AbsolutePath) && !GetJsonBoolField(Payload, TEXT("overwrite"), false)) {
      SendAutomationError(RequestingSocket, RequestId,
          FString::Printf(TEXT("%s already exists. Send overwrite true to replace it, or a path under Saved. Nothing was rendered."), *OutputPath),
          TEXT("FILE_EXISTS"));
      return true;
    }
  }

  // NOTE: ProcessAutomationRequest already dispatches to GameThread.
  // Wrapping ALL work (including fast existence checks) in AsyncTask(GameThread, ...)
  // caused the queued lambda to sit behind the current dispatch cycle, so responses
  // never reached the MCP server before the 30-second timeout (issues #138, #139).
  // Execute synchronously instead.
  SendProgressUpdate(RequestId, 0.0f,
      FString::Printf(TEXT("Starting thumbnail generation for: %s"), *SafeAssetPath), true);

  if (!McpAssetExists(SafeAssetPath)) {
    SendAutomationError(RequestingSocket, RequestId,
                        TEXT("Asset not found"),
                        TEXT("ASSET_NOT_FOUND"));
    return true;
  }

  UObject *Asset = McpLoadAsset(SafeAssetPath);
  if (!Asset) {
    SendAutomationError(RequestingSocket, RequestId,
                        TEXT("Failed to load asset"),
                        TEXT("LOAD_FAILED"));
    return true;
  }

  // A thumbnail is drawn by the renderer: an editor that does not render (-nullrhi) draws none, since the engine's
  // RenderThumbnail returns without a picture there. It answered success with nothing made, its receipt naming the
  // asset as changed.
  if (!FApp::CanEverRender()) {
    SendAutomationError(RequestingSocket, RequestId,
        TEXT("This editor does not render (it was started with -nullrhi), so it cannot draw a thumbnail; the asset is unchanged. "
             "The thumbnail stored in its package, if it has one, is what asset.thumbnail_sheet shows. Thumbnails need an editor that renders."),
        TEXT("NO_RENDERER"));
    return true;
  }

  // Send progress update before GPU operation
  SendProgressUpdate(RequestId, 50.0f,
      TEXT("Rendering thumbnail (GPU operation)..."), true);

  FObjectThumbnail ObjectThumbnail;
  ThumbnailTools::RenderThumbnail(
      Asset, Width, Height,
      ThumbnailTools::EThumbnailTextureFlushMode::NeverFlush, nullptr,
      &ObjectThumbnail);

  bool bSuccess = ObjectThumbnail.GetImageWidth() > 0 &&
                  ObjectThumbnail.GetImageHeight() > 0 && ObjectThumbnail.GetUncompressedImageData().Num() > 0;

  // The thumbnail goes into the asset's package, as the editor's own capture does: rendered and dropped, it left the
  // asset's thumbnail as it was while the package was marked changed. Engine content keeps its own: a dirty engine
  // package is one Save All would write. One asked for as a file leaves the asset alone: it was a picture to look at.
  UPackage *Package = Asset->GetOutermost();
  const bool bEngineContent = Package && McpSafeOperations::IsEngineContentPackage(Package->GetName());
  const bool bCached = bSuccess && Package && !bEngineContent && OutputPath.IsEmpty();
  if (bCached) {
    ThumbnailTools::CacheThumbnail(Asset->GetFullName(), &ObjectThumbnail, Package);
    Package->MarkPackageDirty();
  }

  FString WriteError;
  if (bSuccess && !OutputPath.IsEmpty()) {
    const TArray<uint8> &ImageData = ObjectThumbnail.GetUncompressedImageData();

    if (ImageData.Num() > 0) {
      TArray<FColor> ColorData;
      ColorData.Reserve(Width * Height);

      // Fixed: Ensure we don't read out of bounds if ImageData length isn't a multiple of 4
      for (int32 i = 0; i + 3 < ImageData.Num(); i += 4) {
        FColor Color;
        Color.B = ImageData[i + 0];
        Color.G = ImageData[i + 1];
        Color.R = ImageData[i + 2];
        Color.A = ImageData[i + 3];
        ColorData.Add(Color);
      }

      // A PNG, as promised: from 5.1 ThumbnailCompressImageArray writes the JPEG a package stores, so the .png held JPEG.
      TArray64<uint8> CompressedData;
      FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(ColorData.GetData(), ColorData.Num()), CompressedData);
      bSuccess = McpWriteProjectFile(AbsolutePath, CompressedData, WriteError);
    }
  }

  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetBoolField(TEXT("success"), bSuccess);
  Result->SetStringField(TEXT("assetPath"), SafeAssetPath);
  Result->SetNumberField(TEXT("width"), Width);
  Result->SetNumberField(TEXT("height"), Height);
  Result->SetBoolField(TEXT("thumbnailCached"), bCached);
  if (!bCached) {
    McpHandlerUtils::MarkNoAssetsChanged(Result);
  }

  if (!OutputPath.IsEmpty()) {
    Result->SetStringField(TEXT("outputPath"), OutputPath);
  }

  SendAutomationResponse(
      RequestingSocket, RequestId, bSuccess,
      !bSuccess ? (WriteError.IsEmpty() ? FString(TEXT("Thumbnail generation failed")) : WriteError)
      : bCached ? FString(TEXT("Thumbnail stored in the asset, which is left unsaved"))
      : bEngineContent ? FString(TEXT("Thumbnail rendered; engine content keeps its own thumbnail"))
                : FString(TEXT("Thumbnail written; the asset keeps its own")),
      Result, bSuccess ? FString() : TEXT("THUMBNAIL_GENERATION_FAILED"));

  return true;
}

