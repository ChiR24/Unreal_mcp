// Copyright (c) 2025 EngineWire Contributors
#pragma once

// FLIP's colour side (McpFlipKernel.h): the constants of the method, pixels per degree, the colour space conversions,
// the HyAB distance and its redistribution, and the HDR tone curves. No engine type, so the kernel builds outside the
// editor for the comparison with NVIDIA's reference.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace McpFlipKernel
{
constexpr double Pi = 3.14159265358979323846;
constexpr float Qc = 0.7f, Qf = 0.5f, Pc = 0.4f, Pt = 0.95f;
constexpr float FeatureWidthDegrees = 0.082f;

enum class ETone : uint8_t
{
    Aces,
    Hable,
    Reinhard
};

/** Pixels per degree of visual angle for a viewer DistanceM metres from a display WidthM metres wide with WidthPx pixels
 *  across (the reference's default 0.7 m, 3840 px, 0.7 m gives 67.02). */
inline double PixelsPerDegreeFromMonitor(double DistanceM, double WidthPx, double WidthM)
{
    return DistanceM * (WidthPx / WidthM) * (Pi / 180.0);
}

/** Pixels per degree when the image is seen as the camera saw it: WidthPx pixels across a horizontal field of view of
 *  FovDegrees (a capture shown at its own field of view), measured at the centre of the image. */
inline double PixelsPerDegreeFromFov(double WidthPx, double FovDegrees)
{
    const double HalfTan = std::tan(FovDegrees * 0.5 * Pi / 180.0);
    // A pixel at the centre spans atan(2 tan(fov/2) / width) radians.
    return HalfTan > 0.0 ? (Pi / 180.0) / std::atan(2.0 * HalfTan / WidthPx) : 0.0;
}

inline float SrgbToLinear(float C)
{
    return C <= 0.04045f ? C / 12.92f : std::pow((C + 0.055f) / 1.055f, 2.4f);
}

inline float LinearToSrgb(float C)
{
    return C <= 0.0031308f ? C * 12.92f : 1.055f * std::pow(C, 1.0f / 2.4f) - 0.055f;
}

inline float Clamp01(float V)
{
    return V < 0.f ? 0.f : (V > 1.f ? 1.f : V);
}

// D65 white and its inverse, as the reference has them.
constexpr float WhiteX = 0.950428545f, WhiteY = 1.0f, WhiteZ = 1.088900371f;
constexpr float InvWhiteX = 1.052156925f, InvWhiteY = 1.0f, InvWhiteZ = 0.918357670f;

inline void LinearRgbToXyz(float R, float G, float B, float& X, float& Y, float& Z)
{
    X = float(10135552.0 / 24577794.0) * R + float(8788810.0 / 24577794.0) * G + float(4435075.0 / 24577794.0) * B;
    Y = float(2613072.0 / 12288897.0) * R + float(8788810.0 / 12288897.0) * G + float(887015.0 / 12288897.0) * B;
    Z = float(1425312.0 / 73733382.0) * R + float(8788810.0 / 73733382.0) * G + float(70074185.0 / 73733382.0) * B;
}

inline void XyzToLinearRgb(float X, float Y, float Z, float& R, float& G, float& B)
{
    R = 3.241003275f * X - 1.537398934f * Y - 0.498615861f * Z;
    G = -0.969224334f * X + 1.875930071f * Y + 0.041554224f * Z;
    B = 0.055639423f * X - 0.204011202f * Y + 1.057148933f * Z;
}

inline void XyzToYcxcz(float X, float Y, float Z, float& OY, float& OCx, float& OCz)
{
    X *= InvWhiteX;
    Y *= InvWhiteY;
    Z *= InvWhiteZ;
    OY = 116.f * Y - 16.f;
    OCx = 500.f * (X - Y);
    OCz = 200.f * (Y - Z);
}

inline void YcxczToXyz(float Y, float Cx, float Cz, float& X, float& OY, float& Z)
{
    const float Yy = (Y + 16.f) / 116.f;
    X = (Yy + Cx / 500.f) * WhiteX;
    OY = Yy * WhiteY;
    Z = (Yy - Cz / 200.f) * WhiteZ;
}

inline float LabF(float T)
{
    constexpr float Delta = 6.f / 29.f;
    constexpr float Limit = 0.008856451679f; // Delta^3
    return T > Limit ? std::cbrt(T) : T / (3.f * Delta * Delta) + 4.f / 29.f;
}

/** Linear RGB to CIELAB, then the Hunt adjustment (a and b scaled by 0.01 L). */
inline void LinearRgbToHuntLab(float R, float G, float B, float& L, float& A, float& Bb)
{
    float X, Y, Z;
    LinearRgbToXyz(R, G, B, X, Y, Z);
    const float Fx = LabF(X * InvWhiteX), Fy = LabF(Y * InvWhiteY), Fz = LabF(Z * InvWhiteZ);
    L = 116.f * Fy - 16.f;
    A = 0.01f * L * (500.f * (Fx - Fy));
    Bb = 0.01f * L * (200.f * (Fy - Fz));
}

inline float HyAB(float L1, float A1, float B1, float L2, float A2, float B2)
{
    return std::fabs(L1 - L2) + std::sqrt((A1 - A2) * (A1 - A2) + (B1 - B2) * (B1 - B2));
}

/** cmax: the HyAB distance between Hunt-adjusted green and blue, raised to qc. */
inline float MaxColorDistance()
{
    float L1, A1, B1, L2, A2, B2;
    LinearRgbToHuntLab(0.f, 1.f, 0.f, L1, A1, B1);
    LinearRgbToHuntLab(0.f, 0.f, 1.f, L2, A2, B2);
    return std::pow(HyAB(L1, A1, B1, L2, A2, B2), Qc);
}

inline float RedistributeColorError(float PowerHyab, float CMax)
{
    const float PcCmax = Pc * CMax;
    return PowerHyab < PcCmax ? (Pt / PcCmax) * PowerHyab : Pt + ((PowerHyab - PcCmax) / (CMax - PcCmax)) * (1.f - Pt);
}

/** The rational tone curve (k0 x^2 + k1 x + k2) / (k3 x^2 + k4 x + k5) of each tone mapper, with ACES's pre-exposure of
 *  0.6 and Hable's white point 11.2 and exposure bias 2 folded in, as the reference does. ACES and Hable map each
 *  channel through it; Reinhard's x / (1 + x) is the curve the exposure range is solved on, while the image itself is
 *  mapped on luminance (colour / (1 + luminance)), as the reference does. */
inline void ToneCoefficients(ETone Tone, double K[6])
{
    if (Tone == ETone::Reinhard)
    {
        const double R[6] = {0.0, 1.0, 0.0, 0.0, 1.0, 1.0};
        std::copy(R, R + 6, K);
    }
    else if (Tone == ETone::Hable)
    {
        const double A = 0.15, B = 0.50, C = 0.10, D = 0.20, E = 0.02, F = 0.30, W = 11.2;
        double K0 = A * F - A * E, K1 = C * B * F - B * E, K2 = 0.0, K3 = A * F, K4 = B * F, K5 = D * F * F;
        const double WhiteScale = (K3 * W * W + K4 * W + K5) / (K0 * W * W + K1 * W + K2);
        K[0] = 4.0 * K0 * WhiteScale;
        K[1] = 2.0 * K1 * WhiteScale;
        K[2] = K2 * WhiteScale;
        K[3] = 4.0 * K3;
        K[4] = 2.0 * K4;
        K[5] = K5;
    }
    else
    {
        const double Aces[6] = {0.6 * 0.6 * 2.51, 0.6 * 0.03, 0.0, 0.6 * 0.6 * 2.43, 0.6 * 0.59, 0.14};
        std::copy(Aces, Aces + 6, K);
    }
}

inline float ToneMap(float X, const double K[6])
{
    const double Xd = X;
    return Clamp01(float((K[0] * Xd * Xd + K[1] * Xd + K[2]) / (K[3] * Xd * Xd + K[4] * Xd + K[5])));
}

/** The input x the tone curve maps to T (the positive root of the curve's quadratic). */
inline double InverseTone(double T, const double K[6])
{
    if (K[0] == 0.0 && K[3] == 0.0) // Reinhard-like: linear over linear
    {
        return T * K[5] / (K[1] - T * K[4]);
    }
    const double C0 = (K[1] - K[4] * T) / (K[0] - K[3] * T);
    const double C1 = (K[2] - K[5] * T) / (K[0] - K[3] * T);
    return -0.5 * C0 + std::sqrt(C0 * C0 / 4.0 - C1);
}

inline float Luminance(float R, float G, float B)
{
    return 0.2126f * R + 0.7152f * G + 0.0722f * B;
}
} // namespace McpFlipKernel
