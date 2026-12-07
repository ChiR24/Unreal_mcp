// Copyright (c) 2025 EngineWire Contributors
//
// The store-spec audit (McpStoreSpec.h).
#include "Domains/Inspect/Store/McpStoreSpec.h"

#include "Domains/Inspect/Look/McpLook.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpStoreShots
{
namespace
{
// The size near-duplicates are compared at: a frame's composition, not its fine detail.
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

bool ReadSpec(const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& OutError)
{
    Out.MinWidth = GetJsonIntField(Payload, TEXT("minWidth"), Out.MinWidth);
    Out.MinHeight = GetJsonIntField(Payload, TEXT("minHeight"), Out.MinHeight);
    Out.Aspect = GetJsonNumberField(Payload, TEXT("aspect"), Out.Aspect);
    Out.AspectTolerance = GetJsonNumberField(Payload, TEXT("aspectTolerance"), Out.AspectTolerance);
    Out.MinCount = GetJsonIntField(Payload, TEXT("minCount"), Out.MinCount);
    Out.MaxCount = GetJsonIntField(Payload, TEXT("maxCount"), Out.MaxCount);
    Out.MaxBytes = static_cast<int64>(GetJsonNumberField(Payload, TEXT("maxBytes"), static_cast<double>(Out.MaxBytes)));
    Out.MinLuma = GetJsonNumberField(Payload, TEXT("minLuma"), Out.MinLuma);
    Out.MaxLuma = GetJsonNumberField(Payload, TEXT("maxLuma"), Out.MaxLuma);
    Out.MaxClipped = GetJsonNumberField(Payload, TEXT("maxClipped"), Out.MaxClipped);
    Out.MinContrast = GetJsonNumberField(Payload, TEXT("minContrast"), Out.MinContrast);
    Out.DuplicateFlip = GetJsonNumberField(Payload, TEXT("duplicateFlip"), Out.DuplicateFlip);
    const TArray<FString> Formats = McpHandlerUtils::GetStringArrayField(Payload, TEXT("formats"));
    if (Formats.Num() > 0)
    {
        Out.Formats.Reset();
        for (const FString& Format : Formats)
        {
            Out.Formats.Add(Format.ToLower());
        }
    }
    // A bound the caller sets moves the default of its pair to fit it ("at most three" lowers the default fewest to
    // three, "at least 0.95 bright" raises the default brightest to 0.95); only two bounds the caller set can clash.
    auto Given = [&Payload](const TCHAR* Field) { return Payload.IsValid() && Payload->HasField(Field); };
    const bool bMinCount = Given(TEXT("minCount")), bMaxCount = Given(TEXT("maxCount"));
    Out.MinCount = bMaxCount && !bMinCount ? FMath::Min(Out.MinCount, Out.MaxCount) : Out.MinCount;
    Out.MaxCount = bMinCount && !bMaxCount ? FMath::Max(Out.MaxCount, Out.MinCount) : Out.MaxCount;
    const bool bMinLuma = Given(TEXT("minLuma")), bMaxLuma = Given(TEXT("maxLuma"));
    Out.MinLuma = bMaxLuma && !bMinLuma ? FMath::Min(Out.MinLuma, Out.MaxLuma) : Out.MinLuma;
    Out.MaxLuma = bMinLuma && !bMaxLuma ? FMath::Max(Out.MaxLuma, Out.MinLuma) : Out.MaxLuma;
    if (Out.MinWidth < 1 || Out.MinHeight < 1 || Out.Aspect <= 0.0 || Out.AspectTolerance < 0.0 || Out.MinCount < 0 ||
        Out.MaxCount < Out.MinCount || Out.MaxBytes < 1 || Out.MinLuma > Out.MaxLuma || Out.DuplicateFlip < 0.0)
    {
        OutError = TEXT("The spec is not consistent: sizes, aspect, maxBytes and counts are positive, maxCount at least minCount, "
                        "minLuma at most maxLuma (as given: a bound given alone moves its pair's default to fit).");
        return false;
    }
    return true;
}

TSharedPtr<FJsonObject> AuditFiles(const TArray<FString>& Files, const FSpec& Spec, int32& OutFindings)
{
    TArray<TSharedPtr<FJsonValue>> Images, Findings, Duplicates;
    TArray<TArray<FLinearColor>> Small;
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
        if (Size.X >= CompareSize.X && Size.Y >= CompareSize.Y)
        {
            Small.Add(Shrink(Pixels, Size, CompareSize));
            SmallNames.Add(Name);
        }
    }
    if (Files.Num() < Spec.MinCount || Files.Num() > Spec.MaxCount)
    {
        Findings.Add(MakeShared<FJsonValueObject>(Finding(FString(), TEXT("count"),
            FString::Printf(TEXT("%d images, not %d-%d"), Files.Num(), Spec.MinCount, Spec.MaxCount))));
    }
    // Near duplicates: every pair, at the common size, by LDR-FLIP seen at the reference display.
    double Ppd = 0.0;
    FString PpdError;
    McpLook::ReadPixelsPerDegree(MakeShared<FJsonObject>(), CompareSize, 60.f, Ppd, PpdError);
    double Closest = TNumericLimits<double>::Max();
    for (int32 I = 0; I < Small.Num(); ++I)
    {
        for (int32 J = I + 1; J < Small.Num(); ++J)
        {
            McpFlip::FResult Flip;
            FString Error;
            if (!McpLook::Compare(Small[I], Small[J], CompareSize, McpLook::ESource::Ldr, Ppd, McpFlip::ETone::Aces, Flip, Error))
            {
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
