// Copyright (c) 2025 EngineWire Contributors
#pragma once

// FLIP's spatial filters (McpFlipKernel.h): the contrast sensitivity functions, the separable row and column passes
// with the edge pixel repeated at the border, and the edge and point feature detectors.

#include "Foundation/Image/McpFlipColor.h"

#include <limits>

namespace McpFlipKernel
{
// One contrast sensitivity function: a1 sqrt(pi/b1) exp(-pi^2 d^2 / b1) + a2 sqrt(pi/b2) exp(-pi^2 d^2 / b2), d in
// degrees; achromatic, red-green, blue-yellow.
struct FCsf
{
    double A1, B1, A2, B2;
};
constexpr FCsf CsfAchromatic = {1.0, 0.0047, 0.0, 1e-5};
constexpr FCsf CsfRedGreen = {1.0, 0.0053, 0.0, 1e-5};
constexpr FCsf CsfBlueYellow = {34.1, 0.04, 13.5, 0.025};

/** The spatial filters' radius in pixels: three standard deviations of the widest Gaussian. */
inline int SpatialRadius(double Ppd)
{
    const double MaxB = 0.04; // the largest b of the three filters
    return int(std::ceil(3.0 * std::sqrt(MaxB / (2.0 * Pi * Pi)) * Ppd));
}

inline int FeatureRadius(double Ppd)
{
    return int(std::ceil(3.0 * 0.5 * FeatureWidthDegrees * Ppd));
}

constexpr int MaxRadius = 512; // kernels live on the stack; FLIP at 7600 pixels per degree would need more

/** Runs Body(Row) for every row in [0, Count) one after another; the engine passes one that spreads rows over threads
 *  (every row writes only its own pixels). */
struct FSequential
{
    template <typename TBody>
    void operator()(int Count, const TBody& Body) const
    {
        for (int Index = 0; Index < Count; ++Index)
        {
            Body(Index);
        }
    }
};

// Row pass (bRows) or column pass of a 1D kernel K[-R..R] (Kernel points at K[0]), the border repeating the edge.
template <typename TFor>
inline void Pass(const TFor& For, const float* Src, float* Dst, int W, int H, const double* Kernel, int R, bool bRows,
                 float Scale = 1.f, bool bAccumulate = false)
{
    For(H, [=](int Y) {
        for (int X = 0; X < W; ++X)
        {
            double Sum = 0.0;
            for (int I = -R; I <= R; ++I)
            {
                const int Sx = bRows ? std::min(std::max(X + I, 0), W - 1) : X;
                const int Sy = bRows ? Y : std::min(std::max(Y + I, 0), H - 1);
                Sum += Kernel[I] * double(Src[size_t(Sy) * W + Sx]);
            }
            float& Out = Dst[size_t(Y) * W + X];
            Out = bAccumulate ? Out + float(Sum) * Scale : float(Sum) * Scale;
        }
    });
}

// Src blurred by Csf into Dst (Tmp is scratch, both W*H).
template <typename TFor>
inline void CsfFilter(const TFor& For, const float* Src, float* Dst, float* Tmp, int W, int H, const FCsf& Csf, double Ppd, int R)
{
    double Terms[2][2 * MaxRadius + 1];
    const double Dx = 1.0 / Ppd;
    const double A[2] = {Csf.A1 * std::sqrt(Pi / Csf.B1), Csf.A2 * std::sqrt(Pi / Csf.B2)};
    const double B[2] = {Csf.B1, Csf.B2};
    double Total = 0.0;
    for (int T = 0; T < 2; ++T)
    {
        double Sum = 0.0;
        for (int I = -R; I <= R; ++I)
        {
            Terms[T][I + R] = std::exp(-Pi * Pi * (I * Dx) * (I * Dx) / B[T]);
            Sum += Terms[T][I + R];
        }
        Total += A[T] * Sum * Sum; // the 2D kernel's sum: each term is the outer product of its row with itself
    }
    bool bFirst = true;
    for (int T = 0; T < 2; ++T)
    {
        if (A[T] == 0.0)
        {
            continue;
        }
        Pass(For, Src, Tmp, W, H, Terms[T] + R, R, true);
        Pass(For, Tmp, Dst, W, H, Terms[T] + R, R, false, float(A[T] / Total), !bFirst);
        bFirst = false;
    }
}

// The edge (first derivative) and point (second derivative) filters of the feature pipeline: Deriv is the row factor
// with its positive and negative weights normalised as the 2D kernel's are, Gauss the column factor. Each sign's
// weights are taken relative to the largest of them (its logarithm subtracted before exp): a kernel narrower than a
// pixel (a small image seen large, under one pixel per degree) then keeps its limit, the central difference and the
// discrete Laplacian, where exp(-i^2 / 2 sd^2) would underflow and the normalisation divide 0 by 0.
inline void FeatureKernels(double Ppd, int R, bool bPoint, double* Deriv, double* Gauss)
{
    const double Sd = 0.5 * FeatureWidthDegrees * Ppd;
    double GaussSum = 0.0;
    double Log[2 * MaxRadius + 1];
    int Sign[2 * MaxRadius + 1]; // 0 positive, 1 negative, -1 zero
    double Largest[2] = {-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
    for (int I = -R; I <= R; ++I)
    {
        const double Exponent = -(double(I) * I) / (2.0 * Sd * Sd);
        Gauss[I + R] = std::exp(Exponent);
        GaussSum += Gauss[I + R];
        const double Factor = bPoint ? double(I) * I / (Sd * Sd) - 1.0 : -double(I);
        const int S = Factor > 0.0 ? 0 : Factor < 0.0 ? 1 : -1;
        Sign[I + R] = S;
        Log[I + R] = S < 0 ? 0.0 : std::log(std::abs(Factor)) + Exponent;
        if (S >= 0)
        {
            Largest[S] = std::max(Largest[S], Log[I + R]);
        }
    }
    double Sum[2] = {0.0, 0.0};
    for (int I = 0; I <= 2 * R; ++I)
    {
        Deriv[I] = Sign[I] < 0 ? 0.0 : std::exp(Log[I] - Largest[Sign[I]]);
        Sum[Sign[I] < 0 ? 0 : Sign[I]] += Deriv[I];
    }
    for (int I = 0; I <= 2 * R; ++I)
    {
        // 2D weights D(x) G(y): each sign's weights sum to 1 / GaussSum in the row, so to 1 in the 2D kernel.
        Deriv[I] = Sign[I] < 0 ? 0.0 : (Sign[I] == 0 ? 1.0 : -1.0) * Deriv[I] / (Sum[Sign[I]] * GaussSum);
    }
}

// The magnitude of the edge and of the point response of Y, into Edge and Point (Tmp1, Tmp2 scratch; all W*H).
template <typename TFor>
inline void Features(const TFor& For, const float* Y, float* Edge, float* Point, float* Tmp1, float* Tmp2, int W, int H, double Ppd)
{
    const int R = FeatureRadius(Ppd);
    double Deriv[2 * MaxRadius + 1], Gauss[2 * MaxRadius + 1];
    for (int Kind = 0; Kind < 2; ++Kind)
    {
        float* Out = Kind == 0 ? Edge : Point;
        FeatureKernels(Ppd, R, Kind == 1, Deriv, Gauss);
        Pass(For, Y, Tmp1, W, H, Deriv + R, R, true); // d/dx
        Pass(For, Tmp1, Out, W, H, Gauss + R, R, false);
        Pass(For, Y, Tmp1, W, H, Gauss + R, R, true); // d/dy
        Pass(For, Tmp1, Tmp2, W, H, Deriv + R, R, false);
        for (size_t I = 0, N = size_t(W) * H; I < N; ++I)
        {
            Out[I] = std::sqrt(Out[I] * Out[I] + Tmp2[I] * Tmp2[I]);
        }
    }
}

/** Floats of scratch Ldr needs for a W x H pair. */
inline size_t LdrScratchFloats(int W, int H)
{
    return size_t(W) * H * 14;
}

/** Floats of scratch Hdr needs for a W x H pair. */
inline size_t HdrScratchFloats(int W, int H)
{
    return LdrScratchFloats(W, H) + size_t(W) * H * 7;
}
} // namespace McpFlipKernel
