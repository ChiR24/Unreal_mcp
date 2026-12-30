#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// How bright a picture is drawn, 0 to 1 as the screen shows it: what describe_view says of its frame and read_output_file of a
// saved picture. Sessions had written PNG readers of their own to learn it.
struct FMcpPictureBrightness
{
    static double Of(const FColor& Pixel)
    {
        return (0.2126 * Pixel.R + 0.7152 * Pixel.G + 0.0722 * Pixel.B) / 255.0;
    }

    void Add(const FColor& Pixel)
    {
        const double Luma = Of(Pixel);
        ++Samples;
        ++Bins[FMath::Clamp(FMath::RoundToInt(Luma * 255.0), 0, 255)];
        Clipped += FMath::Max3(Pixel.R, Pixel.G, Pixel.B) >= 250 ? 1 : 0;
        Dark += Luma < 0.05 ? 1 : 0;
    }

    static FMcpPictureBrightness OfAll(TArrayView<const FColor> Pixels)
    {
        FMcpPictureBrightness All;
        for (const FColor& Pixel : Pixels)
        {
            All.Add(Pixel);
        }
        return All;
    }

    /** {p10, median, p90, clipped, dark}: the last two in percent of the picture. */
    TSharedRef<FJsonObject> Say() const
    {
        const auto Below = [this](double Share)
        {
            int64 Counted = 0;
            int32 Bin = 0;
            while (Bin < 255 && (Counted += Bins[Bin]) < Share * Samples)
            {
                ++Bin;
            }
            return FMath::RoundToDouble(Bin / 2.55) / 100.0;
        };
        const auto Percent = [this](int64 Count) { return FMath::RoundToDouble(10000.0 * Count / FMath::Max<int64>(1, Samples)) / 100.0; };
        const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
        Out->SetNumberField(TEXT("p10"), Below(0.1));
        Out->SetNumberField(TEXT("median"), Below(0.5));
        Out->SetNumberField(TEXT("p90"), Below(0.9));
        Out->SetNumberField(TEXT("clipped"), Percent(Clipped));
        Out->SetNumberField(TEXT("dark"), Percent(Dark));
        return Out;
    }

    /** The mean colour of the square around a spot (each of At from 0 to 1), a fiftieth of the picture's height wide. */
    static FColor Around(const TArray<FColor>& Pixels, const FIntPoint& Size, const FVector2D& At)
    {
        const int32 Half = FMath::Max(1, Size.Y / 100);
        const FIntPoint Middle(FMath::Min(int32(At.X * Size.X), Size.X - 1), FMath::Min(int32(At.Y * Size.Y), Size.Y - 1));
        FVector Sum(0.0, 0.0, 0.0);
        int32 Count = 0;
        for (int32 Y = FMath::Max(0, Middle.Y - Half); Y <= FMath::Min(Size.Y - 1, Middle.Y + Half); ++Y)
        {
            for (int32 X = FMath::Max(0, Middle.X - Half); X <= FMath::Min(Size.X - 1, Middle.X + Half); ++X, ++Count)
            {
                const FColor& Pixel = Pixels[Y * Size.X + X];
                Sum += FVector(Pixel.R, Pixel.G, Pixel.B);
            }
        }
        Sum /= FMath::Max(1, Count);
        return FColor(uint8(FMath::RoundToInt(Sum.X)), uint8(FMath::RoundToInt(Sum.Y)), uint8(FMath::RoundToInt(Sum.Z)));
    }

    int64 Bins[256] = {};
    int64 Samples = 0, Clipped = 0, Dark = 0;
};
