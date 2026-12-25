#include "Domains/Texture/McpTextureShared.h"

namespace McpTextureHandlers
{
namespace
{
// Where the blend texture goes on the base, in base pixels. Without it the two textures had to be the same size and the
// layer covered the whole base, so an icon over its caption, a word at the foot of a poster or a badge in a corner
// needed a texture drawn at full size with the element already in place.
struct FLayerPlacement
{
    bool bSet = false;
    int32 X = 0;
    int32 Y = 0;
    int32 Width = 0;
    int32 Height = 0;
};

bool ReadPlacement(const TSharedPtr<FJsonObject>& Params, int32 BaseWidth, int32 BaseHeight, FLayerPlacement& Out, FString& OutError)
{
    const TSharedPtr<FJsonObject>* Object = nullptr;
    if (!Params->TryGetObjectField(TEXT("placement"), Object) || !Object || !Object->IsValid())
    {
        return true;
    }
    double Values[4] = {0.0, 0.0, 0.0, 0.0};
    const TCHAR* Keys[4] = {TEXT("x"), TEXT("y"), TEXT("width"), TEXT("height")};
    for (int32 Index = 0; Index < 4; ++Index)
    {
        if (!(*Object)->TryGetNumberField(Keys[Index], Values[Index]))
        {
            OutError = FString::Printf(TEXT("placement needs x, y, width and height in base pixels; '%s' is missing."), Keys[Index]);
            return false;
        }
    }
    Out.X = FMath::RoundToInt(Values[0]);
    Out.Y = FMath::RoundToInt(Values[1]);
    Out.Width = FMath::RoundToInt(Values[2]);
    Out.Height = FMath::RoundToInt(Values[3]);
    if (Out.Width < 1 || Out.Height < 1)
    {
        OutError = TEXT("placement width and height must be at least 1 pixel.");
        return false;
    }
    if (Out.X >= BaseWidth || Out.Y >= BaseHeight || Out.X + Out.Width <= 0 || Out.Y + Out.Height <= 0)
    {
        OutError = FString::Printf(TEXT("placement (%d, %d, %d x %d) lies outside the %dx%d base texture."), Out.X, Out.Y, Out.Width,
                                   Out.Height, BaseWidth, BaseHeight);
        return false;
    }
    Out.bSet = true;
    return true;
}

// The blend texture's colour (straight alpha) at base pixel (PX, PY), scaled into the placement with bilinear filtering.
// Texels are averaged premultiplied, so a transparent neighbour does not bleed its colour into the edge of a letter.
void SampleLayer(const uint8* Data, int32 LayerWidth, int32 LayerHeight, const FLayerPlacement& Placement, int32 PX, int32 PY,
                 float OutColour[3], float& OutAlpha)
{
    const float U = (PX - Placement.X + 0.5f) * LayerWidth / Placement.Width - 0.5f;
    const float V = (PY - Placement.Y + 0.5f) * LayerHeight / Placement.Height - 0.5f;
    const int32 U0 = FMath::FloorToInt(U);
    const int32 V0 = FMath::FloorToInt(V);
    const float FU = U - U0;
    const float FV = V - V0;
    float Premultiplied[3] = {0.0f, 0.0f, 0.0f};
    OutAlpha = 0.0f;
    for (int32 Corner = 0; Corner < 4; ++Corner)
    {
        const int32 SU = FMath::Clamp(U0 + (Corner & 1), 0, LayerWidth - 1);
        const int32 SV = FMath::Clamp(V0 + (Corner >> 1), 0, LayerHeight - 1);
        const float Weight = ((Corner & 1) ? FU : 1.0f - FU) * ((Corner >> 1) ? FV : 1.0f - FV);
        const uint8* Texel = Data + (SV * LayerWidth + SU) * 4;
        const float Alpha = Texel[3] / 255.0f;
        for (int32 Channel = 0; Channel < 3; ++Channel)
        {
            Premultiplied[Channel] += Weight * Alpha * Texel[Channel] / 255.0f;
        }
        OutAlpha += Weight * Alpha;
    }
    for (int32 Channel = 0; Channel < 3; ++Channel)
    {
        OutColour[Channel] = OutAlpha > 0.0f ? Premultiplied[Channel] / OutAlpha : 0.0f;
    }
}
} // namespace

TSharedPtr<FJsonObject> HandleCombineTextures(const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    const FString BlendMode = GetJsonStringField(Params, TEXT("blendType"), TEXT("Normal"));
    static const TArray<FString> KnownBlendTypes = {TEXT("Normal"), TEXT("Multiply"), TEXT("Screen"), TEXT("Overlay"), TEXT("Add")};
    if (!KnownBlendTypes.Contains(BlendMode))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("Unknown blendType '%s'. Valid values: %s."), *BlendMode, *FString::Join(KnownBlendTypes, TEXT(", "))));
    }
    const float Opacity = FMath::Clamp(static_cast<float>(GetJsonNumberField(Params, TEXT("opacity"), 1.0)), 0.0f, 1.0f);
    FString BasePath;
    FString OverlayPath;
    FString Error;
    UTexture2D* BaseTex = LoadSourceTexture(GetJsonStringField(Params, TEXT("baseTexture")), TEXT("baseTexture"), BasePath, Error);
    UTexture2D* OverlayTex = BaseTex ? LoadSourceTexture(GetJsonStringField(Params, TEXT("blendTexture")), TEXT("blendTexture"), OverlayPath, Error) : nullptr;
    if (!OverlayTex)
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }
    const int32 Width = BaseTex->Source.GetSizeX();
    const int32 Height = BaseTex->Source.GetSizeY();
    const int32 LayerWidth = OverlayTex->Source.GetSizeX();
    const int32 LayerHeight = OverlayTex->Source.GetSizeY();
    FLayerPlacement Placement;
    if (!ReadPlacement(Params, Width, Height, Placement, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }
    if (!Placement.bSet && (LayerWidth != Width || LayerHeight != Height))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("blendTexture is %dx%d and baseTexture %dx%d: give placement {x, y, width, height} "
                                                    "to scale it into a part of the base, or use textures of the same size."),
                                               LayerWidth, LayerHeight, Width, Height));
    }
    FString Path;
    FString Name;
    if (!ResolveOutputTarget(Params, TEXT("/Game/Textures"), TEXT("Combined"), Path, Name, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }
    if (!CanWriteDerived(Path, Name, BaseTex) || !CanWriteDerived(Path, Name, OverlayTex)) { TEXTURE_ERROR_RESPONSE(TEXT("Choose an output distinct from every source texture")); }
    const TArray<uint8> BasePixels = ReadSourceBGRA(BaseTex);
    const TArray<uint8> OverlayPixels = ReadSourceBGRA(OverlayTex);
    if (BasePixels.IsEmpty() || OverlayPixels.IsEmpty()) { TEXTURE_ERROR_RESPONSE(TEXT("Cannot read source pixels")); }
    TArray<uint8> Derived;
    Derived.SetNumUninitialized(Width * Height * 4);
    uint8* OutData = Derived.GetData();
    const uint8* BaseData = BasePixels.GetData();
    const uint8* OverlayData = OverlayPixels.GetData();

    // Each pixel is composited as a layer over the base (W3C compositing): the blend texture's own alpha times opacity
    // is how much of it covers the base, the blend mode mixes the colours where both have coverage, and the result keeps
    // whichever coverage either layer had. Without the blend texture's alpha, a logo or icon with a transparent
    // background replaced the whole base (Normal) or darkened it everywhere (Multiply), and the base alpha was kept
    // as it was, so text could not be laid over a backdrop. Opaque layers come out as before: Lerp(Base, Blend, Opacity).
    for (int32 Index = 0; Index < Width * Height; ++Index)
    {
        const int32 Idx = Index * 4;
        const int32 PX = Index % Width;
        const int32 PY = Index / Width;
        float Layer[3] = {0.0f, 0.0f, 0.0f};
        float LayerCoverage = 0.0f;
        if (!Placement.bSet)
        {
            for (int32 Channel = 0; Channel < 3; ++Channel)
            {
                Layer[Channel] = OverlayData[Idx + Channel] / 255.0f;
            }
            LayerCoverage = OverlayData[Idx + 3] / 255.0f;
        }
        else if (PX >= Placement.X && PX < Placement.X + Placement.Width && PY >= Placement.Y && PY < Placement.Y + Placement.Height)
        {
            SampleLayer(OverlayData, LayerWidth, LayerHeight, Placement, PX, PY, Layer, LayerCoverage);
        }
        const float BaseAlpha = BaseData[Idx + 3] / 255.0f;
        const float LayerAlpha = LayerCoverage * Opacity;
        const float OutAlpha = LayerAlpha + BaseAlpha * (1.0f - LayerAlpha);
        for (int32 Channel = 0; Channel < 3; ++Channel)
        {
            const float Base = BaseData[Idx + Channel] / 255.0f;
            const float Overlay = Layer[Channel];
            float Result = Overlay;
            if (BlendMode.Equals(TEXT("Multiply"), ESearchCase::IgnoreCase))
            {
                Result = Base * Overlay;
            }
            else if (BlendMode.Equals(TEXT("Screen"), ESearchCase::IgnoreCase))
            {
                Result = 1.0f - (1.0f - Base) * (1.0f - Overlay);
            }
            else if (BlendMode.Equals(TEXT("Overlay"), ESearchCase::IgnoreCase))
            {
                Result = Base < 0.5f ? 2.0f * Base * Overlay : 1.0f - 2.0f * (1.0f - Base) * (1.0f - Overlay);
            }
            else if (BlendMode.Equals(TEXT("Add"), ESearchCase::IgnoreCase))
            {
                Result = FMath::Min(Base + Overlay, 1.0f);
            }
            // Where the base is transparent the layer shows as it is; the blend mode applies where the base has coverage.
            const float Mixed = (1.0f - BaseAlpha) * Overlay + BaseAlpha * Result;
            const float Premultiplied = LayerAlpha * Mixed + BaseAlpha * Base * (1.0f - LayerAlpha);
            const float Colour = OutAlpha > 0.0f ? Premultiplied / OutAlpha : Base;
            OutData[Idx + Channel] = static_cast<uint8>(FMath::Clamp(Colour * 255.0f + 0.5f, 0.0f, 255.0f));
        }
        OutData[Idx + 3] = static_cast<uint8>(FMath::Clamp(OutAlpha * 255.0f + 0.5f, 0.0f, 255.0f));
    }

    UTexture2D* OutputTexture = CreateEmptyTexture(Path, Name, Width, Height, false, Derived.GetData());
    if (!OutputTexture) { TEXTURE_ERROR_RESPONSE(TEXT("Cannot create output; choose a clean, single-image target")); }
    OutputTexture->SRGB = BaseTex->SRGB;
    const bool bSaved = SaveTextureAsset(OutputTexture);
    Response->SetBoolField(TEXT("saved"), bSaved);
    if (!bSaved) { TEXTURE_ERROR_RESPONSE(TEXT("Texture changed in memory but could not be saved")); }
    Response->SetBoolField(TEXT("success"), true);
    Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Textures combined (mode: %s)"), *BlendMode));
    Response->SetStringField(TEXT("assetPath"), Path / Name);
    if (Placement.bSet)
    {
        TSharedPtr<FJsonObject> Placed = MakeShared<FJsonObject>();
        Placed->SetNumberField(TEXT("x"), Placement.X);
        Placed->SetNumberField(TEXT("y"), Placement.Y);
        Placed->SetNumberField(TEXT("width"), Placement.Width);
        Placed->SetNumberField(TEXT("height"), Placement.Height);
        Response->SetObjectField(TEXT("placement"), Placed);
    }
    return Response;
}
}
