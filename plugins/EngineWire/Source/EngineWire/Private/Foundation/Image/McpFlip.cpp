// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Image/McpFlip.h"

#include "Async/ParallelFor.h"
#include "Foundation/Image/McpFlipKernel.h"

namespace McpFlip
{
namespace
{
// Rows of a filter pass spread over the task graph; each row writes only its own pixels.
struct FParallelRows
{
    template <typename TBody>
    void operator()(int Count, const TBody& Body) const
    {
        ParallelFor(Count, [&Body](int32 Row) { Body(Row); });
    }
};

McpFlipKernel::ETone KernelTone(ETone Tone)
{
    return Tone == ETone::Hable ? McpFlipKernel::ETone::Hable : Tone == ETone::Reinhard ? McpFlipKernel::ETone::Reinhard
                                                                                         : McpFlipKernel::ETone::Aces;
}

// The kernel's input: RGB interleaved, each value a number the image can hold. A value that is not a number (a renderer
// writes them, at a frame's edge on some drivers) reads as 0 and is counted; display-encoded (LDR) values are kept in
// [0, 1], scene-referred (HDR) ones at or above 0, as the method defines its inputs.
TArray<float> Interleave(const TArray<FLinearColor>& Image, bool bLdr, int32& InOutNonFinite)
{
    TArray<float> Out;
    Out.SetNumUninitialized(Image.Num() * 3);
    for (int32 Index = 0; Index < Image.Num(); ++Index)
    {
        const float Channels[3] = {Image[Index].R, Image[Index].G, Image[Index].B};
        bool bNonFinite = false;
        for (int32 Channel = 0; Channel < 3; ++Channel)
        {
            float Value = Channels[Channel];
            if (!FMath::IsFinite(Value))
            {
                bNonFinite = true;
                Value = 0.0f;
            }
            Out[3 * Index + Channel] = bLdr ? FMath::Clamp(Value, 0.0f, 1.0f) : FMath::Max(Value, 0.0f);
        }
        InOutNonFinite += bNonFinite ? 1 : 0;
    }
    return Out;
}

bool CheckInputs(const TArray<FLinearColor>& Reference, const TArray<FLinearColor>& Test, const FIntPoint& Size, double Ppd,
                 FString& OutError)
{
    const int64 Pixels = int64(Size.X) * int64(Size.Y);
    if (Size.X <= 0 || Size.Y <= 0)
    {
        OutError = TEXT("the image is empty");
        return false;
    }
    if (Reference.Num() != Pixels || Test.Num() != Pixels)
    {
        OutError = FString::Printf(TEXT("the images must both be %dx%d (%lld pixels); the reference has %d and the test %d"),
                                   Size.X, Size.Y, Pixels, Reference.Num(), Test.Num());
        return false;
    }
    if (!(Ppd > 0.0) || Ppd > 1000.0 || McpFlipKernel::SpatialRadius(Ppd) > McpFlipKernel::MaxRadius)
    {
        OutError = FString::Printf(TEXT("pixels per degree must be in (0, 1000]; got %g"), Ppd);
        return false;
    }
    return true;
}
} // namespace

bool ParseTone(const FString& Text, ETone& OutTone)
{
    if (Text.Equals(TEXT("aces"), ESearchCase::IgnoreCase))
    {
        OutTone = ETone::Aces;
    }
    else if (Text.Equals(TEXT("hable"), ESearchCase::IgnoreCase))
    {
        OutTone = ETone::Hable;
    }
    else if (Text.Equals(TEXT("reinhard"), ESearchCase::IgnoreCase))
    {
        OutTone = ETone::Reinhard;
    }
    else
    {
        return false;
    }
    return true;
}

const TCHAR* ToneName(ETone Tone)
{
    return Tone == ETone::Hable ? TEXT("hable") : Tone == ETone::Reinhard ? TEXT("reinhard") : TEXT("aces");
}

double PixelsPerDegreeFromMonitor(double DistanceM, double WidthPx, double WidthM)
{
    return McpFlipKernel::PixelsPerDegreeFromMonitor(DistanceM, WidthPx, WidthM);
}

double PixelsPerDegreeFromFov(int32 WidthPx, double FovDegrees)
{
    return McpFlipKernel::PixelsPerDegreeFromFov(double(WidthPx), FovDegrees);
}

bool Ldr(const TArray<FLinearColor>& Reference, const TArray<FLinearColor>& Test, const FIntPoint& Size, double PixelsPerDegree,
         FResult& Out, FString& OutError)
{
    if (!CheckInputs(Reference, Test, Size, PixelsPerDegree, OutError))
    {
        return false;
    }
    Out = FResult();
    const TArray<float> Ref = Interleave(Reference, true, Out.NonFinitePixels), Tst = Interleave(Test, true, Out.NonFinitePixels);
    TArray<float> Scratch;
    Scratch.SetNumUninitialized(int64(McpFlipKernel::LdrScratchFloats(Size.X, Size.Y)));
    Out.Size = Size;
    Out.PixelsPerDegree = PixelsPerDegree;
    Out.Error.SetNumUninitialized(Size.X * Size.Y);
    McpFlipKernel::Ldr(Ref.GetData(), Tst.GetData(), Size.X, Size.Y, PixelsPerDegree, Out.Error.GetData(), Scratch.GetData(), FParallelRows());
    Out.Stats = Summarize(Out.Error);
    return true;
}

bool Hdr(const TArray<FLinearColor>& Reference, const TArray<FLinearColor>& Test, const FIntPoint& Size, double PixelsPerDegree,
         const FHdrOptions& Options, FResult& Out, FString& OutError)
{
    if (!CheckInputs(Reference, Test, Size, PixelsPerDegree, OutError))
    {
        return false;
    }
    if (Options.StartExposure.IsSet() != Options.StopExposure.IsSet())
    {
        OutError = TEXT("give both startExposure and stopExposure, or neither");
        return false;
    }
    if (Options.StartExposure.IsSet() && Options.StartExposure.GetValue() > Options.StopExposure.GetValue())
    {
        OutError = TEXT("startExposure must not be above stopExposure");
        return false;
    }
    Out = FResult();
    const TArray<float> Ref = Interleave(Reference, false, Out.NonFinitePixels), Tst = Interleave(Test, false, Out.NonFinitePixels);
    TArray<float> Scratch;
    Scratch.SetNumUninitialized(int64(McpFlipKernel::HdrScratchFloats(Size.X, Size.Y)));
    Out.Size = Size;
    Out.PixelsPerDegree = PixelsPerDegree;
    Out.bHdr = true;
    Out.Tone = Options.Tone;
    const McpFlipKernel::ETone Tone = KernelTone(Options.Tone);
    double Start = 0.0, Stop = 0.0;
    if (Options.StartExposure.IsSet())
    {
        Start = Options.StartExposure.GetValue();
        Stop = Options.StopExposure.GetValue();
    }
    else if (!McpFlipKernel::ExposureRange(Ref.GetData(), size_t(Size.X) * Size.Y, Tone, Scratch.GetData(), Start, Stop))
    {
        Start = Stop = 0.0; // a black reference: no exposure brings anything up, one exposure judges it
    }
    Out.StartExposure = Start;
    Out.StopExposure = Stop;
    Out.NumExposures = Options.NumExposures.IsSet() ? FMath::Clamp(Options.NumExposures.GetValue(), 1, 64) : McpFlipKernel::ExposureCount(Start, Stop);
    Out.Error.SetNumUninitialized(Size.X * Size.Y);
    Out.Exposure.SetNumUninitialized(Size.X * Size.Y);
    McpFlipKernel::Hdr(Ref.GetData(), Tst.GetData(), Size.X, Size.Y, PixelsPerDegree, Tone, Start, Stop, Out.NumExposures,
                       Out.Error.GetData(), Out.Exposure.GetData(), Scratch.GetData(), FParallelRows());
    Out.Stats = Summarize(Out.Error);
    return true;
}

} // namespace McpFlip
