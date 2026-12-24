// Copyright (c) 2025 EngineWire Contributors
#include "Foundation/Image/McpFlip.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlipTest, "EngineWire.Foundation.Image.Flip",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A 48x32 pattern with hard edges in every channel, and the same pattern with an 8x8 red square at (12, 8).
void MakePair(TArray<FLinearColor>& OutReference, TArray<FLinearColor>& OutTest, bool bLinear)
{
    const int32 W = 48;
    const int32 H = 32;
    OutReference.SetNum(W * H);
    OutTest.SetNum(W * H);
    for (int32 Y = 0; Y < H; ++Y)
    {
        for (int32 X = 0; X < W; ++X)
        {
            FLinearColor C(((X * 7 + Y * 3) % 32) / 31.0f, ((X * Y) % 17) / 16.0f, ((X + 2 * Y) % 23) / 22.0f, 1.0f);
            FLinearColor T = (X >= 12 && X < 20 && Y >= 8 && Y < 16) ? FLinearColor(1.0f, 0.0f, 0.0f, 1.0f) : C;
            if (bLinear)
            {
                // The HDR pair: display values raised to 2.2 and scaled by 4, as the reference script builds it.
                auto Lin = [](const FLinearColor& V) {
                    return FLinearColor(FMath::Pow(V.R, 2.2f) * 4.0f, FMath::Pow(V.G, 2.2f) * 4.0f, FMath::Pow(V.B, 2.2f) * 4.0f, 1.0f);
                };
                C = Lin(C);
                T = Lin(T);
            }
            OutReference[Y * W + X] = C;
            OutTest[Y * W + X] = T;
        }
    }
}
} // namespace

// Known answers from NVIDIA's flip-evaluator for the same pair (the script that makes them is kept with the FLIP
// verification material): the mean and two pixels, LDR and HDR (ACES, two exposures), at two viewing distances.
bool FMcpFlipTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FIntPoint Size(48, 32);
    TestTrue(TEXT("the reference display is 67.02 pixels per degree"),
             FMath::IsNearlyEqual(McpFlip::PixelsPerDegreeFromMonitor(), 67.02, 0.01));
    TestTrue(TEXT("1920 pixels across 90 degrees is about 1920 / (2 tan 45) / (180 / pi) per degree at the centre"),
             FMath::IsNearlyEqual(McpFlip::PixelsPerDegreeFromFov(1920, 90.0), 960.0 * PI / 180.0, 0.01));

    TArray<FLinearColor> Reference, Test;
    MakePair(Reference, Test, false);
    FString Error;
    {
        McpFlip::FResult Same;
        TestTrue(TEXT("identical images compare"), McpFlip::Ldr(Reference, Reference, Size, 67.02, Same, Error));
        TestTrue(TEXT("identical images differ by nothing"), Same.Stats.Max == 0.0 && Same.Stats.Mean == 0.0);
    }
    struct FKnown
    {
        bool bHdr;
        double Ppd;
        double Mean;
        double Max;
        double AtSquare; // the pixel (15, 11)
    };
    static const FKnown Known[] = {
        {false, 67.02, 0.067294, 0.963978, 0.961193},
        {false, 20.0, 0.046768, 0.989424, 0.979755},
        {true, 67.02, 0.083869, 0.979521, 0.978681},
        {true, 20.0, 0.051598, 0.991031, 0.985954},
    };
    for (const FKnown& K : Known)
    {
        TArray<FLinearColor> R, T;
        MakePair(R, T, K.bHdr);
        McpFlip::FResult Out;
        const bool bOk = K.bHdr ? McpFlip::Hdr(R, T, Size, K.Ppd, McpFlip::FHdrOptions(), Out, Error)
                                : McpFlip::Ldr(R, T, Size, K.Ppd, Out, Error);
        const FString What = FString::Printf(TEXT("%s at %.2f ppd"), K.bHdr ? TEXT("HDR") : TEXT("LDR"), K.Ppd);
        if (!TestTrue(What + TEXT(" compares: ") + Error, bOk))
        {
            continue;
        }
        TestTrue(FString::Printf(TEXT("%s mean %.6f, flip-evaluator %.6f"), *What, Out.Stats.Mean, K.Mean),
                 FMath::Abs(Out.Stats.Mean - K.Mean) < 1e-4);
        TestTrue(FString::Printf(TEXT("%s max %.6f, flip-evaluator %.6f"), *What, Out.Stats.Max, K.Max), FMath::Abs(Out.Stats.Max - K.Max) < 2e-4);
        const double AtSquare = Out.Error[11 * Size.X + 15];
        TestTrue(FString::Printf(TEXT("%s at (15, 11) %.6f, flip-evaluator %.6f"), *What, AtSquare, K.AtSquare),
                 FMath::Abs(AtSquare - K.AtSquare) < 2e-4);
        TestTrue(FString::Printf(TEXT("%s far from the square is 0"), *What), Out.Error[28 * Size.X + 40] < 1e-6f);
        if (K.bHdr)
        {
            TestTrue(TEXT("HDR exposures run from the reference's -0.8434 to 1.1481 in two steps"),
                     FMath::Abs(Out.StartExposure + 0.84345) < 1e-4 && FMath::Abs(Out.StopExposure - 1.14812) < 1e-4 && Out.NumExposures == 2);
        }
        else if (K.Ppd > 60.0)
        {
            const TArray<McpFlip::FRegion> Regions = McpFlip::Regions(Out.Error, Size, 0.5f);
            if (TestTrue(TEXT("one region stands out above 0.5"), Regions.Num() >= 1))
            {
                const McpFlip::FRegion& Top = Regions[0];
                TestTrue(FString::Printf(TEXT("the largest region (%d,%d)-(%d,%d) covers the square"), Top.Box.Min.X, Top.Box.Min.Y,
                                         Top.Box.Max.X, Top.Box.Max.Y),
                         Top.Box.Min.X <= 12 && Top.Box.Min.Y <= 8 && Top.Box.Max.X >= 20 && Top.Box.Max.Y >= 16);
                TestTrue(TEXT("its peak is in the square"), Top.Peak.X >= 12 && Top.Peak.X < 20 && Top.Peak.Y >= 8 && Top.Peak.Y < 16);
            }
            TestTrue(TEXT("the weighted median sits in the error mass, above the plain mean"), Out.Stats.WeightedMedian > Out.Stats.Mean);
        }
    }
    {
        // A renderer can write a value that is not a number: it reads as black and is counted, and the result stays a number.
        TArray<FLinearColor> Broken = Reference;
        Broken[5].R = std::numeric_limits<float>::quiet_NaN();
        Broken[6].G = std::numeric_limits<float>::infinity();
        McpFlip::FResult Out;
        TestTrue(TEXT("a frame holding NaN compares"), McpFlip::Ldr(Reference, Broken, Size, 67.02, Out, Error));
        TestEqual(TEXT("both pixels are counted"), Out.NonFinitePixels, 2);
        TestTrue(TEXT("the mean is a number"), FMath::IsFinite(Out.Stats.Mean));
        McpFlip::FResult HdrOut;
        TestTrue(TEXT("and as HDR"), McpFlip::Hdr(Broken, Reference, Size, 67.02, McpFlip::FHdrOptions(), HdrOut, Error) &&
                                         FMath::IsFinite(HdrOut.Stats.Mean) && HdrOut.NonFinitePixels == 2);
    }
    {
        McpFlip::FResult Out;
        TArray<FLinearColor> Short = Test;
        Short.Pop();
        TestFalse(TEXT("images of different sizes are refused"), McpFlip::Ldr(Reference, Short, Size, 67.02, Out, Error));
        TestFalse(TEXT("0 pixels per degree is refused"), McpFlip::Ldr(Reference, Test, Size, 0.0, Out, Error));
    }
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlipCoarseTest, "EngineWire.Foundation.Image.FlipCoarse",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A small image seen large, under one pixel per degree (a 32 pixel wide frame filling the reference display is 0.56):
// the feature kernels are narrower than a pixel there and still compare, to their finite-difference limit.
bool FMcpFlipCoarseTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FIntPoint Size(32, 18);
    TArray<FLinearColor> Ramp, Edge, Black;
    for (int32 P = 0; P < Size.X * Size.Y; ++P)
    {
        const float L = float(P % Size.X) / float(Size.X - 1);
        Ramp.Add(FLinearColor(L, L, L, 1.0f));
        Edge.Add(P % Size.X < Size.X / 2 ? FLinearColor(0.2f, 0.2f, 0.2f, 1.0f) : FLinearColor(0.8f, 0.8f, 0.8f, 1.0f));
        Black.Add(FLinearColor::Black);
    }
    FString Error;
    for (const double Ppd : {0.3, 0.558, 0.9})
    {
        McpFlip::FResult Same, Apart, Edges;
        TestTrue(FString::Printf(TEXT("identical images compare at %.3f pixels per degree"), Ppd), McpFlip::Ldr(Ramp, Ramp, Size, Ppd, Same, Error));
        TestTrue(FString::Printf(TEXT("identical images differ by nothing at %.3f (mean %f)"), Ppd, Same.Stats.Mean), Same.Stats.Mean == 0.0);
        TestTrue(FString::Printf(TEXT("a ramp and black compare at %.3f"), Ppd), McpFlip::Ldr(Ramp, Black, Size, Ppd, Apart, Error));
        TestTrue(FString::Printf(TEXT("a ramp and black differ, by a number, at %.3f (mean %f)"), Ppd, Apart.Stats.Mean),
                 FMath::IsFinite(Apart.Stats.Mean) && Apart.Stats.Mean > 0.1);
        TestTrue(FString::Printf(TEXT("a hard edge and a ramp compare at %.3f"), Ppd), McpFlip::Ldr(Edge, Ramp, Size, Ppd, Edges, Error));
        TestTrue(FString::Printf(TEXT("their difference is a number at %.3f (mean %f)"), Ppd, Edges.Stats.Mean),
                 FMath::IsFinite(Edges.Stats.Mean) && Edges.Stats.Mean > 0.0 && Edges.Stats.Mean < 1.0);
    }
    return true;
}
#endif
