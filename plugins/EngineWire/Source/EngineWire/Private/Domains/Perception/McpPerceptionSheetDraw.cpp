// Copyright (c) 2025 EngineWire Contributors
//
// inspect contact_sheet's image: each tile shaded as clay from its depth and normal passes, so its shape reads the same
// in a level lit by one sun as in a studio, laid out three across with each label above its tile and its grid over it.

#include "Domains/Perception/McpPerceptionSheet.h"

#include "Dom/JsonObject.h"
#include "Domains/Perception/McpPerception.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Domains/Texture/McpTextRaster.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace McpPerception::Sheet
{
namespace
{
constexpr int32 StripHeight = 26; // the title's band and each label's
constexpr float Ambient = 0.3f;
constexpr float XRay = 0.45f; // how much of the subject shows through what hides it
constexpr float GridAlpha = 0.35f;
const FLinearColor SubjectAlbedo(0.95f, 0.5f, 0.15f);
const FLinearColor OtherAlbedo(0.62f, 0.62f, 0.64f);
const FColor SheetBackground(26, 26, 28);
const FColor TileBackground(44, 48, 56);

uint8 Encode(float Linear)
{
    return uint8(FMath::RoundToInt(LinearToSrgb(Linear) * 255.f));
}

FColor Over(const FColor& Under, const FColor& Colour, float Alpha)
{
    return FColor(uint8(FMath::Lerp(float(Under.R), float(Colour.R), Alpha)), uint8(FMath::Lerp(float(Under.G), float(Colour.G), Alpha)),
                  uint8(FMath::Lerp(float(Under.B), float(Colour.B), Alpha)), 255);
}

const FSlateFontInfo& LabelFont()
{
    static const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Regular", 10);
    return Font;
}

// The title's width in pixels at the label font, with a margin; 0 where Slate draws nothing (no renderer).
int32 TitleWidth(const FString& Title)
{
    FSlateRenderer* Renderer = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer() : nullptr;
    return Renderer ? FMath::CeilToInt(Renderer->GetFontMeasureService()->Measure(Title, LabelFont()).X) + 24 : 0;
}

// White text centred in a band of the sheet, by its coverage from the editor's own text renderer.
void DrawLabel(TArray<FColor>& Sheet, int32 SheetWidth, const FIntRect& Band, const FString& Text)
{
    TArray<FColor> Coverage;
    if (!McpTextureHandlers::McpRasterizeText(Text, LabelFont(), ETextJustify::Center,
                                              Band.Size(), Coverage))
    {
        return;
    }
    for (int32 Y = 0; Y < Band.Height(); ++Y)
    {
        for (int32 X = 0; X < Band.Width(); ++X)
        {
            FColor& Pixel = Sheet[(Band.Min.Y + Y) * SheetWidth + Band.Min.X + X];
            Pixel = Over(Pixel, FColor::White, Coverage[Y * Band.Width() + X].A / 255.f);
        }
    }
}
} // namespace

TArray<FColor> Shade(const TArray<FLinearColor>& Normals, const TArray<FLinearColor>& Depth, const TArray<FLinearColor>& Alone,
                     const FVector& Forward, const FVector& Right, const FVector& Up)
{
    const FVector3f Light = FVector3f((Up * 0.7 - Forward * 0.6 - Right * 0.5).GetSafeNormal());
    // Where nothing is drawn the depth is the far plane's: huge in perspective but finite in an orthographic view, and
    // the normal there is stale, so emptiness is read off the depth. The tile's corners never hold the subject, so its
    // own pass's deepest value is the far plane.
    float Far = 0.f;
    for (const FLinearColor& Pixel : Alone)
    {
        Far = FMath::Max(Far, Pixel.R);
    }
    const float Empty = Far - FMath::Max(1.f, Far * 1e-5f);
    TArray<FColor> Out;
    Out.SetNumUninitialized(Normals.Num());
    for (int32 Index = 0; Index < Normals.Num(); ++Index)
    {
        const FVector3f Normal(Normals[Index].R, Normals[Index].G, Normals[Index].B);
        const float Near = Depth[Index].R, Own = Alone[Index].R;
        if (Near >= Empty)
        {
            Out[Index] = TileBackground;
            continue;
        }
        const bool bOwn = Own < Empty && FMath::Abs(Own - Near) <= FMath::Max(1.f, 0.002f * Near);
        const float Lit = Ambient + (1.f - Ambient) * FMath::Max(0.f, FVector3f::DotProduct(Normal, Light));
        FLinearColor Colour = (bOwn ? SubjectAlbedo : OtherAlbedo) * Lit;
        if (!bOwn && Own < Empty && Own > Near)
        {
            Colour = FMath::Lerp(Colour, SubjectAlbedo * 0.8f, XRay);
        }
        Out[Index] = FColor(Encode(Colour.R), Encode(Colour.G), Encode(Colour.B), 255);
    }
    return Out;
}

FIntPoint SheetSize(const FString& Title, int32 Count, FIntPoint TileSize, int32 Across)
{
    return FIntPoint(FMath::Max(FMath::Min(Count, Across) * TileSize.X, TitleWidth(Title)),
                     StripHeight + FMath::DivideAndRoundUp(Count, Across) * (StripHeight + TileSize.Y));
}

TArray<FColor> Compose(const FString& Title, const TArray<FTile>& Tiles, FIntPoint TileSize, int32& OutWidth, int32& OutHeight, int32 Across)
{
    const FIntPoint Size = SheetSize(Title, Tiles.Num(), TileSize, Across);
    OutWidth = Size.X;
    OutHeight = Size.Y;
    const int32 Inset = (OutWidth - FMath::Min(Tiles.Num(), Across) * TileSize.X) / 2;
    TArray<FColor> Sheet;
    Sheet.Init(SheetBackground, OutWidth * OutHeight);
    for (int32 Index = 0; Index < Tiles.Num(); ++Index)
    {
        const FTile& Tile = Tiles[Index];
        const int32 Left = Inset + (Index % Across) * TileSize.X;
        const int32 LabelTop = StripHeight + (Index / Across) * (StripHeight + TileSize.Y);
        const int32 Top = LabelTop + StripHeight;
        for (int32 Y = 0; Y < TileSize.Y; ++Y)
        {
            for (int32 X = 0; X < TileSize.X; ++X)
            {
                Sheet[(Top + Y) * OutWidth + Left + X] = Tile.Pixels[Y * TileSize.X + X];
            }
        }
        for (const float Column : Tile.Columns)
        {
            const int32 X = FMath::RoundToInt(Column);
            for (int32 Y = 0; Y < TileSize.Y && X >= 0 && X < TileSize.X; ++Y)
            {
                FColor& Pixel = Sheet[(Top + Y) * OutWidth + Left + X];
                Pixel = Over(Pixel, FColor::White, GridAlpha);
            }
        }
        for (const float Row : Tile.Rows)
        {
            const int32 Y = FMath::RoundToInt(Row);
            for (int32 X = 0; X < TileSize.X && Y >= 0 && Y < TileSize.Y; ++X)
            {
                FColor& Pixel = Sheet[(Top + Y) * OutWidth + Left + X];
                Pixel = Over(Pixel, FColor::White, GridAlpha);
            }
        }
        DrawLabel(Sheet, OutWidth, FIntRect(Left, LabelTop, Left + TileSize.X, Top), Tile.Label);
    }
    DrawLabel(Sheet, OutWidth, FIntRect(0, 0, OutWidth, StripHeight), Title);
    return Sheet;
}

bool Deliver(const TArray<FColor>& Pixels, int32 Width, int32 Height, const FString& Stem, bool bKeepFile, const TSharedPtr<FJsonObject>& Result)
{
    TArray64<uint8> Png;
    FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
    const bool bInReply = Png.Num() <= MaxScreenshotPngBytesForBase64ForMcp;
    // A sheet too large for the reply is written whatever keepFile says, or nothing of it would be left.
    if (bKeepFile || !bInReply)
    {
        const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Captures") /
            FString::Printf(TEXT("%s_%s.png"), *Stem, *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S_%s")))); // to the millisecond: a script takes several a second
        if (FFileHelper::SaveArrayToFile(Png, *File))
        {
            Result->SetStringField(TEXT("file"), File);
        }
        else
        {
            Result->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray({FString::Printf(TEXT("The sheet could not be written to %s."), *File)}));
        }
    }
    Result->SetNumberField(TEXT("width"), Width);
    Result->SetNumberField(TEXT("height"), Height);
    if (bInReply)
    {
        Result->SetStringField(TEXT("imageBase64"), FBase64::Encode(Png.GetData(), static_cast<uint32>(Png.Num())));
        Result->SetStringField(TEXT("mimeType"), TEXT("image/png"));
    }
    return bInReply || Result->HasField(TEXT("file"));
}
} // namespace McpPerception::Sheet
