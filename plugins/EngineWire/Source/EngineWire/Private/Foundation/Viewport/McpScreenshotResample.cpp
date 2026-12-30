#include "Foundation/Viewport/McpScreenshotResample.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"

#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"

#include "AssetCompilingManager.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#if __has_include("IAssetCompilingManager.h") // the per-type manager, declared in a header of its own in later engines
#include "IAssetCompilingManager.h"
#endif
#include "ShaderCompiler.h"

namespace {
bool IsAllDigitsForMcp(const FString &Value) {
  if (Value.IsEmpty()) {
    return false;
  }
  for (const TCHAR Character : Value) {
    if (!FChar::IsDigit(Character)) {
      return false;
    }
  }
  return true;
}
}  // namespace

bool McpScreenshotReturnsImage(const TSharedPtr<FJsonObject> &Payload) {
  bool bReturnBase64 = true;
  if (Payload.IsValid()) {
    Payload->TryGetBoolField(TEXT("returnBase64"), bReturnBase64);
  }
  return bReturnBase64;
}

bool McpScreenshotGoesNowhere(const TSharedPtr<FJsonObject> &Payload) {
  bool bKeepFile = true;
  if (Payload.IsValid()) {
    Payload->TryGetBoolField(TEXT("keepFile"), bKeepFile);
  }
  return !bKeepFile && !McpScreenshotReturnsImage(Payload);
}

bool ResolveScreenshotResolutionForMcp(const TSharedPtr<FJsonObject> &Payload,
                                       FIntPoint SourceSize, FIntPoint &OutSize,
                                       FString &OutError) {
  OutSize = SourceSize;
  if (!Payload.IsValid()) {
    return true;
  }

  FString Resolution;
  Payload->TryGetStringField(TEXT("resolution"), Resolution);
  Resolution = Resolution.TrimStartAndEnd().ToLower();

  // The schema also declares numeric width/height. Previously only the "WxH"
  // string form was read, so a caller passing width/height got a silent
  // no-op at native viewport size thinking the resize had been honoured.
  if (Resolution.IsEmpty()) {
    double WidthNumber = 0.0;
    double HeightNumber = 0.0;
    const bool bHasWidth = Payload->TryGetNumberField(TEXT("width"), WidthNumber);
    const bool bHasHeight = Payload->TryGetNumberField(TEXT("height"), HeightNumber);
    if (bHasWidth || bHasHeight) {
      if (!bHasWidth || !bHasHeight) {
        OutError = TEXT("width and height must be supplied together (or use resolution \"WxH\").");
        return false;
      }
      Resolution = FString::Printf(TEXT("%dx%d"),
                                   FMath::Max(1, static_cast<int32>(WidthNumber)),
                                   FMath::Max(1, static_cast<int32>(HeightNumber)));
    }
  }

  if (Resolution.IsEmpty() && McpScreenshotReturnsImage(Payload)) {
    Resolution = McpInlineScreenshotBox;
  }
  return FitInsideResolutionForMcp(Resolution, SourceSize, OutSize, OutError);
}

bool FitInsideResolutionForMcp(const FString &InResolution, FIntPoint SourceSize,
                               FIntPoint &OutSize, FString &OutError) {
  OutSize = SourceSize;
  const FString Resolution = InResolution.TrimStartAndEnd().ToLower();
  if (Resolution.IsEmpty()) {
    return true;
  }

  FString WidthPart;
  FString HeightPart;
  if (!Resolution.Split(TEXT("x"), &WidthPart, &HeightPart) ||
      !IsAllDigitsForMcp(WidthPart) || !IsAllDigitsForMcp(HeightPart)) {
    OutError = FString::Printf(
        TEXT("Invalid resolution \"%s\". Use WxH, for example 1280x720."),
        *Resolution);
    return false;
  }

  const int32 RequestedWidth = FCString::Atoi(*WidthPart);
  const int32 RequestedHeight = FCString::Atoi(*HeightPart);
  if (RequestedWidth <= 0 || RequestedHeight <= 0 || SourceSize.X <= 0 ||
      SourceSize.Y <= 0) {
    OutError = FString::Printf(
        TEXT("Invalid resolution \"%s\". Width and height must be positive."),
        *Resolution);
    return false;
  }

  const double Scale =
      FMath::Min(static_cast<double>(RequestedWidth) / SourceSize.X,
                 static_cast<double>(RequestedHeight) / SourceSize.Y);
  if (Scale >= 1.0) {
    // Asking for a box at least as big as the frame we already have means
    // "don't shrink it"; resampling upwards would invent detail.
    return true;
  }

  OutSize.X = FMath::Max(1, FMath::FloorToInt32(SourceSize.X * Scale));
  OutSize.Y = FMath::Max(1, FMath::FloorToInt32(SourceSize.Y * Scale));
  return true;
}

void ResampleBitmapForMcp(const TArray<FColor> &SrcBitmap, FIntPoint SrcSize,
                          TArray<FColor> &OutBitmap, FIntPoint DstSize,
                          bool bKeepAlpha) {
  OutBitmap.SetNumUninitialized(DstSize.X * DstSize.Y);

  // Area average rather than a nearest-neighbour pick: at the 3x-plus factors a
  // 4K viewport needs to fit the base64 budget, dropping pixels aliases thin
  // geometry -- track kerbs, wires, text -- into noise.
  for (int32 DstY = 0; DstY < DstSize.Y; ++DstY) {
    // In 64 bits: a destination index times a source side outgrows 32 bits once a side passes about 46000.
    const int32 SrcY0 = int32((int64(DstY) * SrcSize.Y) / DstSize.Y);
    const int32 SrcY1 = FMath::Min(
        SrcSize.Y, FMath::Max(SrcY0 + 1, int32((int64(DstY + 1) * SrcSize.Y) / DstSize.Y)));
    for (int32 DstX = 0; DstX < DstSize.X; ++DstX) {
      const int32 SrcX0 = int32((int64(DstX) * SrcSize.X) / DstSize.X);
      const int32 SrcX1 = FMath::Min(
          SrcSize.X, FMath::Max(SrcX0 + 1, int32((int64(DstX + 1) * SrcSize.X) / DstSize.X)));

      uint32 SumR = 0;
      uint32 SumG = 0;
      uint32 SumB = 0;
      uint32 Count = 0;
      // Alpha-weighted sums: 255 * 255 per pixel over up to 4096 x 4096 of them outgrows 32 bits.
      uint64 SumA = 0;
      uint64 WeightedR = 0;
      uint64 WeightedG = 0;
      uint64 WeightedB = 0;
      for (int32 SrcY = SrcY0; SrcY < SrcY1; ++SrcY) {
        for (int32 SrcX = SrcX0; SrcX < SrcX1; ++SrcX) {
          const FColor &Pixel = SrcBitmap[SrcY * SrcSize.X + SrcX];
          SumR += Pixel.R;
          SumG += Pixel.G;
          SumB += Pixel.B;
          SumA += Pixel.A;
          WeightedR += uint64(Pixel.R) * Pixel.A;
          WeightedG += uint64(Pixel.G) * Pixel.A;
          WeightedB += uint64(Pixel.B) * Pixel.A;
          ++Count;
        }
      }

      FColor &Out = OutBitmap[DstY * DstSize.X + DstX];
      if (Count == 0) {
        Out = FColor(0, 0, 0, bKeepAlpha ? 0 : 255);
      } else if (!bKeepAlpha) {
        Out = FColor(static_cast<uint8>(SumR / Count),
                     static_cast<uint8>(SumG / Count),
                     static_cast<uint8>(SumB / Count), 255);
      } else if (SumA == 0) {
        Out = FColor(0, 0, 0, 0);
      } else {
        Out = FColor(static_cast<uint8>(WeightedR / SumA),
                     static_cast<uint8>(WeightedG / SumA),
                     static_cast<uint8>(WeightedB / SumA),
                     static_cast<uint8>((SumA + Count / 2) / Count));
      }
    }
  }
}

bool ResolveScreenshotDirectoryForMcp(const TSharedPtr<FJsonObject> &Payload,
                                      const FString &DefaultDir, FString &OutDir,
                                      FString &OutError) {
  FString Raw;
  if (Payload.IsValid()) {
    Payload->TryGetStringField(TEXT("path"), Raw);
  }
  Raw.TrimStartAndEndInline();
  if (Raw.IsEmpty()) {
    OutDir = DefaultDir;
    return true;
  }
  // The shared project-file resolver: containment, traversal and reserved
  // device names are checked in one place for every file the plugin writes.
  return McpResolveProjectFilePath(Raw, OutDir, OutError);
}

int32 McpShaderJobsRemaining() {
  return GShaderCompilingManager ? GShaderCompilingManager->GetNumRemainingJobs() : 0;
}

// Meshes, textures and the other assets still building. The shader compiler registers itself beside their compilers and
// counts its jobs there, so the manager's own total read as many meshes building as shaders while only shaders were.
static int32 McpAssetBuildsRemaining() {
  int32 Builds = 0;
  for (const IAssetCompilingManager *Manager : FAssetCompilingManager::Get().GetRegisteredManagers()) {
    if (Manager && Manager->GetAssetTypeName() != FShaderCompilingManager::GetStaticAssetTypeName()) {
      Builds += Manager->GetNumRemainingAssets();
    }
  }
  return Builds;
}

void McpAddShaderCompileState(const TSharedPtr<FJsonObject> &Resp,
                              const TSharedPtr<FJsonObject> &Payload) {
  if (!Resp.IsValid()) {
    return;
  }
  const int32 Jobs = McpShaderJobsRemaining();
  Resp->SetNumberField(TEXT("shadersCompiling"), Jobs);
  const TSharedPtr<FJsonObject> *Waited = nullptr;
  if (Payload.IsValid() && Payload->TryGetObjectField(TEXT("shaderWait"), Waited) && Waited) {
    Resp->SetObjectField(TEXT("shaderWait"), *Waited);
  }
  const bool bPicture = Payload.IsValid(); // a question about the editor gets the numbers alone
  if (Jobs > 0 && bPicture) {
    // Added to whatever warnings the capture already carries (the game view's scene-only note).
    McpHandlerUtils::AppendWarning(Resp, FString::Printf(
        TEXT("%d shader job(s) were still compiling: until they finish, surfaces they cover draw with the engine's ")
        TEXT("default material (black or grey), so a picture taken now may not show the final look. A capture takes ")
        TEXT("waitForShaders true; otherwise wait until shadersCompiling reads 0."),
        Jobs));
  }
  // Meshes and textures still building draw missing, coarse or as a stand-in, and the shader count alone said nothing:
  // a level just loaded showed a ship's stacked containers as twisted tubes under shadersCompiling 0.
  const int32 Assets = McpAssetBuildsRemaining();
  if (Assets > 0) {
    Resp->SetNumberField(TEXT("assetsBuilding"), Assets);
  }
  if (Assets > 0 && bPicture) {
    McpHandlerUtils::AppendWarning(Resp, FString::Printf(
        TEXT("%d asset build(s) (meshes, textures) were still running: a mesh still building draws missing or coarse ")
        TEXT("and a texture as a stand-in, so a picture taken now may not show the final look. A capture takes ")
        TEXT("waitForShaders true, which waits for these too; otherwise wait until assetsBuilding is gone."),
        Assets));
  }
}

void McpWarnFrameStillBuilding(const TSharedPtr<FJsonObject> &Resp) {
  const int32 Shaders = McpShaderJobsRemaining();
  const int32 Assets = McpAssetBuildsRemaining();
  if (!Resp.IsValid() || Shaders + Assets == 0) {
    return;
  }
  McpHandlerUtils::AppendWarning(Resp, FString::Printf(
      TEXT("%d shader job(s) and %d asset build(s) (meshes, textures) were still running: until they finish a ")
      TEXT("material draws as the engine's stand-in and a mesh still building may be missing or coarse, so this frame ")
      TEXT("is not the final one; call again when they finish."),
      Shaders, Assets));
}

// Jobs done compiling still have to be applied to their shader maps on a later tick: until then the material
// draws as before, so a wait that ended on the job count alone resumed a frame too early. Textures and meshes still
// building (a level just loaded, an asset just changed) draw as the default checker or not at all, so they are waited
// for too: a shot taken while only they built showed every surface as the engine's grid.
static bool McpShadersCompiling() {
  return (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) ||
         FAssetCompilingManager::Get().GetNumRemainingAssets() > 0;
}

bool McpDeferForShaderCompile(const TSharedPtr<FJsonObject> &Payload,
                              TFunction<void(const TSharedPtr<FJsonObject> &)> Resume) {
  bool bWait = false;
  if (!Payload.IsValid() || !Payload->TryGetBoolField(TEXT("waitForShaders"), bWait) || !bWait ||
      Payload->HasField(TEXT("shaderWait")) || !McpShadersCompiling()) {
    return false;
  }
  const double Start = FPlatformTime::Seconds();
  FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda([Payload, Resume, Start](float) -> bool {
        const bool bCompiling = McpShadersCompiling();
        const double Waited = FPlatformTime::Seconds() - Start;
        if (bCompiling && Waited < McpShaderWaitMaxSeconds) {
          return true;
        }
        TSharedPtr<FJsonObject> Wait = MakeShared<FJsonObject>();
        Wait->SetNumberField(TEXT("waitedSeconds"), McpRoundTo(Waited, 10.0));
        Wait->SetNumberField(TEXT("jobsLeft"), McpShaderJobsRemaining());
        Wait->SetNumberField(TEXT("assetsLeft"), McpAssetBuildsRemaining());
        Wait->SetBoolField(TEXT("timedOut"), bCompiling);
        Payload->SetObjectField(TEXT("shaderWait"), Wait);
        Resume(Payload);
        return false;
      }),
      0.25f);
  return true;
}
