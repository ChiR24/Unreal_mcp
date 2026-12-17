// Copyright (c) 2025 EngineWire Contributors
//
// The store-spec audit (McpStoreSpec.h).
#include "Domains/Inspect/Store/McpStoreSpec.h"

#include "Domains/Inspect/Look/McpLook.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpStoreShots
{
namespace
{
// The size near-duplicates are compared at: a frame's composition, not its fine detail (a smaller image at its own).
const FIntPoint CompareSize(480, 270);

double LumaOf(const FLinearColor& C)
{
    return 0.2126 * C.R + 0.7152 * C.G + 0.0722 * C.B;
}

TSharedPtr<FJsonObject> Finding(const FString& File, const TCHAR* Kind, const FString& Detail)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    if (!File.IsEmpty())
    {
        Out->SetStringField(TEXT("file"), File);
    }
    Out->SetStringField(TEXT("kind"), Kind);
    Out->SetStringField(TEXT("detail"), Detail);
    return Out;
}

double Round4(double V)
{
    return FMath::RoundToDouble(V * 10000.0) / 10000.0;
}
} // namespace

FExposure ExposureOf(const TArray<FLinearColor>& Pixels)
{
    FExposure Out;
    if (Pixels.Num() == 0)
    {
        return Out;
    }
    double Sum = 0.0, Squares = 0.0;
    int32 Ends = 0;
    for (const FLinearColor& C : Pixels)
    {
        const double L = FMath::Clamp(LumaOf(C), 0.0, 1.0);
        Sum += L;
        Squares += L * L;
        Ends += (L < 0.02 || L > 0.98) ? 1 : 0;
    }
    const double N = Pixels.Num();
    Out.MeanLuma = Sum / N;
    Out.Contrast = FMath::Sqrt(FMath::Max(0.0, Squares / N - Out.MeanLuma * Out.MeanLuma));
    Out.Clipped = Ends / N;
    // Exposure: full within 0.15 of mid grey's display value, falling to nothing 0.3 past that; contrast: full at a
    // spread of 0.18; anything crushed or blown takes its share off, all of it at half the frame.
    const double Exposed = 1.0 - FMath::Clamp((FMath::Abs(Out.MeanLuma - 0.45) - 0.15) / 0.3, 0.0, 1.0);
    const double Spread = FMath::Clamp(Out.Contrast / 0.18, 0.0, 1.0);
    Out.Grade = Exposed * Spread * (1.0 - FMath::Clamp(Out.Clipped / 0.5, 0.0, 1.0));
    return Out;
}

TArray<FLinearColor> Shrink(const TArray<FLinearColor>& Pixels, const FIntPoint& Size, const FIntPoint& Target)
{
    TArray<FLinearColor> Out;
    Out.SetNumZeroed(Target.X * Target.Y);
    for (int32 Y = 0; Y < Target.Y; ++Y)
    {
        const int32 Y0 = Y * Size.Y / Target.Y, Y1 = FMath::Max(Y0 + 1, (Y + 1) * Size.Y / Target.Y);
        for (int32 X = 0; X < Target.X; ++X)
        {
            const int32 X0 = X * Size.X / Target.X, X1 = FMath::Max(X0 + 1, (X + 1) * Size.X / Target.X);
            FLinearColor Sum(0.f, 0.f, 0.f, 0.f);
            for (int32 SY = Y0; SY < Y1; ++SY)
            {
                for (int32 SX = X0; SX < X1; ++SX)
                {
                    Sum += Pixels[SY * Size.X + SX];
                }
            }
            Out[Y * Target.X + X] = Sum / float((Y1 - Y0) * (X1 - X0));
        }
    }
    return Out;
}

TSharedPtr<FJsonObject> AuditFiles(const TArray<FString>& Files, const FSpec& Spec, int32& OutFindings)
{
    TArray<TSharedPtr<FJsonValue>> Images, Findings, Duplicates;
    TArray<TArray<FLinearColor>> Small; // each image at CompareSize, or its own size where smaller
    TArray<FIntPoint> SmallSizes;
    TArray<FString> SmallNames;
    for (const FString& File : Files)
    {
        const FString Name = FPaths::GetCleanFilename(File);
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("file"), File);
        const FString Format = FPaths::GetExtension(File).ToLower();
        Row->SetStringField(TEXT("format"), Format);
        const int64 Bytes = IFileManager::Get().FileSize(*File);
        Row->SetNumberField(TEXT("bytes"), static_cast<double>(Bytes));
        if (!Spec.Formats.Contains(Format))
        {
            Findings.Add(MakeShared<FJsonValueObject>(Finding(Name, TEXT("format"),
                FString::Printf(TEXT("%s is not one of %s"), *Format, *FString::Join(Spec.Formats, TEXT(", "))))));
        }
        if (Bytes > Spec.MaxBytes)
        {
            Findings.Add(MakeShared<FJsonValueObject>(Finding(Name, TEXT("file_size"),
                FString::Printf(TEXT("%lld bytes, over %lld"), Bytes, Spec.MaxBytes))));
        }
        TArray<FLinearColor> Pixels;
        FIntPoint Size;
        bool bFloat = false;
        FString Code, Error;
        if (!McpLook::ReadImage(File, Pixels, Size, bFloat, Code, Error))
        {
            Findings.Add(MakeShared<FJsonValueObject>(Finding(Name, TEXT("unreadable"), Error)));
            Images.Add(MakeShared<FJsonValueObject>(Row));
            continue;
        }
        Row->SetNumberField(TEXT("width"), Size.X);
        Row->SetNumberField(TEXT("height"), Size.Y);
        if (Size.X < Spec.MinWidth || Size.Y < Spec.MinHeight)
        {
            Findings.Add(MakeShared<FJsonValueObject>(Finding(Name, TEXT("resolution"),
                FString::Printf(TEXT("%dx%d, under %dx%d"), Size.X, Size.Y, Spec.MinWidth, Spec.MinHeight))));
        }
        const double Aspect = double(Size.X) / FMath::Max(1, Size.Y);
        if (FMath::Abs(Aspect / Spec.Aspect - 1.0) > Spec.AspectTolerance)
        {
            Findings.Add(MakeShared<FJsonValueObject>(Finding(Name, TEXT("aspect"),
                FString::Printf(TEXT("%.4f, not %.4f"), Aspect, Spec.Aspect))));
        }
        const FExposure Exposure = ExposureOf(Pixels);
        Row->SetNumberField(TEXT("meanLuma"), Round4(Exposure.MeanLuma));
        Row->SetNumberField(TEXT("contrast"), Round4(Exposure.Contrast));
        Row->SetNumberField(TEXT("clipped"), Round4(Exposure.Clipped));
        Row->SetNumberField(TEXT("grade"), Round4(Exposure.Grade));
        if (Exposure.MeanLuma < Spec.MinLuma || Exposure.MeanLuma > Spec.MaxLuma)
        {
            Findings.Add(MakeShared<FJsonValueObject>(Finding(Name, Exposure.MeanLuma < Spec.MinLuma ? TEXT("too_dark") : TEXT("too_bright"),
                FString::Printf(TEXT("mean luma %.3f, outside %.2f-%.2f"), Exposure.MeanLuma, Spec.MinLuma, Spec.MaxLuma))));
        }
        if (Exposure.Clipped > Spec.MaxClipped)
        {
            Findings.Add(MakeShared<FJsonValueObject>(Finding(Name, TEXT("clipped"),
                FString::Printf(TEXT("%.0f%% of pixels crushed or blown, over %.0f%%"), Exposure.Clipped * 100.0, Spec.MaxClipped * 100.0))));
        }
        if (Exposure.Contrast < Spec.MinContrast)
        {
            Findings.Add(MakeShared<FJsonValueObject>(Finding(Name, TEXT("flat"),
                FString::Printf(TEXT("luma spread %.3f, under %.3f"), Exposure.Contrast, Spec.MinContrast))));
        }
        Images.Add(MakeShared<FJsonValueObject>(Row));
        const FIntPoint Kept(FMath::Min(Size.X, CompareSize.X), FMath::Min(Size.Y, CompareSize.Y));
        Small.Add(Shrink(Pixels, Size, Kept));
        SmallSizes.Add(Kept);
        SmallNames.Add(Name);
    }
    if (Files.Num() < Spec.MinCount || Files.Num() > Spec.MaxCount)
    {
        Findings.Add(MakeShared<FJsonValueObject>(Finding(FString(), TEXT("count"),
            FString::Printf(TEXT("%d images, not %d-%d"), Files.Num(), Spec.MinCount, Spec.MaxCount))));
    }
    // Near duplicates: every pair of the images read, at the size they share (CompareSize, or the smaller of the two where
    // one is smaller: no image is left out for being small), by LDR-FLIP seen at the reference display.
    double Closest = TNumericLimits<double>::Max();
    for (int32 I = 0; I < Small.Num(); ++I)
    {
        for (int32 J = I + 1; J < Small.Num(); ++J)
        {
            const FIntPoint Common(FMath::Min(SmallSizes[I].X, SmallSizes[J].X), FMath::Min(SmallSizes[I].Y, SmallSizes[J].Y));
            const bool bSame = SmallSizes[I] == Common && SmallSizes[J] == Common;
            double Ppd = 0.0;
            FString Error;
            McpLook::ReadPixelsPerDegree(MakeShared<FJsonObject>(), Common, 60.f, Ppd, Error);
            TArray<FLinearColor> ShrunkI, ShrunkJ; // only a pair of two sizes is brought to the one they share
            if (!bSame)
            {
                ShrunkI = Shrink(Small[I], SmallSizes[I], Common);
                ShrunkJ = Shrink(Small[J], SmallSizes[J], Common);
            }
            McpFlip::FResult Flip;
            if (!McpLook::Compare(bSame ? Small[I] : ShrunkI, bSame ? Small[J] : ShrunkJ, Common, McpLook::ESource::Ldr, Ppd, McpFlip::ETone::Aces, Flip, Error) ||
                !FMath::IsFinite(Flip.Stats.Mean))
            {
                // A pair not compared is not known to be distinct: the set does not pass on it.
                Findings.Add(MakeShared<FJsonValueObject>(Finding(SmallNames[J], TEXT("not_compared"),
                    FString::Printf(TEXT("not compared with %s: %s"), *SmallNames[I], Error.IsEmpty() ? TEXT("the comparison is not a number") : *Error))));
                continue;
            }
            Closest = FMath::Min(Closest, Flip.Stats.Mean);
            if (Flip.Stats.Mean <= Spec.DuplicateFlip)
            {
                TSharedPtr<FJsonObject> Pair = MakeShared<FJsonObject>();
                Pair->SetStringField(TEXT("a"), SmallNames[I]);
                Pair->SetStringField(TEXT("b"), SmallNames[J]);
                Pair->SetNumberField(TEXT("flip"), Round4(Flip.Stats.Mean));
                Duplicates.Add(MakeShared<FJsonValueObject>(Pair));
                Findings.Add(MakeShared<FJsonValueObject>(Finding(SmallNames[J], TEXT("duplicate"),
                    FString::Printf(TEXT("the same shot as %s (mean LDR-FLIP %.4f, at most %.4f)"), *SmallNames[I], Flip.Stats.Mean, Spec.DuplicateFlip))));
            }
        }
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("verdict"), Findings.Num() == 0 ? TEXT("pass") : TEXT("fail"));
    Out->SetNumberField(TEXT("count"), Files.Num());
    Out->SetArrayField(TEXT("images"), Images);
    Out->SetArrayField(TEXT("findings"), Findings);
    Out->SetArrayField(TEXT("duplicates"), Duplicates);
    if (Closest < TNumericLimits<double>::Max())
    {
        Out->SetNumberField(TEXT("closestPairFlip"), Round4(Closest));
    }
    TSharedPtr<FJsonObject> SpecJson = MakeShared<FJsonObject>();
    SpecJson->SetNumberField(TEXT("minWidth"), Spec.MinWidth);
    SpecJson->SetNumberField(TEXT("minHeight"), Spec.MinHeight);
    SpecJson->SetNumberField(TEXT("aspect"), Round4(Spec.Aspect));
    SpecJson->SetNumberField(TEXT("minCount"), Spec.MinCount);
    SpecJson->SetNumberField(TEXT("maxCount"), Spec.MaxCount);
    SpecJson->SetNumberField(TEXT("maxBytes"), static_cast<double>(Spec.MaxBytes));
    SpecJson->SetNumberField(TEXT("duplicateFlip"), Spec.DuplicateFlip);
    Out->SetObjectField(TEXT("spec"), SpecJson);
    OutFindings = Findings.Num();
    return Out;
}
} // namespace McpStoreShots
