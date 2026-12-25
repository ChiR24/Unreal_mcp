#include "Domains/Texture/McpTextureShared.h"

namespace McpTextureHandlers
{
TSharedPtr<FJsonObject> HandleCreateNormalFromHeight(const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    const float Strength = static_cast<float>(GetJsonNumberField(Params, TEXT("strength"), 1.0));
    FString SourcePath;
    FString Error;
    UTexture2D* HeightMap = LoadSourceTexture(GetJsonStringField(Params, TEXT("sourceTexture")), TEXT("sourceTexture"), SourcePath, Error);
    FString Path;
    FString Name;
    if (!HeightMap ||
        !ResolveOutputTarget(Params, FPaths::GetPath(SourcePath), FPaths::GetBaseFilename(SourcePath) + TEXT("_N"), Path, Name, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }

    const int32 Width = HeightMap->Source.GetSizeX();
    const int32 Height = HeightMap->Source.GetSizeY();
    if (!CanWriteDerived(Path, Name, HeightMap)) { TEXTURE_ERROR_RESPONSE(TEXT("Choose an output distinct from every source texture")); }
    const TArray<uint8> HeightPixels = ReadSourceBGRA(HeightMap);
    if (HeightPixels.IsEmpty())
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Failed to lock height map pixel data"));
    }

    TArray<uint8> Derived;
    Derived.SetNumUninitialized(Width * Height * 4);
    uint8* NormalData = Derived.GetData();
    TArray<float> HeightData;
    HeightData.SetNum(Width * Height);
    for (int32 Index = 0; Index < Width * Height; ++Index)
    {
        const uint8* Pixel = HeightPixels.GetData() + Index * 4;
        HeightData[Index] = (0.2126f * Pixel[2] + 0.7152f * Pixel[1] + 0.0722f * Pixel[0]) / 255.0f;
    }

    for (int32 Y = 0; Y < Height; ++Y)
    {
        for (int32 X = 0; X < Width; ++X)
        {
            auto SampleHeight = [&](int32 SX, int32 SY) -> float
            {
                return HeightData[((SY + Height) % Height) * Width + ((SX + Width) % Width)];
            };
            // Sobel gradient.
            const float DX = SampleHeight(X - 1, Y - 1) * -1.0f + SampleHeight(X - 1, Y) * -2.0f +
                             SampleHeight(X - 1, Y + 1) * -1.0f + SampleHeight(X + 1, Y - 1) +
                             SampleHeight(X + 1, Y) * 2.0f + SampleHeight(X + 1, Y + 1);
            const float DY = SampleHeight(X - 1, Y - 1) * -1.0f + SampleHeight(X, Y - 1) * -2.0f +
                             SampleHeight(X + 1, Y - 1) * -1.0f + SampleHeight(X - 1, Y + 1) +
                             SampleHeight(X, Y + 1) * 2.0f + SampleHeight(X + 1, Y + 1);
            FVector Normal(-DX * Strength, -DY * Strength, 1.0f);
            Normal.Normalize();
            const int32 PixelIndex = (Y * Width + X) * 4;
            NormalData[PixelIndex + 0] = static_cast<uint8>((Normal.Z * 0.5f + 0.5f) * 255.0f);
            NormalData[PixelIndex + 1] = static_cast<uint8>((Normal.Y * 0.5f + 0.5f) * 255.0f);
            NormalData[PixelIndex + 2] = static_cast<uint8>((Normal.X * 0.5f + 0.5f) * 255.0f);
            NormalData[PixelIndex + 3] = 255;
        }
    }

    UTexture2D* NormalMap = CreateEmptyTexture(Path, Name, Width, Height, false, Derived.GetData());
    if (!NormalMap) { TEXTURE_ERROR_RESPONSE(TEXT("Cannot create output; choose a clean, single-image target")); }
    NormalMap->SRGB = false;
    NormalMap->CompressionSettings = TC_Normalmap;
    const bool bSaved = SaveTextureAsset(NormalMap);
    Response->SetBoolField(TEXT("saved"), bSaved);
    if (!bSaved) { TEXTURE_ERROR_RESPONSE(TEXT("Texture changed in memory but could not be saved")); }
    Response->SetBoolField(TEXT("success"), true);
    Response->SetStringField(TEXT("message"), TEXT("Normal map created from height map"));
    McpHandlerUtils::AddVerification(Response, NormalMap);
    return Response;
}
}
