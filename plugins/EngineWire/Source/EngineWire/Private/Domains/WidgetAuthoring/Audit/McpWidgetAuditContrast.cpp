// Copyright (c) 2025 EngineWire Contributors
//
// audit_widget's contrast measure (McpWidgetAuditRead.h): the WCAG 2.x contrast of each text against what is drawn
// behind it. A text block is measured on the drawing's text layers (McpDrawWidget): its glyphs are the pixels the probe
// drawing moved toward its own probe colour from the drawing with the texts hidden (another text's colour does not
// fit, so two texts drawn in one place are told apart), and what is behind them is that drawing's pixels there, judged
// where it reads worst (the lowest tenth, so a gradient or picture is judged at its worst part, not its average); an
// outline wide enough to be a halo is what the letters read against (WCAG 1.4.3's understanding), and a text none of
// whose glyphs show is covered. Without layers (a rich text, whose look is its style table's, or a text inside a
// retainer box, which is drawn through the retainer's texture) the box's pixels are split by k-means clustering: the
// heavier cluster is behind. Whether it is too low is rule set widget's call.
#include "Domains/WidgetAuthoring/Audit/McpWidgetAuditRead.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/Solvers/McpKMeans.h"

namespace McpWidgetAudit
{
namespace
{
constexpr int32 AuditMaxSamples = 4096;     // pixels clustered per text
constexpr int32 AuditInkStep = 24;          // a probe colour nearer the backdrop than this in every channel cannot be read
constexpr float AuditInkCover = 0.5f;       // a glyph pixel is at least this much the text's (its edges' blends are not)
constexpr float AuditInkFit = 6.f;          // how far a channel may miss the blend toward the probe colour (8-bit)
constexpr float AuditHaloSize = 2.f;        // an outline this wide (Slate units) is a halo, not part of the letters
constexpr double AuditWorstShare = 0.1;     // the share of the glyphs' backdrop judged: where it reads worst

double AuditLuminance(const FColor& Color)
{
    const FLinearColor Linear = FLinearColor::FromSRGBColor(Color);
    return 0.2126 * Linear.R + 0.7152 * Linear.G + 0.0722 * Linear.B;
}

FColor AuditOver(const FColor& Pixel, const FColor& Back)
{
    const float Alpha = Pixel.A / 255.f;
    return FColor(FMath::RoundToInt(Pixel.R * Alpha + Back.R * (1.f - Alpha)), FMath::RoundToInt(Pixel.G * Alpha + Back.G * (1.f - Alpha)),
                  FMath::RoundToInt(Pixel.B * Alpha + Back.B * (1.f - Alpha)), 255);
}

FColor AuditColor(const FVector3f& Center)
{
    return FColor(FMath::Clamp(FMath::RoundToInt(Center.X), 0, 255), FMath::Clamp(FMath::RoundToInt(Center.Y), 0, 255),
                  FMath::Clamp(FMath::RoundToInt(Center.Z), 0, 255), 255);
}

// Of the drawn glyph pixels, the colour that stands furthest from Back: a text without its own colour is drawn in it.
FColor AuditInk(const TArray<FVector3f>& Inks, const FColor& Back)
{
    const TArray<McpKMeans::FCluster> Clusters = McpKMeans::Cluster(Inks, nullptr, 2, 12, 1);
    FColor Best = Back;
    for (const McpKMeans::FCluster& Each : Clusters)
    {
        const FColor Color = AuditColor(Each.Center);
        Best = FMath::Abs(AuditLuminance(Color) - AuditLuminance(Back)) > FMath::Abs(AuditLuminance(Best) - AuditLuminance(Back)) ? Color : Best;
    }
    return Best;
}

// Whether Probe is Behind blended at least AuditInkCover toward Code: a pixel of the text drawn in Code.
bool AuditIsGlyph(const FColor& Probe, const FColor& Behind, const FColor& Code)
{
    const float P[3] = {float(Probe.R), float(Probe.G), float(Probe.B)}, B[3] = {float(Behind.R), float(Behind.G), float(Behind.B)};
    const float C[3] = {float(Code.R), float(Code.G), float(Code.B)};
    int32 Most = 0;
    for (int32 K = 1; K < 3; ++K)
    {
        Most = FMath::Abs(C[K] - B[K]) > FMath::Abs(C[Most] - B[Most]) ? K : Most;
    }
    if (FMath::Abs(C[Most] - B[Most]) < float(AuditInkStep))
    {
        return false;
    }
    const float Cover = (P[Most] - B[Most]) / (C[Most] - B[Most]);
    bool bFits = Cover >= AuditInkCover && Cover <= 1.05f;
    for (int32 K = 0; K < 3 && bFits; ++K)
    {
        bFits = FMath::Abs(P[K] - (B[K] + Cover * (C[K] - B[K]))) <= AuditInkFit;
    }
    return bFits;
}

// Item, drawn in Code in the probe layer, against its layers in Box. False when none of its glyphs show (something
// opaque is drawn over it).
bool AuditOnLayers(const FItem& Item, const TArray<FColor>& Pixels, const WidgetAuthoringHelpers::FMcpTextLayers& Layers, const FColor& Code,
                   int32 Width, const FIntRect& Box, FContrast& Out)
{
    TArray<FColor> Backs;
    TArray<FVector3f> Inks;
    for (int32 Y = Box.Min.Y; Y < Box.Max.Y; ++Y)
    {
        for (int32 X = Box.Min.X; X < Box.Max.X; ++X)
        {
            const int32 At = Y * Width + X;
            const FColor Probe = WidgetAuthoringHelpers::McpOverPreviewBackdrop(Layers.Probe[At]);
            const FColor Behind = WidgetAuthoringHelpers::McpOverPreviewBackdrop(Layers.Behind[At]);
            if (AuditIsGlyph(Probe, Behind, Code))
            {
                Backs.Add(Behind);
                const FColor Drawn = WidgetAuthoringHelpers::McpOverPreviewBackdrop(Pixels[At]);
                Inks.Add(FVector3f(Drawn.R, Drawn.G, Drawn.B));
            }
        }
    }
    if (Backs.Num() == 0)
    {
        return false;
    }
    FLinearColor Mean = FLinearColor::Transparent;
    for (const FColor& Back : Backs)
    {
        Mean += FLinearColor(Back.R, Back.G, Back.B, 0.f) / float(Backs.Num());
    }
    const FColor Ink = Item.bColorSet ? FColor::Black : AuditInk(Inks, FColor(uint8(Mean.R), uint8(Mean.G), uint8(Mean.B)));
    if (Item.OutlineSize >= AuditHaloSize && Item.OutlineColor.A >= 0.9f)
    {
        Out.Back = Item.OutlineColor.ToFColor(true);
        Out.Fore = Item.bColorSet ? AuditOver(Item.Color.ToFColor(true), Out.Back) : Ink;
        Out.Ratio = ContrastRatio(Out.Fore, Out.Back);
        Out.bHalo = true;
        return true;
    }
    TArray<TPair<double, int32>> Ratios;
    for (int32 I = 0; I < Backs.Num(); ++I)
    {
        Ratios.Add({ContrastRatio(Item.bColorSet ? AuditOver(Item.Color.ToFColor(true), Backs[I]) : Ink, Backs[I]), I});
    }
    Ratios.Sort([](const TPair<double, int32>& L, const TPair<double, int32>& R) { return L.Key < R.Key; });
    const TPair<double, int32>& Worst = Ratios[FMath::FloorToInt32(AuditWorstShare * double(Ratios.Num() - 1))];
    Out.Back = Backs[Worst.Value];
    Out.Fore = Item.bColorSet ? AuditOver(Item.Color.ToFColor(true), Out.Back) : Ink;
    Out.Ratio = Worst.Key;
    return true;
}
} // namespace

FString Hex(const FColor& Color)
{
    return FString::Printf(TEXT("#%02X%02X%02X"), Color.R, Color.G, Color.B);
}

double ContrastRatio(const FColor& A, const FColor& B)
{
    const double LA = AuditLuminance(A);
    const double LB = AuditLuminance(B);
    return (FMath::Max(LA, LB) + 0.05) / (FMath::Min(LA, LB) + 0.05);
}

void ReadContrast(const TArray<FItem>& Items, const TArray<FColor>& Pixels, const WidgetAuthoringHelpers::FMcpTextLayers* Layers, FIntPoint Size,
                  McpDatalog::FFactSet& Facts, TMap<int32, FContrast>& Out)
{
    using McpDatalog::FValue;
    const bool bLayers = Layers && Layers->Probe.Num() == Pixels.Num() && Layers->Behind.Num() == Pixels.Num();
    for (int32 Index = 0; Index < Items.Num(); ++Index)
    {
        const FItem& Item = Items[Index];
        const int32 X0 = FMath::Clamp(FMath::FloorToInt(Item.Rect.Min.X), 0, Size.X);
        const int32 Y0 = FMath::Clamp(FMath::FloorToInt(Item.Rect.Min.Y), 0, Size.Y);
        const int32 X1 = FMath::Clamp(FMath::CeilToInt(Item.Rect.Max.X), 0, Size.X);
        const int32 Y1 = FMath::Clamp(FMath::CeilToInt(Item.Rect.Max.Y), 0, Size.Y);
        if (Item.Kind != EKind::Text || Item.Text.TrimStartAndEnd().IsEmpty() || X1 - X0 < 2 || Y1 - Y0 < 2 ||
            Pixels.Num() != Size.X * Size.Y)
        {
            continue;
        }
        // A text inside a retainer box reaches the screen through the retainer's texture (and its effect material), not
        // in its probe colour: the layers hold none of its glyphs, which read as covered while the picture showed it.
        // It is judged from its box's pixels, as a rich text is.
        const FColor* Code = bLayers && Item.bTextBlock && !Item.bRetained ? Layers->Codes.Find(Item.Name) : nullptr;
        if (Code)
        {
            FContrast Measured;
            if (!AuditOnLayers(Item, Pixels, *Layers, *Code, Size.X, FIntRect(X0, Y0, X1, Y1), Measured))
            {
                Facts.Add(TEXT("covered"), {FValue::Number(Index)});
                continue;
            }
            Out.Add(Index, Measured);
            Facts.Add(TEXT("contrast"), {FValue::Number(Index), FValue::Float(Measured.Ratio), FValue::Float(double(Item.FontSize)), FValue::Number(Item.bBold ? 1 : 0)});
            continue;
        }
        const int32 Step = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(double(X1 - X0) * (Y1 - Y0) / AuditMaxSamples)));
        TArray<FVector3f> Samples;
        for (int32 Y = Y0; Y < Y1; Y += Step)
        {
            for (int32 X = X0; X < X1; X += Step)
            {
                // The game behind is not known here: the preview's backdrop stands in where nothing drew.
                const FColor Pixel = WidgetAuthoringHelpers::McpOverPreviewBackdrop(Pixels[Y * Size.X + X]);
                Samples.Add(FVector3f(Pixel.R, Pixel.G, Pixel.B));
            }
        }
        // Glyphs cover the lesser part of their box: the heavier cluster is what is behind them. The text is its own
        // colour when it sets one (over that backdrop by its alpha), else the other cluster.
        const TArray<McpKMeans::FCluster> Clusters = McpKMeans::Cluster(Samples, nullptr, 2, 12, 1);
        if (Clusters.Num() == 0)
        {
            continue;
        }
        const FColor Back = AuditColor(Clusters[0].Center);
        const FColor Fore = Item.bColorSet ? AuditOver(Item.Color.ToFColor(true), Back)
                                           : (Clusters.Num() > 1 ? AuditColor(Clusters[1].Center) : Back);
        Out.Add(Index, {ContrastRatio(Fore, Back), Fore, Back});
        Facts.Add(TEXT("contrast"), {FValue::Number(Index), FValue::Float(Out[Index].Ratio), FValue::Float(double(Item.FontSize)), FValue::Number(Item.bBold ? 1 : 0)});
    }
}
} // namespace McpWidgetAudit
