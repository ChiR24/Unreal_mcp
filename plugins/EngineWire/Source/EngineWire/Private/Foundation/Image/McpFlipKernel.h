// Copyright (c) 2025 EngineWire Contributors
#pragma once

// FLIP, the perceptual difference evaluator of Andersson, Nilsson, Akenine-Moller, Oskarsson, Astrom and Fairchild
// ("FLIP: A Difference Evaluator for Alternating Images", HPG 2020) and its HDR form (Andersson et al., "Visualizing
// Errors in Rendered High Dynamic Range Images", Eurographics 2021), written to the published algorithm and checked
// against NVIDIA's reference implementation (flip-evaluator).
//
// LDR-FLIP, per pixel:
//   colour pipeline: sRGB -> linear RGB -> XYZ -> YCxCz (opponent space); each channel blurred by its contrast
//   sensitivity function (achromatic, red-green and blue-yellow, sums of Gaussians in visual degrees); back to linear
//   RGB clamped to [0,1] -> CIELAB with the Hunt adjustment (a, b scaled by 0.01 L); HyAB distance between reference and
//   test, raised to qc = 0.7 and remapped so that pc = 0.4 of the largest distance (green to blue) maps to pt = 0.95.
//   feature pipeline: the achromatic channel (Y + 16) / 116 filtered with the first and second derivative of a Gaussian
//   of standard deviation 0.5 * 0.082 degrees (edges and points); the larger of the two magnitude differences, divided
//   by sqrt 2 and raised to qf = 0.5.
//   error = colour ^ (1 - feature), in [0, 1].
// HDR-FLIP: both images tone mapped (ACES, Hable or Reinhard) at exposures from start to stop, one stop apart at most;
// the start exposure maps the reference's largest luminance to 0.85, the stop exposure its median luminance; the error
// is the largest LDR-FLIP over the exposures (and the exposure map says which one).
//
// The filters are separable (each Gaussian splits into a row and a column pass; the derivative filters' positive and
// negative weights are normalised in their row factor, which gives exactly the 2D normalisation), and the border
// repeats the edge pixel, as the reference does. This header uses no engine type so the kernel can be compiled and
// compared with the reference outside the editor; McpFlip.h is the engine-facing API.
//
// The method's parts: McpFlipColor.h (colour pipeline and tone curves), McpFlipFilters.h (filters), McpFlipMagma.h (the
// error map's colours); this header puts them together into LDR-FLIP and HDR-FLIP.

#include "Foundation/Image/McpFlipColor.h"
#include "Foundation/Image/McpFlipFilters.h"
#include "Foundation/Image/McpFlipMagma.h"

namespace McpFlipKernel
{
/** LDR-FLIP of Test against Reference, both interleaved RGB (3 floats a pixel) display-encoded sRGB in [0,1] (values
 *  outside are clamped). OutError gets W*H errors in [0,1]. Ppd must be positive and at most MaxRadius allows
 *  (SpatialRadius(Ppd) <= MaxRadius). */
template <typename TFor = FSequential>
inline void Ldr(const float* Reference, const float* Test, int W, int H, double Ppd, float* OutError, float* Scratch,
                const TFor& For = TFor())
{
    const size_t N = size_t(W) * H;
    float* Opp[2] = {Scratch, Scratch + 3 * N};          // YCxCz planes of the reference and the test
    float* Filtered[2] = {Scratch + 6 * N, Scratch + 9 * N}; // their CSF-filtered planes, then Hunt Lab
    float* Tmp = Scratch + 12 * N;                       // two planes
    const float* Images[2] = {Reference, Test};
    for (int Image = 0; Image < 2; ++Image)
    {
        for (size_t I = 0; I < N; ++I)
        {
            float X, Y, Z;
            LinearRgbToXyz(SrgbToLinear(Clamp01(Images[Image][3 * I])), SrgbToLinear(Clamp01(Images[Image][3 * I + 1])),
                           SrgbToLinear(Clamp01(Images[Image][3 * I + 2])), X, Y, Z);
            XyzToYcxcz(X, Y, Z, Opp[Image][I], Opp[Image][N + I], Opp[Image][2 * N + I]);
        }
    }
    const int R = SpatialRadius(Ppd);
    const FCsf* Csfs[3] = {&CsfAchromatic, &CsfRedGreen, &CsfBlueYellow};
    for (int Image = 0; Image < 2; ++Image)
    {
        for (int Channel = 0; Channel < 3; ++Channel)
        {
            CsfFilter(For, Opp[Image] + Channel * N, Filtered[Image] + Channel * N, Tmp, W, H, *Csfs[Channel], Ppd, R);
        }
        float* P = Filtered[Image];
        for (size_t I = 0; I < N; ++I)
        {
            float X, Y, Z, Rr, G, B;
            YcxczToXyz(P[I], P[N + I], P[2 * N + I], X, Y, Z);
            XyzToLinearRgb(X, Y, Z, Rr, G, B);
            LinearRgbToHuntLab(Clamp01(Rr), Clamp01(G), Clamp01(B), P[I], P[N + I], P[2 * N + I]);
        }
    }
    const float CMax = MaxColorDistance();
    for (size_t I = 0; I < N; ++I)
    {
        const float* A = Filtered[0];
        const float* B = Filtered[1];
        OutError[I] = RedistributeColorError(std::pow(HyAB(A[I], A[N + I], A[2 * N + I], B[I], B[N + I], B[2 * N + I]), Qc), CMax);
    }
    // Feature pipeline on the unfiltered achromatic channel, normalised to [0,1]; the filtered planes are free now.
    for (int Image = 0; Image < 2; ++Image)
    {
        for (size_t I = 0; I < N; ++I)
        {
            Opp[Image][I] = (Opp[Image][I] + 16.f) / 116.f;
        }
        Features(For, Opp[Image], Filtered[Image], Filtered[Image] + N, Tmp, Tmp + N, W, H, Ppd);
    }
    for (size_t I = 0; I < N; ++I)
    {
        const float EdgeDiff = std::fabs(Filtered[0][I] - Filtered[1][I]);
        const float PointDiff = std::fabs(Filtered[0][N + I] - Filtered[1][N + I]);
        const float Feature = std::pow(std::max(EdgeDiff, PointDiff) / std::sqrt(2.f), Qf);
        OutError[I] = std::pow(OutError[I], 1.f - Feature);
    }
}

/** Start and stop exposure from the reference (linear, interleaved RGB): the start maps its largest luminance to 0.85
 *  through the tone curve, the stop its median luminance. Lum is N floats of scratch. Returns false when the image is
 *  black (no exposure shows anything); a median of 0 (more than half the pixels black) takes the smallest positive
 *  luminance instead. */
inline bool ExposureRange(const float* Reference, size_t N, ETone Tone, float* Lum, double& OutStart, double& OutStop)
{
    double K[6];
    ToneCoefficients(Tone, K);
    const double XMax = InverseTone(0.85, K), XMin = InverseTone(0.85, K);
    float Max = 0.f, MinPositive = 0.f;
    for (size_t I = 0; I < N; ++I)
    {
        Lum[I] = Luminance(std::max(Reference[3 * I], 0.f), std::max(Reference[3 * I + 1], 0.f), std::max(Reference[3 * I + 2], 0.f));
        Max = std::max(Max, Lum[I]);
        if (Lum[I] > 0.f && (MinPositive == 0.f || Lum[I] < MinPositive))
        {
            MinPositive = Lum[I];
        }
    }
    if (Max <= 0.f)
    {
        OutStart = OutStop = 0.0;
        return false;
    }
    std::nth_element(Lum, Lum + N / 2, Lum + N);
    const float Median = Lum[N / 2] > 0.f ? Lum[N / 2] : MinPositive; // the upper middle value, as the reference takes
    OutStart = std::log2(XMax / Max);
    OutStop = std::log2(XMin / Median);
    return true;
}

/** HDR-FLIP of Test against Reference, both interleaved linear RGB (negative and non-finite values count as 0).
 *  StartExposure/StopExposure/NumExposures as ExposureRange gives them unless bFixedRange; OutExposure (W*H, may be
 *  null) gets the index of the exposure whose error was the largest. */
template <typename TFor = FSequential>
inline void Hdr(const float* Reference, const float* Test, int W, int H, double Ppd, ETone Tone, double StartExposure,
                double StopExposure, int NumExposures, float* OutError, uint16_t* OutExposure, float* Scratch,
                const TFor& For = TFor())
{
    const size_t N = size_t(W) * H;
    float* RefLdr = Scratch + LdrScratchFloats(W, H);
    float* TestLdr = RefLdr + 3 * N;
    float* Each = TestLdr + 3 * N;
    double K[6];
    ToneCoefficients(Tone, K);
    NumExposures = std::max(NumExposures, 1);
    const double Step = NumExposures > 1 ? (StopExposure - StartExposure) / double(NumExposures - 1) : 0.0;
    for (size_t I = 0; I < N; ++I)
    {
        OutError[I] = 0.f;
        if (OutExposure)
        {
            OutExposure[I] = 0;
        }
    }
    for (int E = 0; E < NumExposures; ++E)
    {
        const float Scale = float(std::pow(2.0, StartExposure + E * Step));
        for (size_t I = 0; I < 3 * N; ++I)
        {
            const float R = std::isfinite(Reference[I]) ? std::max(Reference[I], 0.f) : 0.f;
            const float T = std::isfinite(Test[I]) ? std::max(Test[I], 0.f) : 0.f;
            RefLdr[I] = Scale * R;
            TestLdr[I] = Scale * T;
        }
        for (size_t P = 0; P < N; ++P)
        {
            for (float* Image : {RefLdr, TestLdr})
            {
                float* C = Image + 3 * P;
                if (Tone == ETone::Reinhard)
                {
                    // Reinhard on luminance: the colour divided by 1 + its luminance, which keeps its hue.
                    const float Over = 1.f + Luminance(C[0], C[1], C[2]);
                    C[0] = LinearToSrgb(Clamp01(C[0] / Over));
                    C[1] = LinearToSrgb(Clamp01(C[1] / Over));
                    C[2] = LinearToSrgb(Clamp01(C[2] / Over));
                }
                else
                {
                    C[0] = LinearToSrgb(ToneMap(C[0], K));
                    C[1] = LinearToSrgb(ToneMap(C[1], K));
                    C[2] = LinearToSrgb(ToneMap(C[2], K));
                }
            }
        }
        Ldr(RefLdr, TestLdr, W, H, Ppd, Each, Scratch, For);
        for (size_t I = 0; I < N; ++I)
        {
            if (Each[I] > OutError[I])
            {
                OutError[I] = Each[I];
                if (OutExposure)
                {
                    OutExposure[I] = uint16_t(E);
                }
            }
        }
    }
}

/** The number of exposures the reference uses for a range: one per stop, at least two. */
inline int ExposureCount(double Start, double Stop)
{
    return std::max(2, int(std::ceil(Stop - Start)));
}
} // namespace McpFlipKernel
