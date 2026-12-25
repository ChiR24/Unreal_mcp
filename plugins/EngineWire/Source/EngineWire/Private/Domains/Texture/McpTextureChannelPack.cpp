#include "Domains/Texture/McpTextureShared.h"

namespace McpTextureHandlers
{
TSharedPtr<FJsonObject> HandleChannelPack(const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    const TCHAR* const Fields[] = { TEXT("redTexture"), TEXT("greenTexture"), TEXT("blueTexture"), TEXT("alphaTexture") };
    const int32 Offsets[] = { 2, 1, 0, 3 };
    UTexture2D* Sources[4] = {};
    int32 Width = 0;
    int32 Height = 0;
    FString Error;
    FString SourcePath;
    for (int32 i = 0; i < 4; ++i)
    {
        const FString Raw = GetJsonStringField(Params, Fields[i]);
        if (Raw.IsEmpty()) continue;
        Sources[i] = LoadSourceTexture(Raw, Fields[i], SourcePath, Error);
        if (!Sources[i])
        {
            TEXTURE_ERROR_RESPONSE(Error);
        }
        if (Width == 0)
        {
            Width = Sources[i]->Source.GetSizeX();
            Height = Sources[i]->Source.GetSizeY();
        }
        // Read by pixel index, another size was read row-shifted, or cut short into zeros.
        else if (Sources[i]->Source.GetSizeX() != Width || Sources[i]->Source.GetSizeY() != Height)
        {
            TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("%s is %dx%d; every source must match the first one's %dx%d size"), Fields[i],
                static_cast<int32>(Sources[i]->Source.GetSizeX()), static_cast<int32>(Sources[i]->Source.GetSizeY()), Width, Height));
        }
    }
    if (Width == 0)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("At least one source texture (redTexture, greenTexture, blueTexture, or alphaTexture) is required"));
    }

    FString Path;
    FString Name;
    if (!ResolveOutputTarget(Params, TEXT("/Game/Textures"), TEXT("ChannelPacked"), Path, Name, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }
    TArray<uint8> Pixels[4];
    for (int32 I = 0; I < 4; ++I) {
        if (!Sources[I]) continue;
        if (!CanWriteDerived(Path, Name, Sources[I])) { TEXTURE_ERROR_RESPONSE(TEXT("Output aliases a channel source")); }
        Pixels[I] = ReadSourceBGRA(Sources[I]);
        if (Pixels[I].Num() != int64(Width) * Height * 4) { TEXTURE_ERROR_RESPONSE(TEXT("Cannot read channel source")); }
    }
    TArray<uint8> Derived;
    Derived.SetNumUninitialized(Width * Height * 4);
    uint8* OutData = Derived.GetData();
    for (int32 i = 0; i < 4; ++i)
    {
        const TArray<uint8>& Src = Pixels[i];
        const int32 SrcPixels = Src.Num() / 4;
        const int32 SrcOffset = Sources[i] && Sources[i]->Source.GetFormat() == TSF_G8 ? 0 : Offsets[i];
        for (int32 Pixel = 0; Pixel < Width * Height; ++Pixel)
        {
            OutData[Pixel * 4 + Offsets[i]] = Pixel < SrcPixels ? Src[Pixel * 4 + SrcOffset] : (i == 3 ? 255 : 0);
        }
    }

    UTexture2D* OutputTexture = CreateEmptyTexture(Path, Name, Width, Height, false, Derived.GetData());
    if (!OutputTexture) { TEXTURE_ERROR_RESPONSE(TEXT("Cannot create output; choose a clean, single-image target")); }
    OutputTexture->SRGB = false;
    OutputTexture->CompressionSettings = TC_Masks;
    const bool bSaved = SaveTextureAsset(OutputTexture);
    Response->SetBoolField(TEXT("saved"), bSaved);
    if (!bSaved) { TEXTURE_ERROR_RESPONSE(TEXT("Texture changed in memory but could not be saved")); }
    Response->SetBoolField(TEXT("success"), true);
    Response->SetStringField(TEXT("message"), TEXT("Channels packed into single texture"));
    Response->SetStringField(TEXT("assetPath"), Path / Name);
    return Response;
}
}
