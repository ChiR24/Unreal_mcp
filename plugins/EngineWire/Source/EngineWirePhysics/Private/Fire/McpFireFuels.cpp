// Copyright (c) 2025 EngineWire Contributors
//
// The 13 fuel models of Anderson (1982, INT-GTR-122; loadings as Albini 1976 tabulates them, in lb/ft^2) and what
// Rothermel's model makes of a bed before any weather (Andrews 2018, RMRS-GTR-371, ch. 3): the size classes' surface
// area weights f_ij and f_i, the net loading over Albini's FIREMOD size-class weights g_ij, packing ratio and its
// optimum, the optimum reaction velocity, the propagating flux ratio, the heat sink's weights, the wind and slope
// factors' constants and the unsheltered wind adjustment factor. Particle density 32 lb/ft^3, total mineral content
// 0.0555, effective 0.01, heat content 8000 Btu/lb throughout, as the standard models take them.

#include "Fire/McpFire.h"

namespace McpFire
{
namespace
{
struct FAnderson
{
    const TCHAR* Name;
    double DepthFt, MxDeadPct;
    double W[5];      // 1 h, 10 h, 100 h, live herbaceous, live woody (lb/ft^2): only model 2's live load is
                      // herbaceous (its grass); 4, 5, 7 and 10 carry shrub foliage, live woody (Anderson 1982)
    double Sigma[5];  // ft^2/ft^3
};

const FAnderson Anderson13[13] = {
    {TEXT("short grass"), 1.0, 12, {0.034, 0, 0, 0, 0}, {3500, 0, 0, 0, 0}},
    {TEXT("timber grass and understory"), 1.0, 15, {0.092, 0.046, 0.023, 0.023, 0}, {3000, 109, 30, 1500, 0}},
    {TEXT("tall grass"), 2.5, 25, {0.138, 0, 0, 0, 0}, {1500, 0, 0, 0, 0}},
    {TEXT("chaparral"), 6.0, 20, {0.23, 0.184, 0.092, 0, 0.23}, {2000, 109, 30, 0, 1500}},
    {TEXT("brush"), 2.0, 20, {0.046, 0.023, 0, 0, 0.092}, {2000, 109, 0, 0, 1500}},
    {TEXT("dormant brush, hardwood slash"), 2.5, 25, {0.069, 0.115, 0.092, 0, 0}, {1750, 109, 30, 0, 0}},
    {TEXT("southern rough"), 2.5, 40, {0.052, 0.086, 0.069, 0, 0.017}, {1750, 109, 30, 0, 1550}},
    {TEXT("closed timber litter"), 0.2, 30, {0.069, 0.046, 0.115, 0, 0}, {2000, 109, 30, 0, 0}},
    {TEXT("hardwood litter"), 0.2, 25, {0.134, 0.019, 0.007, 0, 0}, {2500, 109, 30, 0, 0}},
    {TEXT("timber litter and understory"), 1.0, 25, {0.138, 0.092, 0.23, 0, 0.092}, {2000, 109, 30, 0, 1500}},
    {TEXT("light logging slash"), 1.0, 15, {0.069, 0.207, 0.253, 0, 0}, {1500, 109, 30, 0, 0}},
    {TEXT("medium logging slash"), 2.3, 20, {0.184, 0.644, 0.759, 0, 0}, {1500, 109, 30, 0, 0}},
    {TEXT("heavy logging slash"), 3.0, 25, {0.322, 1.058, 1.288, 0, 0}, {1500, 109, 30, 0, 0}},
};

constexpr double ParticleDensity = 32.0, TotalMineral = 0.0555, EffectiveMineral = 0.01, HeatContent = 8000.0;

/** Albini's FIREMOD size class of a surface-area-to-volume ratio. */
int32 SizeClass(double Sigma) { return Sigma >= 1200 ? 1 : Sigma >= 192 ? 2 : Sigma >= 96 ? 3 : Sigma >= 48 ? 4 : Sigma >= 16 ? 5 : 6; }
} // namespace

bool FuelBed(int32 Number, FFuelBed& Out)
{
    if (Number < 1 || Number > 13)
    {
        return false;
    }
    const FAnderson& A = Anderson13[Number - 1];
    Out = FFuelBed();
    Out.Number = Number, Out.Name = A.Name, Out.DepthFt = A.DepthFt, Out.MxDead = A.MxDeadPct / 100.0;
    // the two categories: dead (classes 0..2) and live (3..4)
    const int32 First[2] = {0, 3}, Count[2] = {3, 2};
    double Area[5], CatArea[2] = {0.0, 0.0};
    for (int32 J = 0; J < 5; ++J)
    {
        Area[J] = A.W[J] * A.Sigma[J] / ParticleDensity;
        CatArea[J < 3 ? 0 : 1] += Area[J];
    }
    const double Total = CatArea[0] + CatArea[1];
    double F[5], Fi[2], Wn[2] = {0.0, 0.0}, SigmaCat[2] = {0.0, 0.0};
    for (int32 J = 0; J < 5; ++J)
    {
        const double Cat = CatArea[J < 3 ? 0 : 1];
        F[J] = Cat > 0.0 ? Area[J] / Cat : 0.0;
    }
    for (int32 I = 0; I < 2; ++I)
    {
        Fi[I] = CatArea[I] / Total;
        for (int32 J = First[I]; J < First[I] + Count[I]; ++J)
        {
            // g_ij: the summed f of the category's classes in the same FIREMOD size class
            double G = 0.0;
            for (int32 K = First[I]; K < First[I] + Count[I]; ++K)
            {
                G += SizeClass(A.Sigma[K]) == SizeClass(A.Sigma[J]) ? F[K] : 0.0;
            }
            Wn[I] += G * A.W[J] * (1.0 - TotalMineral);
            SigmaCat[I] += F[J] * A.Sigma[J];
        }
    }
    double Load = 0.0;
    for (const double W : A.W)
    {
        Load += W;
    }
    Out.SigmaPrime = Fi[0] * SigmaCat[0] + Fi[1] * SigmaCat[1];
    Out.Beta = Load / ParticleDensity / A.DepthFt;
    const double S = Out.SigmaPrime;
    Out.BetaOp = 3.348 * FMath::Pow(S, -0.8189);
    const double Ratio = Out.Beta / Out.BetaOp;
    const double AExp = 133.0 * FMath::Pow(S, -0.7913);
    const double GammaMax = FMath::Pow(S, 1.5) / (495.0 + 0.0594 * FMath::Pow(S, 1.5));
    const double GammaPrime = GammaMax * FMath::Pow(Ratio, AExp) * FMath::Exp(AExp * (1.0 - Ratio));
    const double EtaS = 0.174 * FMath::Pow(EffectiveMineral, -0.19);
    Out.K0 = GammaPrime * Wn[0] * HeatContent * EtaS;
    Out.K1 = GammaPrime * Wn[1] * HeatContent * EtaS;
    Out.bLive = CatArea[1] > 0.0;
    Out.Xi = FMath::Exp((0.792 + 0.681 * FMath::Sqrt(S)) * (Out.Beta + 0.1)) / (192.0 + 0.2595 * S);
    const double BulkDensity = Load / A.DepthFt;
    double FineDead = 0.0, FineLive = 0.0, FineEach[3];
    for (int32 J = 0; J < 5; ++J)
    {
        const double Eps = A.Sigma[J] > 0.0 ? FMath::Exp(-138.0 / A.Sigma[J]) : 0.0;
        const double Weight = BulkDensity * Fi[J < 3 ? 0 : 1] * F[J] * Eps;
        if (J < 3)
        {
            Out.Sd[J] = Weight, Out.Fd[J] = F[J];
            FineEach[J] = A.W[J] * Eps;
            FineDead += FineEach[J];
        }
        else
        {
            Out.Sl[J - 3] = Weight, Out.Fl[J - 3] = F[J];
            FineLive += A.Sigma[J] > 0.0 ? A.W[J] * FMath::Exp(-500.0 / A.Sigma[J]) : 0.0;
        }
    }
    for (int32 J = 0; J < 3; ++J)
    {
        Out.Fine[J] = FineDead > 0.0 ? FineEach[J] / FineDead : 0.0;
    }
    Out.DeadToLive = FineLive > 0.0 ? FineDead / FineLive : 0.0;
    Out.B = 0.02526 * FMath::Pow(S, 0.54);
    Out.C = 7.47 * FMath::Exp(-0.133 * FMath::Pow(S, 0.55));
    Out.E = 0.715 * FMath::Exp(-3.59e-4 * S);
    Out.F = FMath::Pow(Ratio, Out.E);
    Out.PhiSCoef = 5.275 * FMath::Pow(Out.Beta, -0.3);
    Out.Waf = 1.83 / FMath::Loge((20.0 + 0.36 * A.DepthFt) / (0.13 * A.DepthFt));
    return true;
}

FString FuelName(int32 Number) { return Number >= 1 && Number <= 13 ? FString(Anderson13[Number - 1].Name) : FString(TEXT("not burnable")); }
} // namespace McpFire
