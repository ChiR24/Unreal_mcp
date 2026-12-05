#include "Domains/Texture/McpTextureShared.h"
#include "Domains/Texture/McpTextRaster.h"
#include "Domains/Texture/McpVectorShapes.h"

#include "Engine/Font.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

namespace McpTextureHandlers
{
namespace
{
// Slate's font measurer leaves letter spacing out, while the shaper adds it after every glyph but a
// line's last, so it is added back per line. A scale box fitted from the bare measure drew spaced
// text wider than the texture and cut its last letters off.
FVector2f McpMeasureText(const FString& Text, const FSlateFontInfo& Font)
{
    const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const float Spacing = Font.LetterSpacing * Font.Size / 1000.f;
    TArray<FString> Lines;
    Text.ParseIntoArray(Lines, TEXT("\n"), false);
    float Width = 0.f;
    for (const FString& Line : Lines)
    {
        const auto LineSize = Measure->Measure(FText::FromString(Line), Font);
        Width = FMath::Max(Width, static_cast<float>(LineSize.X) + Spacing * FMath::Max(Line.Len() - 1, 0));
    }
    const auto Block = Measure->Measure(FText::FromString(Text), Font);
    return FVector2f(Width, static_cast<float>(Block.Y));
}

// The largest whole font size whose measure fits Area: a guess scaled from size 100, then smaller
// until it fits, since glyph advances round per size and do not scale exactly.
int32 McpFitFontSize(const FString& Text, FSlateFontInfo Font, const FVector2f& Area)
{
    const auto FitOf = [&Text, &Font, &Area]()
    {
        const FVector2f Natural = McpMeasureText(Text, Font);
        return FMath::Min(Area.X / FMath::Max(Natural.X, 1.f), Area.Y / FMath::Max(Natural.Y, 1.f));
    };
    Font.Size = 100;
    int32 Size = FMath::Max(1, FMath::FloorToInt(100.f * FitOf()));
    for (int32 Pass = 0; Pass < 8 && Size > 1; ++Pass)
    {
        Font.Size = Size;
        const float Fit = FitOf();
        if (Fit >= 1.f)
        {
            break;
        }
        Size = FMath::Max(1, FMath::Min(Size - 1, FMath::FloorToInt(Size * Fit)));
    }
    return Size;
}
} // namespace

// Only the alpha is used whatever Slate does with gamma or premultiply.
bool McpRasterizeText(const FString& Text, const FSlateFontInfo& Font, ETextJustify::Type Justify,
                      FIntPoint Size, TArray<FColor>& OutPixels)
{
    UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
    Target->ClearColor = FLinearColor::Transparent;
    Target->SRGB = true;
    Target->InitCustomFormat(Size.X, Size.Y, PF_B8G8R8A8, false);
    Target->UpdateResourceImmediate(true);
    const TSharedRef<SWidget> Widget = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
    [
        SNew(STextBlock).Text(FText::FromString(Text)).Font(Font).ColorAndOpacity(FLinearColor::White).Justification(Justify)
    ];
    FWidgetRenderer* Renderer = new FWidgetRenderer(false);
    Renderer->DrawWidget(Target, Widget, 1.f, FVector2D(Size.X, Size.Y), 0.f);
    FlushRenderingCommands();
    FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
    const bool bRead = Resource && Resource->ReadPixels(OutPixels) && OutPixels.Num() == Size.X * Size.Y;
    BeginCleanup(Renderer);
    return bRead;
}

TSharedPtr<FJsonObject> HandleCreateTextTexture(const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    FString Path, Name, Error;
    if (!ResolveOutputTarget(Params, TEXT("/Game/Textures"), FString(), Path, Name, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }
    const FString Text = GetJsonStringField(Params, TEXT("text"));
    if (Text.TrimStartAndEnd().IsEmpty())
    {
        TEXTURE_ERROR_RESPONSE(TEXT("text is required: the words to draw (a newline starts a new line)."));
    }
    // Colours are read before anything is drawn: one given in no colour shape is refused, never drawn as its default.
    FLinearColor Ink = FLinearColor::White, InkTo, Back(0, 0, 0, 0), OutlineColor = FLinearColor::Black, ShadowColor(0.f, 0.f, 0.f, 0.6f);
    const bool bGradient = Params->HasField(TEXT("colorTo"));
    const auto Unread = [&](const TCHAR* Field, FLinearColor& Into) { return !McpVectorShapes::ReadColorField(Params, Field, Into, Error); };
    if (Unread(TEXT("color"), Ink) || (InkTo = Ink, Unread(TEXT("colorTo"), InkTo)) || Unread(TEXT("backgroundColor"), Back) ||
        Unread(TEXT("outlineColor"), OutlineColor) || Unread(TEXT("shadowColor"), ShadowColor))
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("INVALID_PARAMETER_TYPE"));
        TEXTURE_ERROR_RESPONSE(Error);
    }
    int32 Width = 0, Height = 0;
    if (!ValidateGeneratedTextureDimensions(GetJsonNumberField(Params, TEXT("width"), 1024),
                                            GetJsonNumberField(Params, TEXT("height"), 256),
                                            TEXT("width"), TEXT("height"), Width, Height, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }

    const FString Family = McpToObjectPath(GetJsonStringField(Params, TEXT("fontFamily"), TEXT("/Engine/EngineFonts/Roboto")));
    UFont* FontAsset = LoadObject<UFont>(nullptr, *Family);
    const FCompositeFont* Composite = FontAsset ? FontAsset->GetCompositeFont() : nullptr;
    if (!Composite)
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("fontFamily '%s' is not a Font asset (e.g. /Engine/EngineFonts/Roboto)."), *Family));
    }
    TArray<FString> Faces;
    for (const FTypefaceEntry& Entry : Composite->DefaultTypeface.Fonts) Faces.Add(Entry.Name.ToString());
    const FString Typeface = GetJsonStringField(Params, TEXT("typeface"), Faces.Contains(TEXT("Bold")) ? TEXT("Bold") : TEXT(""));
    if (!Typeface.IsEmpty() && !Faces.Contains(Typeface))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("typeface '%s' is not a face of %s; it has %s."),
                                               *Typeface, *Family, *FString::Join(Faces, TEXT(", "))));
    }
    if (!FSlateApplication::IsInitialized())
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Text is drawn by Slate, which this editor session (no UI) does not run."));
    }
    FSlateFontInfo Font;
    Font.FontObject = FontAsset;
    Font.TypefaceFontName = FName(*Typeface);
    Font.LetterSpacing = static_cast<int32>(GetJsonNumberField(Params, TEXT("letterSpacing"), 0));

    const FString Justification = GetJsonStringField(Params, TEXT("justification"), TEXT("center"));
    const ETextJustify::Type Justify = Justification.Equals(TEXT("left"), ESearchCase::IgnoreCase) ? ETextJustify::Left
        : Justification.Equals(TEXT("right"), ESearchCase::IgnoreCase) ? ETextJustify::Right : ETextJustify::Center;
    const float Padding = FMath::Max(0.f, static_cast<float>(GetJsonNumberField(Params, TEXT("padding"), FMath::Min(Width, Height) * 0.04)));
    if (Padding * 2.f >= FMath::Min(Width, Height))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("padding %.0f leaves no room in a %dx%d texture."), Padding, Width, Height));
    }
    // Styling for titles, logos and signs: an outline round the letters, a drop shadow under them, and a fill that
    // runs from color at the top of the lettering to colorTo at its foot. The text is fitted inside the padding with
    // room left for the outline and the shadow, so neither is cut off.
    const float OutlineWidth = FMath::Clamp(static_cast<float>(GetJsonNumberField(Params, TEXT("outlineWidth"), 0.0)), 0.f, 64.f);
    FVector2f ShadowOffset(0.f, 0.f);
    const TArray<TSharedPtr<FJsonValue>>* ShadowArr = nullptr;
    if (Params->TryGetArrayField(TEXT("shadowOffset"), ShadowArr) && ShadowArr && ShadowArr->Num() == 2)
    {
        ShadowOffset = FVector2f(static_cast<float>((*ShadowArr)[0]->AsNumber()), static_cast<float>((*ShadowArr)[1]->AsNumber()));
    }
    const bool bShadow = Params->HasField(TEXT("shadowColor")) || !ShadowOffset.IsNearlyZero();
    if (bShadow && ShadowOffset.IsNearlyZero()) ShadowOffset = FVector2f(FMath::Max(2.f, FMath::Min(Width, Height) * 0.015f));
    const float Room = OutlineWidth + FMath::Max(FMath::Abs(ShadowOffset.X), FMath::Abs(ShadowOffset.Y));
    if ((Padding + Room) * 2.f >= FMath::Min(Width, Height))
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("padding %.0f with outlineWidth and shadowOffset leaves no room in a %dx%d texture."), Padding, Width, Height));
    }
    const int32 FontSize = McpFitFontSize(Text, Font, FVector2f(Width - (Padding + Room) * 2.f, Height - (Padding + Room) * 2.f));
    Font.Size = FontSize;

    // Slate draws the lettering into a render target, which an editor that does not render (-nullrhi) never fills:
    // that is said once the request is known good, under its own code, rather than as pixels that could not be read back.
    if (!FApp::CanEverRender())
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("NO_RENDERER"));
        TEXTURE_ERROR_RESPONSE(TEXT("This editor does not render (-nullrhi): text is drawn by Slate into a render target. Run with rendering."));
    }
    TArray<FColor> Coverage;
    if (!McpRasterizeText(Text, Font, Justify, FIntPoint(Width, Height), Coverage))
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Slate drew the text, but its pixels could not be read back."));
    }

    // Layers, bottom up, in straight alpha: background, shadow (the outlined shape moved by shadowOffset), outline,
    // then the letters (color, or color to colorTo down the lettering). A transparent background keeps each layer's
    // colour under its own edges, so the texture has no dark fringe where it is filtered.
    FIntPoint InkMin(Width, Height);
    FIntPoint InkMax(-1, -1);
    for (int32 Index = 0; Index < Coverage.Num(); ++Index)
    {
        if (Coverage[Index].A > 0)
        {
            const FIntPoint Pixel(Index % Width, Index / Width);
            InkMin = FIntPoint(FMath::Min(InkMin.X, Pixel.X), FMath::Min(InkMin.Y, Pixel.Y));
            InkMax = FIntPoint(FMath::Max(InkMax.X, Pixel.X), FMath::Max(InkMax.Y, Pixel.Y));
        }
    }
    // Shape coverage: the letters widened by outlineWidth (exact distance to the ink, one pixel of soft edge).
    TArray<float> Shape;
    Shape.SetNumUninitialized(Width * Height);
    if (OutlineWidth > 0.f)
    {
        TArray<float> Dist2;
        McpDistanceToInk(Coverage, Width, Height, Dist2);
        for (int32 I = 0; I < Shape.Num(); ++I)
        {
            const float Grow = FMath::Clamp(OutlineWidth + 0.5f - FMath::Sqrt(Dist2[I]), 0.f, 1.f);
            Shape[I] = FMath::Max(Grow, Coverage[I].A / 255.f);
        }
    }
    else
    {
        for (int32 I = 0; I < Shape.Num(); ++I) Shape[I] = Coverage[I].A / 255.f;
    }
    const auto Over = [](FLinearColor& Dst, const FLinearColor& Src, float A)
    {
        if (A <= 0.f) return;
        const float OutA = A + Dst.A * (1.f - A);
        const FLinearColor Rgb = OutA > 0.f ? (Src * A + Dst * Dst.A * (1.f - A)) / OutA : Src;
        Dst = FLinearColor(Rgb.R, Rgb.G, Rgb.B, OutA);
    };
    const int32 Sx = FMath::RoundToInt(ShadowOffset.X), Sy = FMath::RoundToInt(ShadowOffset.Y);
    const float InkTop = static_cast<float>(InkMin.Y), InkSpan = FMath::Max(1.f, static_cast<float>(InkMax.Y - InkMin.Y));
    TArray<uint8> PixelData;
    PixelData.SetNumUninitialized(Width * Height * 4);
    for (int32 Index = 0; Index < Coverage.Num(); ++Index)
    {
        const int32 X = Index % Width, Y = Index / Width;
        const float Cover = Coverage[Index].A / 255.f;
        const FLinearColor Fill = bGradient ? FMath::Lerp(Ink, InkTo, FMath::Clamp((Y - InkTop) / InkSpan, 0.f, 1.f)) : Ink;
        FLinearColor Out = Back;
        // No layer under the letters and none over the background: a lone letter keeps its own colour at its edge.
        if (Back.A <= 0.f) Out = FLinearColor(Fill.R, Fill.G, Fill.B, 0.f);
        if (bShadow)
        {
            const int32 X0 = X - Sx, Y0 = Y - Sy;
            const float Sh = (X0 >= 0 && X0 < Width && Y0 >= 0 && Y0 < Height) ? Shape[Y0 * Width + X0] : 0.f;
            if (Out.A <= 0.f && Sh > 0.f) Out = FLinearColor(ShadowColor.R, ShadowColor.G, ShadowColor.B, 0.f);
            Over(Out, ShadowColor, Sh * ShadowColor.A);
        }
        if (OutlineWidth > 0.f)
        {
            if (Out.A <= 0.f && Shape[Index] > 0.f) Out = FLinearColor(OutlineColor.R, OutlineColor.G, OutlineColor.B, 0.f);
            Over(Out, OutlineColor, Shape[Index] * OutlineColor.A);
        }
        Over(Out, Fill, Cover * Fill.A);
        const FColor Quantized = Out.GetClamped().QuantizeRound();
        PixelData[Index * 4 + 0] = Quantized.B;
        PixelData[Index * 4 + 1] = Quantized.G;
        PixelData[Index * 4 + 2] = Quantized.R;
        PixelData[Index * 4 + 3] = Quantized.A;
    }
    if (InkMax.X < 0)
    {
        TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("Slate drew no pixels for this text with %s %s; try another fontFamily or typeface."),
                                               *Family, *Typeface));
    }

    UTexture2D* NewTexture = CreateEmptyTexture(Path, Name, Width, Height, false);
    if (!NewTexture || !UpdateTextureBGRA8(NewTexture, Width, Height, PixelData))
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Failed to create the texture"));
    }
    const bool bSaved = SaveTextureAsset(NewTexture);

    TArray<TSharedPtr<FJsonValue>> FaceValues = McpHandlerUtils::ToJsonStringArray(Faces);
    const TSharedPtr<FJsonObject> Ink2D = MakeShared<FJsonObject>();
    Ink2D->SetNumberField(TEXT("x"), InkMin.X);
    Ink2D->SetNumberField(TEXT("y"), InkMin.Y);
    Ink2D->SetNumberField(TEXT("width"), InkMax.X - InkMin.X + 1);
    Ink2D->SetNumberField(TEXT("height"), InkMax.Y - InkMin.Y + 1);
    Response->SetBoolField(TEXT("success"), true);
    Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Text texture '%s' created"), *Name));
    Response->SetNumberField(TEXT("width"), Width);
    Response->SetNumberField(TEXT("height"), Height);
    Response->SetStringField(TEXT("fontFamily"), Family);
    Response->SetStringField(TEXT("typeface"), Typeface);
    Response->SetArrayField(TEXT("typefaces"), FaceValues);
    Response->SetObjectField(TEXT("inkBounds"), Ink2D);
    Response->SetNumberField(TEXT("fontSize"), FontSize);
    Response->SetBoolField(TEXT("saved"), bSaved);
    McpHandlerUtils::AddVerification(Response, NewTexture);
    return Response;
}
}
