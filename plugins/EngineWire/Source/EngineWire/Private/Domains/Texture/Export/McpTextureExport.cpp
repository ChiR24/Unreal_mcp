#include "Domains/Texture/McpTextureShared.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"

#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if MCP_HAS_IMAGE_UTILS_FIMAGE
#include "ImageCore.h"
#endif

namespace McpTextureHandlers
{
namespace
{
// The file formats an exported image can be written as, by the extension of outputFile.
bool IsExportExtension(const FString& Ext)
{
#if MCP_HAS_IMAGE_UTILS_FIMAGE
    return Ext == TEXT("png") || Ext == TEXT("jpg") || Ext == TEXT("jpeg") || Ext == TEXT("bmp") || Ext == TEXT("exr");
#else
    return Ext == TEXT("png");
#endif
}

// Pixels of a texture asset or render target written to Absolute; OutWidth/OutHeight are the image written.
bool WriteTextureImage(UTexture* Texture, const FString& Absolute, int32 Quality, int32& OutWidth, int32& OutHeight,
                       FString& OutError)
{
#if MCP_HAS_IMAGE_UTILS_FIMAGE
    FImage Image;
    bool bRead = false;
    if (UTextureRenderTarget2D* RenderTarget = Cast<UTextureRenderTarget2D>(Texture))
    {
        bRead = FImageUtils::GetRenderTargetImage(RenderTarget, Image);
    }
    else if (UTexture2D* Texture2D = Cast<UTexture2D>(Texture))
    {
        // The source art the texture was imported or generated from, not its compressed platform data.
        bRead = FImageUtils::GetTexture2DSourceImage(Texture2D, Image);
    }
    if (!bRead || Image.SizeX <= 0 || Image.SizeY <= 0)
    {
        OutError = TEXT("The texture's pixels could not be read (a texture needs source data; a render target needs a resource).");
        return false;
    }
    OutWidth = Image.SizeX;
    OutHeight = Image.SizeY;
    if (!FImageUtils::SaveImageByExtension(*Absolute, Image, Quality))
    {
        OutError = FString::Printf(TEXT("Writing '%s' failed."), *Absolute);
        return false;
    }
    return true;
#else
    UTexture2D* Texture2D = Cast<UTexture2D>(Texture);
    const TArray<uint8> Bgra = Texture2D ? ReadSourceBGRA(Texture2D) : TArray<uint8>();
    if (Bgra.Num() == 0)
    {
        OutError = TEXT("This engine exports 8-bit BGRA or G8 texture sources only.");
        return false;
    }
    OutWidth = Texture2D->Source.GetSizeX();
    OutHeight = Texture2D->Source.GetSizeY();
    TArray<FColor> Colors;
    Colors.SetNumUninitialized(OutWidth * OutHeight);
    FMemory::Memcpy(Colors.GetData(), Bgra.GetData(), FMath::Min<int64>(Bgra.Num(), Colors.Num() * 4));
    TArray<uint8> Png;
    FImageUtils::CompressImageArray(OutWidth, OutHeight, Colors, Png);
    if (Png.Num() == 0 || !FFileHelper::SaveArrayToFile(Png, *Absolute))
    {
        OutError = FString::Printf(TEXT("Writing '%s' failed."), *Absolute);
        return false;
    }
    return true;
#endif
}
}

// manage_texture export_texture: a texture asset (its source art) or a render target (its current pixels) written to an
// image file inside the project, so a texture the project made can be used outside the engine (a card, a store page).
TSharedPtr<FJsonObject> HandleExportTexture(const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    const FString RawPath = GetJsonStringField(Params, TEXT("assetPath"), TEXT(""));
    const FString AssetPath = SanitizeProjectRelativePath(RawPath);
    if (AssetPath.IsEmpty())
    {
        TEXTURE_ERROR_RESPONSE(McpPathRefusalMessage(TEXT("assetPath"), RawPath));
    }
    UTexture* Texture = LoadObject<UTexture>(nullptr, *NormalizeTexturePath(AssetPath));
    if (!Texture || !(Texture->IsA<UTexture2D>() || Texture->IsA<UTextureRenderTarget2D>()))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("assetPath: no 2D texture or render target at '%s'"), *RawPath));
    }

    FString OutputFile = GetJsonStringField(Params, TEXT("outputFile"), TEXT(""));
    if (OutputFile.IsEmpty())
    {
        OutputFile = FString::Printf(TEXT("Saved/TextureExports/%s.png"), *Texture->GetName());
    }
    const FString Ext = FPaths::GetExtension(OutputFile).ToLower();
    if (!IsExportExtension(Ext))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(
            TEXT("outputFile '%s': the extension names the format, one of png, jpg, jpeg, bmp, exr (png only before 5.1)."),
            *OutputFile));
    }
    FString Absolute;
    FString SafePath;
    FString PathError;
    // An absolute outputFile is taken only inside the project, as the record says: the project-relative reading
    // stripped its leading slash and wrote /etc/x.png to <project>/etc/x.png, answering success for a file never asked.
    const bool bResolved = FPaths::IsRelative(OutputFile) ? McpResolveProjectFilePath(OutputFile, Absolute, SafePath, PathError)
                                                          : McpResolveProjectFilePath(OutputFile, Absolute, PathError);
    if (!bResolved)
    {
        TEXTURE_ERROR_RESPONSE(PathError);
    }
    FPaths::RemoveDuplicateSlashes(Absolute);
    // A file already there (an earlier export, a hand-edited image) was replaced with no word: only with overwrite:true.
    const bool bReplaced = IFileManager::Get().FileExists(*Absolute);
    if (bReplaced && !GetJsonBoolField(Params, TEXT("overwrite"), false))
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("FILE_EXISTS"));
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("%s already exists. Send overwrite:true to replace it, or another outputFile. Nothing was written."), *Absolute));
    }
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Absolute), true);

    const int32 Quality = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Params, TEXT("quality"), 0)), 0, 100);
    int32 Width = 0;
    int32 Height = 0;
    FString Error;
    if (!WriteTextureImage(Texture, Absolute, Quality, Width, Height, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }

    Response->SetBoolField(TEXT("success"), true);
    Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Texture '%s' exported to %s"), *Texture->GetName(), *Absolute));
    Response->SetStringField(TEXT("assetPath"), Texture->GetPathName());
    Response->SetStringField(TEXT("filePath"), Absolute);
    Response->SetBoolField(TEXT("replaced"), bReplaced);
    Response->SetNumberField(TEXT("width"), Width);
    Response->SetNumberField(TEXT("height"), Height);
    Response->SetNumberField(TEXT("fileSize"), static_cast<double>(IFileManager::Get().FileSize(*Absolute)));
    return Response;
}
}
