#include "Domains/Sequence/Media/McpSeqMedia.h"
#include "Domains/Sequence/McpSeqPathSecurity.h"

#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpOptionalModule.h"
#include "FileMediaSource.h"
#include "HAL/FileManager.h"
#include "MediaSource.h"
#include "EngineWireSubsystem.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

namespace McpSequenceMedia {
namespace {

struct FMediaSourceConfig {
  FString SourceType;
  FString FilePath;
  FString StreamUrl;
  bool bPrecacheFile = false;
  UObject *DefaultSource = nullptr;
  TArray<TPair<FString, UObject *>> PlatformSources;
};

// A folder of numbered frames (exr, png, jpg, bmp), played by the ImgMedia plugin on every platform, so a picture
// plays where no video decoder exists (the Linux engine's libav has no codecs). filePath names the folder or a frame.
bool ResolveImageSequence(const TSharedPtr<FJsonObject> &Payload, FMediaSourceConfig &OutConfig,
                          FString &OutClassName, FString &OutCode, FString &OutError) {
  OutClassName = TEXT("ImgMediaSource");
  const FString Given = GetStringAny(Payload, {TEXT("filePath"), TEXT("mediaPath")});
  if (Given.IsEmpty()) {
    OutCode = TEXT("INVALID_ARGUMENT");
    OutError = TEXT("filePath (the frames' folder or one frame) is required for an image_sequence source");
    return false;
  }
  if (!McpSequencePathSecurity::ValidateLocalPath(Given, McpSequencePathSecurity::ELocalPathUse::MediaInput,
                                                  OutConfig.FilePath, OutError)) {
    OutCode = TEXT("MEDIA_PATH_NOT_ALLOWED");
    return false;
  }
  if (!IFileManager::Get().DirectoryExists(*OutConfig.FilePath))
    OutConfig.FilePath = FPaths::GetPath(OutConfig.FilePath);
  TArray<FString> Frames;
  for (const TCHAR *Extension : {TEXT("*.exr"), TEXT("*.png"), TEXT("*.jpg"), TEXT("*.jpeg"), TEXT("*.bmp")})
    IFileManager::Get().FindFiles(Frames, *(OutConfig.FilePath / Extension), true, false);
  if (Frames.Num() == 0) {
    OutCode = TEXT("MEDIA_FILE_NOT_FOUND");
    OutError = FString::Printf(TEXT("No exr, png, jpg or bmp frames in %s"), *OutConfig.FilePath);
    return false;
  }
  return true;
}

// The ImgMedia plugin's source class, or null with the reason when the plugin is off.
UClass *ResolveImgMediaSourceClass(FString &OutError) {
  UClass *Class = McpLoadOptionalModule(TEXT("ImgMedia")) ? LoadObject<UClass>(nullptr, TEXT("/Script/ImgMedia.ImgMediaSource")) : nullptr;
  if (!Class)
    OutError = TEXT("An image_sequence source needs the ImgMedia plugin (system_control enable_plugin ImgMedia).");
  return Class;
}

// ImgMediaSource::SetSequencePath through reflection: the plugin is optional, so its header is not on the include path.
bool SetImageSequencePath(UObject *Source, const FString &Folder, FString &OutError) {
  UFunction *Setter = Source ? Source->FindFunction(TEXT("SetSequencePath")) : nullptr;
  if (!Setter) {
    OutError = TEXT("ImgMediaSource has no SetSequencePath on this engine");
    return false;
  }
  struct { FString Path; } Params{Folder};
  Source->ProcessEvent(Setter, &Params);
  return true;
}

bool ResolveSourceConfig(const TSharedPtr<FJsonObject> &Payload,
                         FMediaSourceConfig &OutConfig, FString &OutClassName,
                         FString &OutCode, FString &OutError) {
  OutConfig.SourceType =
      GetStringAny(Payload, {TEXT("sourceType")}, TEXT("file"))
          .ToLower();
  if (OutConfig.SourceType == TEXT("file")) {
    OutClassName = TEXT("FileMediaSource");
    const FString FilePath =
        GetStringAny(Payload, {TEXT("filePath"), TEXT("mediaPath")});
    if (FilePath.IsEmpty()) {
      OutCode = TEXT("INVALID_ARGUMENT");
      OutError = TEXT("filePath is required for a file media source");
      return false;
    }
    if (!McpSequencePathSecurity::ValidateLocalPath(
            FilePath, McpSequencePathSecurity::ELocalPathUse::MediaInput,
            OutConfig.FilePath, OutError)) {
      OutCode = TEXT("MEDIA_PATH_NOT_ALLOWED");
      return false;
    }
    if (!IFileManager::Get().FileExists(*OutConfig.FilePath)) {
      OutCode = TEXT("MEDIA_FILE_NOT_FOUND");
      OutError = TEXT("The media file does not exist");
      return false;
    }
    OutConfig.bPrecacheFile =
        GetBoolAny(Payload, {TEXT("precacheFile")});
    return true;
  }
  if (OutConfig.SourceType == TEXT("stream")) {
    OutClassName = TEXT("StreamMediaSource");
    const FString Url = GetStringAny(Payload, {TEXT("streamUrl"), TEXT("url")});
    McpSequencePathSecurity::ERemoteMediaUrlError UrlErrorType;
    if (!McpSequencePathSecurity::ValidateRemoteMediaUrl(
            Url, OutConfig.StreamUrl, UrlErrorType, OutError)) {
      OutCode =
          UrlErrorType ==
                  McpSequencePathSecurity::ERemoteMediaUrlError::NotAllowed
              ? TEXT("MEDIA_URL_NOT_ALLOWED")
              : TEXT("INVALID_ARGUMENT");
      return false;
    }
    return true;
  }
  if (OutConfig.SourceType == TEXT("image_sequence"))
    return ResolveImageSequence(Payload, OutConfig, OutClassName, OutCode, OutError);
  if (OutConfig.SourceType != TEXT("platform")) {
    OutCode = TEXT("INVALID_ARGUMENT");
    OutError = TEXT("sourceType must be file, image_sequence, stream, or platform");
    return false;
  }
  OutClassName = TEXT("PlatformMediaSource");
  UClass *MediaSourceClass = ResolveMediaClass(TEXT("MediaSource"), OutError);
  const FString DefaultSourcePath =
      GetStringAny(Payload, {TEXT("defaultSourcePath")});
  FString ResolvedPath;
  OutConfig.DefaultSource =
      MediaSourceClass && !DefaultSourcePath.IsEmpty()
          ? LoadMediaObject(DefaultSourcePath, MediaSourceClass, ResolvedPath,
                            OutError)
          : nullptr;
  if (!OutConfig.DefaultSource) {
    OutCode = TEXT("MEDIA_SOURCE_NOT_FOUND");
    if (OutError.IsEmpty())
      OutError = TEXT("defaultSourcePath is required for a platform source");
    return false;
  }
  if (!ValidateMediaSourcePolicy(OutConfig.DefaultSource, OutCode, OutError))
    return false;
  const TSharedPtr<FJsonObject> *Sources = nullptr;
  if (!Payload->TryGetObjectField(TEXT("platformSources"), Sources) || !Sources ||
      !Sources->IsValid())
    return true;
  for (const auto& Entry : (*Sources)->Values) {
    if (!Entry.Value.IsValid() || Entry.Value->Type != EJson::String) {
      OutCode = TEXT("INVALID_PLATFORM_SOURCE");
      OutError = TEXT("Every platformSources value must be an asset path");
      return false;
    }
    UObject *Source = LoadMediaObject(Entry.Value->AsString(), MediaSourceClass,
                                      ResolvedPath, OutError);
    if (!Source) {
      OutCode = TEXT("INVALID_PLATFORM_SOURCE");
      return false;
    }
    if (!ValidateMediaSourcePolicy(Source, OutCode, OutError))
      return false;
    OutConfig.PlatformSources.Emplace(FString(*Entry.Key), Source);
  }
  return true;
}

bool ApplySourceConfig(UObject *Source, const FMediaSourceConfig &Config,
                       FString &OutError) {
  if (Config.SourceType == TEXT("file")) {
    if (!McpSequencePathSecurity::RevalidateResolvedLocalPath(
            Config.FilePath,
            McpSequencePathSecurity::ELocalPathUse::MediaInput, OutError))
      return false;
    UFileMediaSource *File = Cast<UFileMediaSource>(Source);
    if (!File)
      return false;
    File->SetFilePath(Config.FilePath);
    return SetBoolProperty(Source, TEXT("PrecacheFile"), Config.bPrecacheFile);
  }
  if (Config.SourceType == TEXT("stream"))
    return SetStringProperty(Source, TEXT("StreamUrl"), Config.StreamUrl);
  if (Config.SourceType == TEXT("image_sequence"))
    return McpSequencePathSecurity::RevalidateResolvedLocalPath(
               Config.FilePath, McpSequencePathSecurity::ELocalPathUse::MediaInput, OutError) &&
           SetImageSequencePath(Source, Config.FilePath, OutError);
  if (!SetObjectProperty(Source, TEXT("MediaSource"), Config.DefaultSource))
    return false;
  for (const TPair<FString, UObject *> &Entry : Config.PlatformSources)
    if (!SetStringObjectMapEntry(Source, TEXT("PlatformMediaSources"), Entry.Key,
                                 Entry.Value))
      return false;
  return true;
}

}

bool HandleCreateMediaSource(UEngineWireSubsystem *Subsystem,
                             const FString &RequestId,
                             const TSharedPtr<FJsonObject> &Payload,
                             TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FMediaSourceConfig Config;
  FString ClassName, Code, Error;
  if (!ResolveSourceConfig(Payload, Config, ClassName, Code, Error)) {
    SendMediaError(Subsystem, Socket, RequestId, Code, Error);
    return true;
  }
  UClass *AssetClass = Config.SourceType == TEXT("image_sequence") ? ResolveImgMediaSourceClass(Error)
                                                                   : ResolveMediaClass(ClassName, Error);
  FString PackageName, AssetName, ObjectPath;
  if (!AssetClass ||
      !ResolveMediaAssetIdentity(Payload, TEXT("/Game/Media/Sources"), FString(),
                                 PackageName, AssetName, ObjectPath, Error)) {
    SendMediaError(Subsystem, Socket, RequestId,
                   AssetClass ? TEXT("MEDIA_ASSET_CREATE_FAILED") : TEXT("INVALID_MEDIA_SOURCE"),
                   Error);
    return true;
  }
  FMediaAssetCreateResult Created;
  if (!CreateMediaAsset(AssetClass, PackageName, AssetName, Created, Error, Code)) {
    SendMediaError(Subsystem, Socket, RequestId, Code,
                   Error.IsEmpty() ? TEXT("Failed to create media source") : Error);
    return true;
  }
  const UMediaSource *CreatedSource = Cast<UMediaSource>(Created.Object);
  if (!ApplySourceConfig(Created.Object, Config, Error) ||
      !CreatedSource || !CreatedSource->Validate()) {
    DiscardCreatedMediaAsset(Created);
    SendMediaError(Subsystem, Socket, RequestId, TEXT("INVALID_MEDIA_SOURCE"),
                   Error.IsEmpty()
                       ? TEXT("The media source configuration did not validate")
                       : Error);
    return true;
  }
  Created.Object->Modify();
  Created.Object->MarkPackageDirty();
  Created.bSaved = SaveMediaAsset(Created.Object);
  TSharedPtr<FJsonObject> Result = BuildAssetResponse(Created, ClassName);
  Result->SetStringField(TEXT("sourceType"), Config.SourceType);
  Result->SetStringField(TEXT("url"), CreatedSource->GetUrl());
  if (!Created.bSaved) {
    DiscardCreatedMediaAsset(Created);
    SendMediaError(Subsystem, Socket, RequestId, TEXT("ASSET_SAVE_FAILED"),
                   TEXT("The media source could not be saved"), Result);
    return true;
  }
  // The contract requires mediaSourcePath.
  Result->SetStringField(TEXT("mediaSourcePath"), Created.ObjectPath);
  Subsystem->SendAutomationResponse(Socket, RequestId, true,
                                    TEXT("Media source asset created"), Result);
  return true;
}

}
