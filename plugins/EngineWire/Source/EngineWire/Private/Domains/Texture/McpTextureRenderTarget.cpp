#include "Domains/Texture/McpTextureShared.h"
#include "Foundation/Render/McpRenderTargetFormat.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpTextureHandlers
{
TSharedPtr<FJsonObject> HandleCreateRenderTarget(const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    FString Name = GetJsonStringField(Params, TEXT("name"), TEXT(""));
    // Canonical contract field is packagePath (asset.create_render_target); legacy
    // callers may still send path. packagePath wins when both appear.
    FString Path = NormalizeTexturePath(GetJsonStringField(Params, TEXT("packagePath"),
        GetJsonStringField(Params, TEXT("path"), TEXT("/Game/Textures"))));

    FString RenderTargetPath = GetJsonStringField(Params, TEXT("renderTargetPath"), TEXT(""));
    if (!RenderTargetPath.IsEmpty())
    {
        RenderTargetPath = NormalizeTexturePath(RenderTargetPath);
        int32 LastSlashIndex;
        if (RenderTargetPath.FindLastChar(TEXT('/'), LastSlashIndex))
        {
            Name = RenderTargetPath.RightChop(LastSlashIndex + 1);
            Path = RenderTargetPath.Left(LastSlashIndex);
        }
        else
        {
            Name = RenderTargetPath;
        }
    }

    double WidthValue = GetJsonNumberField(Params, TEXT("width"), 1024);
    double HeightValue = GetJsonNumberField(Params, TEXT("height"), 1024);
    FString FormatStr = GetJsonStringField(Params, TEXT("format"), TEXT("RGBA8"));
    bool bSave = GetJsonBoolField(Params, TEXT("save"), true);

    if (Name.IsEmpty())
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("INVALID_ARGUMENT")); // a refused argument, not a texture failure
        TEXTURE_ERROR_RESPONSE(TEXT("name is required"));
    }

    if (!FMath::IsFinite(WidthValue) || !FMath::IsFinite(HeightValue) ||
        WidthValue != FMath::FloorToDouble(WidthValue) || HeightValue != FMath::FloorToDouble(HeightValue))
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("INVALID_ARGUMENT"));
        TEXTURE_ERROR_RESPONSE(TEXT("width and height must be finite whole numbers"));
    }

    const int32 Width = static_cast<int32>(WidthValue);
    const int32 Height = static_cast<int32>(HeightValue);
    const int32 MaxRenderTargetDimension = 8192;
    const int32 MaxWidth = FMath::Min(MaxRenderTargetDimension, FMath::Max(1, GTextureRenderTarget2DMaxSizeX));
    const int32 MaxHeight = FMath::Min(MaxRenderTargetDimension, FMath::Max(1, GTextureRenderTarget2DMaxSizeY));
    if (Width < 1 || Height < 1 || Width > MaxWidth || Height > MaxHeight)
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("INVALID_ARGUMENT"));
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("width and height must be between 1 and %d x %d"), MaxWidth, MaxHeight));
    }

    const EPixelFormat Format = McpParseRenderTargetPixelFormat(FormatStr);
    if (Format == PF_Unknown)
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("INVALID_ARGUMENT"));
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("Unsupported render target format: %s"), *FormatStr));
    }

    if (!FTextureRenderTargetResource::IsSupportedFormat(Format))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("Unsupported render target pixel format: %s"), *FormatStr));
    }

    const int32 BytesPerPixel = GPixelFormats[Format].BlockBytes;
    const int64 PixelCount = static_cast<int64>(Width) * static_cast<int64>(Height);
    const int64 MaxAllocationBytes = 512ll * 1024ll * 1024ll;
    if (BytesPerPixel <= 0 || PixelCount > MaxAllocationBytes / static_cast<int64>(BytesPerPixel))
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Render target dimensions exceed the safe allocation limit"));
    }

    FString SanitizedPath = Path.Equals(TEXT("/Game")) ? Path : SanitizeProjectRelativePath(Path);
    if (SanitizedPath.IsEmpty())
    {
        TEXTURE_ERROR_RESPONSE(McpPathRefusalMessage(TEXT("path"), Path));
    }
    Path = SanitizedPath;
    if (!Path.Equals(TEXT("/Game")) && !Path.StartsWith(TEXT("/Game/")))
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Invalid path: render targets can only be created under /Game"));
    }

    const FString TrimmedName = Name.TrimStartAndEnd();
    FString SanitizedName = SanitizeAssetName(Name);
    if (SanitizedName.IsEmpty() || SanitizedName != TrimmedName)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Invalid name: must be a valid Unreal asset name without sanitization"));
    }
    Name = SanitizedName;

    FString FullPath = Path / Name;
    FText PackageValidationReason;
    if (!FPackageName::IsValidLongPackageName(FullPath, true, &PackageValidationReason))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("Invalid package path: %s"), *PackageValidationReason.ToString()));
    }
    FString FullObjectPath = FString::Printf(TEXT("%s.%s"), *FullPath, *Name);

    UTextureRenderTarget2D* ExistingRenderTarget = FindObject<UTextureRenderTarget2D>(nullptr, *FullObjectPath);
    const FAssetData ExistingAssetData = GetTextureAssetDataByObjectPath(FullObjectPath);
    if (!ExistingRenderTarget && ExistingAssetData.IsValid())
    {
        ExistingRenderTarget = Cast<UTextureRenderTarget2D>(ExistingAssetData.GetAsset());
    }
    if (ExistingRenderTarget)
    {
        Response->SetBoolField(TEXT("success"), true);
        // An existing one keeps its own size and format, which the reply gives: the request's are not applied.
        Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Render target already exists: %s"), *FullPath));
        Response->SetBoolField(TEXT("alreadyExists"), true);
        // Found, not changed: the receipt lists no change for it.
        McpHandlerUtils::MarkNoAssetsChanged(Response);
        McpHandlerUtils::AddVerification(Response, ExistingRenderTarget);
        Response->SetNumberField(TEXT("width"), ExistingRenderTarget->SizeX);
        Response->SetNumberField(TEXT("height"), ExistingRenderTarget->SizeY);
        return Response;
    }

    if (ExistingAssetData.IsValid())
    {
        Response->SetBoolField(TEXT("success"), false);
        Response->SetStringField(TEXT("error"), FString::Printf(TEXT("Asset with this name already exists: %s"), *FullPath));
        Response->SetStringField(TEXT("errorCode"), TEXT("ASSET_ALREADY_EXISTS"));
        return Response;
    }

    UPackage* Package = McpCreatePackageOrNull(FullPath);
    if (!Package)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Failed to create package"));
    }

    UObject* InMemoryCollision = FindObject<UObject>(Package, *Name);
    if (InMemoryCollision)
    {
        if (UTextureRenderTarget2D* InMemoryRenderTarget = Cast<UTextureRenderTarget2D>(InMemoryCollision))
        {
            Response->SetBoolField(TEXT("success"), true);
            Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Render target already exists: %s"), *FullPath));
            Response->SetBoolField(TEXT("alreadyExists"), true);
            McpHandlerUtils::MarkNoAssetsChanged(Response);
            McpHandlerUtils::AddVerification(Response, InMemoryRenderTarget);
            Response->SetNumberField(TEXT("width"), InMemoryRenderTarget->SizeX);
            Response->SetNumberField(TEXT("height"), InMemoryRenderTarget->SizeY);
            return Response;
        }

        Response->SetBoolField(TEXT("success"), false);
        Response->SetStringField(TEXT("error"), FString::Printf(TEXT("Asset with this name already exists: %s"), *FullPath));
        Response->SetStringField(TEXT("errorCode"), TEXT("ASSET_ALREADY_EXISTS"));
        return Response;
    }

    UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>(Package, UTextureRenderTarget2D::StaticClass(), FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
    if (!RenderTarget)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Failed to create render target"));
    }

    RenderTarget->InitCustomFormat(Width, Height, Format, false);
    RenderTarget->UpdateResourceImmediate(true);
    RenderTarget->MarkPackageDirty();

    FAssetRegistryModule::AssetCreated(RenderTarget);
    // saved is what happened, not what was asked: a failed save answered saved true.
    const bool bSaved = bSave && McpSafeAssetSave(RenderTarget);

    Response->SetBoolField(TEXT("success"), true);
    Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Render target '%s' created"), *Name));
    Response->SetBoolField(TEXT("saved"), bSaved);
    McpHandlerUtils::AddVerification(Response, RenderTarget);
    Response->SetNumberField(TEXT("width"), RenderTarget->SizeX);
    Response->SetNumberField(TEXT("height"), RenderTarget->SizeY);
    return Response;
}

// A render target's current pixels as a texture asset: what a scene capture drew (a portrait, an icon, a minimap) or a
// Blueprint painted becomes a texture that a material or a widget keeps after the editor closes, without a screenshot
// file and an import. The engine's own read converts any render target format to 8-bit display colors.
TSharedPtr<FJsonObject> HandleCreateTextureFromRenderTarget(const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    const FString RawTarget = GetJsonStringField(Params, TEXT("renderTargetPath"));
    if (RawTarget.TrimStartAndEnd().IsEmpty())
    {
        TEXTURE_ERROR_RESPONSE(TEXT("renderTargetPath is required: the Texture Render Target 2D to read (asset.create_render_target makes one)."));
    }
    const FString TargetPath = McpToObjectPath(NormalizeTexturePath(RawTarget));
    UTextureRenderTarget2D* Target = LoadObject<UTextureRenderTarget2D>(nullptr, *TargetPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Target)
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("ASSET_NOT_FOUND"));
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("renderTargetPath: no Texture Render Target 2D at '%s'."), *RawTarget));
    }
    const FString Alpha = GetJsonStringField(Params, TEXT("alpha"), TEXT("opaque")).ToLower();
    if (Alpha != TEXT("opaque") && Alpha != TEXT("keep") && Alpha != TEXT("invert"))
    {
        TEXTURE_ERROR_RESPONSE(TEXT("alpha must be opaque (default), keep or invert."));
    }
    FString Path;
    FString Name;
    FString Error;
    if (!ResolveOutputTarget(Params, FPackageName::GetLongPackagePath(Target->GetOutermost()->GetName()),
                             TEXT("T_") + Target->GetName(), Path, Name, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }
    // The default T_<target> beside the render target is a name the caller never chose: a texture already there (a
    // hand-made one, or an earlier capture kept on purpose) was refilled and saved with no word. It is replaced only when
    // the caller names it (outputPath, or path/name) or sends overwrite:true.
    const bool bNamed = Params->HasField(TEXT("outputPath")) || Params->HasField(TEXT("name"));
    const FString OutputPackage = Path / Name;
    if (!bNamed && !GetJsonBoolField(Params, TEXT("overwrite"), false) && FPackageName::DoesPackageExist(OutputPackage))
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("ASSET_ALREADY_EXISTS"));
        Response->SetStringField(TEXT("existingPath"), OutputPackage);
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("%s already exists. Send outputPath for another texture, or overwrite:true to replace it. Nothing was changed."), *OutputPackage));
    }
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(OutputPackage))
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("PATH_NOT_PERMITTED"));
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("%s is outside the folders this caller may write. Nothing was changed."), *OutputPackage));
    }

    // Anything drawn into the target (a capture just taken, a Blueprint draw) is on the render thread until flushed.
    FlushRenderingCommands();
    FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
    const int32 Width = Target->SizeX;
    const int32 Height = Target->SizeY;
    TArray<FColor> Colors;
    if (!Resource || !Resource->ReadPixels(Colors) || Colors.Num() != Width * Height || Colors.Num() == 0)
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("The render target '%s' (%dx%d) could not be read: it has no resource yet (nothing has drawn into it) or its format cannot be read back."),
                                               *Target->GetName(), Width, Height));
    }
    double AlphaSum = 0.0;
    for (FColor& Pixel : Colors)
    {
        if (Alpha == TEXT("opaque"))
        {
            Pixel.A = 255;
        }
        else if (Alpha == TEXT("invert"))
        {
            Pixel.A = 255 - Pixel.A;
        }
        AlphaSum += Pixel.A;
    }
    TArray<uint8> Bytes;
    Bytes.SetNumUninitialized(Colors.Num() * 4);
    FMemory::Memcpy(Bytes.GetData(), Colors.GetData(), Bytes.Num()); // FColor is laid out B, G, R, A
    Response = FinishGeneratedTexture(Response, Path, Name, Width, Height, Bytes, TEXT("Render target"));
    if (GetJsonBoolField(Response, TEXT("success"), false))
    {
        Response->SetStringField(TEXT("renderTargetPath"), Target->GetPathName());
        Response->SetStringField(TEXT("renderTargetFormat"), GetPixelFormatString(Target->GetFormat()));
        Response->SetNumberField(TEXT("width"), Width);
        Response->SetNumberField(TEXT("height"), Height);
        Response->SetNumberField(TEXT("meanAlpha"), AlphaSum / (255.0 * Colors.Num()));
    }
    return Response;
}
}
