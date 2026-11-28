// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the fire model and its proof.
//   Rates: the 13 Anderson models at 1 h 6%, 10 h 7%, 100 h 8%, live 60% and 90%, under five winds and slopes, from
//   an independent reference written from Andrews (2018, RMRS-GTR-371)'s equations (no-wind rate, head rate in m/min
//   and length to width), to 1e-6.
//   Published: Anderson (1982, INT-GTR-122)'s rates of spread at 8% dead and 100% live moisture under a 5 mi/h midflame
//   wind (chains per hour): 11 of the 13 within 10%; models 5 and 7 (18 and 20 ch/h published) within 35%, as Albini's
//   1976 weights move them.
//   Intervals: every rate a random weather inside a random box gives lies inside the box's enclosure.
//   Proof: on a flat uniform grid with no wind the arrival along an axis is the distance over the no-wind rate, and
//   every sampled weather's arrivals lie inside the proven bounds.

#include "Fire/McpFire.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFireTest, "EngineWire.Physics.Fire", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FKnown
{
    int32 Model;
    double Mph, Slope, WindDeg, R0, Rmax, LW;
};
const FKnown Known[] = {
    {1, 0.0, 0, 0.0, 1.40369678, 1.40369678, 1}, {1, 5.0, 0, 0.0, 1.40369678, 31.47978653, 1.590064209}, {1, 0.0, 0.3, 0.0, 1.40369678, 6.601736519, 1.197204701},
    {1, 10.0, 0.3, 90.0, 1.40369678, 90.55579144, 2.32682819}, {1, 20.0, 0, 0.0, 1.40369678, 90.55579144, 2.32682819}, {2, 0.0, 0, 0.0, 0.8712948296, 0.8712948296, 
1},
    {2, 5.0, 0, 0.0, 0.8712948296, 13.64715717, 1.590064209}, {2, 0.0, 0.3, 0.0, 0.8712948296, 2.815444772, 1.159365771}, {2, 10.0, 0.3, 90.0, 0.8712948296, 
46.34973654, 2.782588355},
    {2, 20.0, 0, 0.0, 0.8712948296, 162.4657834, 8}, {3, 0.0, 0, 0.0, 1.511029933, 1.511029933, 1}, {3, 5.0, 0, 0.0, 1.511029933, 
39.49174406, 1.590064209},
    {3, 0.0, 0.3, 0.0, 1.511029933, 6.34942483, 1.086406536}, {3, 10.0, 0.3, 90.0, 1.511029933, 95.85465913, 2.784217471}, {3, 20.0, 0, 
0.0, 1.511029933, 235.2430834, 8},
    {4, 0.0, 0, 0.0, 1.973042703, 1.973042703, 1}, {4, 5.0, 0, 0.0, 1.973042703, 36.14640355, 1.590064209}, {4, 0.0, 0.3, 0.0, 
1.973042703, 6.94501251, 1.109541068},
    {4, 10.0, 0.3, 90.0, 1.973042703, 93.53842106, 2.784331295}, {4, 20.0, 0, 0.0, 1.973042703, 246.59335, 8}, {5, 0.0, 0, 
0.0, 0.5750316022, 0.5750316022, 1},
    {5, 5.0, 0, 0.0, 0.5750316022, 12.41075948, 1.590064209}, {5, 0.0, 0.3, 0.0, 0.5750316022, 2.219262919, 1.102735219}, {5, 
10.0, 0.3, 90.0, 0.5750316022, 31.73970844, 2.784200208},
    {5, 20.0, 0, 0.0, 0.5750316022, 82.40638117, 8}, {6, 0.0, 0, 0.0, 0.5795216631, 0.5795216631, 1}, {6, 
5.0, 0, 0.0, 0.5795216631, 11.34752992, 1.590064209},
    {6, 0.0, 0.3, 0.0, 0.5795216631, 2.086784252, 1.097031058}, {6, 10.0, 0.3, 90.0, 0.5795216631, 
27.89229812, 2.784646679}, {6, 20.0, 0, 0.0, 0.5795216631, 67.73046043, 8},
    {7, 0.0, 0, 0.0, 0.5542640299, 0.5542640299, 1}, {7, 5.0, 0, 0.0, 0.5542640299, 
11.77293793, 1.590064209}, {7, 0.0, 0.3, 0.0, 0.5542640299, 2.089002075, 1.095110063},
    {7, 10.0, 0.3, 90.0, 0.5542640299, 28.99085757, 2.784488843}, {7, 20.0, 
0, 0.0, 0.5542640299, 72.42411588, 8}, {8, 0.0, 0, 0.0, 0.07951022554, 0.07951022554, 1},
    {8, 5.0, 0, 0.0, 0.07951022554, 0.679878513, 1.590064209}, {8, 0.0, 
0.3, 0.0, 0.07951022554, 0.1818922234, 1.132127513}, {8, 10.0, 0.3, 90.0, 0.07951022554, 1.631909375, 2.61938266},
    {8, 20.0, 0, 0.0, 0.07951022554, 
1.631909375, 2.61938266}, {9, 0.0, 0, 0.0, 0.28049256, 0.28049256, 1}, {9, 5.0, 0, 0.0, 0.28049256, 2.933613638, 1.590064209},
    {9, 0.0, 0.3, 0.0, 0.28049256, 
0.6832135975, 1.147506005}, {9, 10.0, 0.3, 90.0, 0.28049256, 9.036493445, 2.782961076}, {9, 20.0, 0, 0.0, 0.28049256, 29.11648044, 8},
    {10, 0.0, 0, 0.0, 
0.3606995471, 0.3606995471, 1}, {10, 5.0, 0, 0.0, 0.3606995471, 3.879128092, 1.590064209}, {10, 0.0, 0.3, 0.0, 0.3606995471, 0.9395599474, 1.122073608},
    {10, 
10.0, 0.3, 90.0, 0.3606995471, 9.864062571, 2.785167836}, {10, 20.0, 0, 0.0, 0.3606995471, 25.93428396, 8}, {11, 0.0, 0, 0.0, 0.1892316716, 0.1892316716, 1},
    {11, 5.0, 0, 0.0, 0.1892316716, 2.052329126, 1.590064209}, {11, 0.0, 0.3, 0.0, 0.1892316716, 0.4968180446, 1.087253358}, {11, 10.0, 0.3, 90.0, 0.1892316716, 
4.341865022, 2.788686992},
    {11, 20.0, 0, 0.0, 0.1892316716, 9.3942007, 8}, {12, 0.0, 0, 0.0, 0.4596249087, 0.4596249087, 1}, {12, 5.0, 0, 0.0, 0.4596249087, 
4.460607856, 1.590064209},
    {12, 0.0, 0.3, 0.0, 0.4596249087, 1.149481465, 1.088334437}, {12, 10.0, 0.3, 90.0, 0.4596249087, 9.25961588, 2.789769027}, {12, 
20.0, 0, 0.0, 0.4596249087, 19.69588261, 8},
    {13, 0.0, 0, 0.0, 0.6174472496, 0.6174472496, 1}, {13, 5.0, 0, 0.0, 0.6174472496, 5.383507713, 1.590064209}, {13, 
0.0, 0.3, 0.0, 0.6174472496, 1.476244126, 1.093233424},
    {13, 10.0, 0.3, 90.0, 0.6174472496, 11.15847647, 2.790413933}, {13, 20.0, 0, 0.0, 0.6174472496, 
23.77614734, 8},
};

struct FHeadRate
{
    double R0 = 0.0, Rmax = 0.0, LW = 1.0;
};

/** Head rate (m/min) of Model under a midflame wind of Mph toward WindDeg, a slope rising along +X. */
FHeadRate HeadRate(int32 Model, double Mph, double Slope, double WindDeg, const double M[5])
{
    using namespace McpFire;
    FFuelBed Bed;
    FuelBed(Model, Bed);
    TWeather<double> W;
    W.M1 = M[0], W.M10 = M[1], W.M100 = M[2], W.Herb = M[3], W.Woody = M[4];
    W.Wind = Mph * 88.0 / Bed.Waf, W.ToX = FMath::Cos(FMath::DegreesToRadians(WindDeg)), W.ToY = FMath::Sin(FMath::DegreesToRadians(WindDeg));
    const TFuelState<double> S = FuelState(Bed, W);
    TGround<double> G;
    G.Gx = Slope, G.PhiS = Bed.PhiSCoef * Slope * Slope;
    const double Len = FMath::Sqrt(Slope * Slope + Slope * Slope * Slope * Slope);
    G.Ux = Len > 0.0 ? Slope / Len : 0.0, G.Uz = Len > 0.0 ? Slope * Slope / Len : 0.0;
    const THead<double> H = HeadOf(S, Bed.B, Bed.C / Bed.F, 1.0 / Bed.B, Bed.F / Bed.C, W.ToX, W.ToY, G);
    FHeadRate Out;
    Out.R0 = S.R0 * 0.3048, Out.Rmax = S.R0 * (1.0 + H.Phi) * 0.3048, Out.LW = 1.0 / FMath::Sqrt(FMath::Max(1e-12, 1.0 - H.Ecc * H.Ecc));
    return Out;
}

McpFire::FGrid FlatGrid(int32 Model, int32 N, double CellCm)
{
    McpFire::FGrid G;
    G.Nx = N, G.Ny = N, G.CellCm = CellCm;
    G.Beds.AddDefaulted();
    McpFire::FuelBed(Model, G.Beds[0]);
    G.Fuel.Init(0, N * N), G.Z.Init(0.0, N * N);
    G.Ignitions.Add((N / 2) * N + N / 2);
    McpFire::Connect(G);
    return G;
}
} // namespace

bool FMcpFireTest::RunTest(const FString& Parameters)
{
    using namespace McpFire;
    const double Std[5] = {0.06, 0.07, 0.08, 0.6, 0.9};
    for (const FKnown& K : Known)
    {
        const FHeadRate R = HeadRate(K.Model, K.Mph, K.Slope, K.WindDeg, Std);
        auto Near = [](double A, double B) { return FMath::Abs(A - B) <= 1e-6 * FMath::Max(1.0, FMath::Abs(B)); };
        TestTrue(FString::Printf(TEXT("FM%d at %g mi/h, slope %g: no-wind rate %.8g near %.8g"), K.Model, K.Mph, K.Slope, R.R0, K.R0), Near(R.R0, K.R0));
        TestTrue(FString::Printf(TEXT("FM%d at %g mi/h, slope %g: head rate %.8g near %.8g"), K.Model, K.Mph, K.Slope, R.Rmax, K.Rmax), Near(R.Rmax, K.Rmax));
        TestTrue(FString::Printf(TEXT("FM%d at %g mi/h, slope %g: length to width %.8g near %.8g"), K.Model, K.Mph, K.Slope, R.LW, K.LW), Near(R.LW, K.LW));
    }
    // Anderson 1982's published rates, ch/h (66 ft per chain)
    const double Published[13] = {78, 35, 104, 75, 18, 32, 20, 1.6, 7.5, 7.9, 6.0, 13.0, 13.5};
    const double Dry[5] = {0.08, 0.08, 0.08, 1.0, 1.0};
    int32 Within10 = 0;
    for (int32 Model = 1; Model <= 13; ++Model)
    {
        const double ChH = HeadRate(Model, 5.0, 0.0, 0.0, Dry).Rmax / 0.3048 * 60.0 / 66.0;
        const double Ratio = ChH / Published[Model - 1];
        Within10 += FMath::Abs(Ratio - 1.0) <= 0.1 ? 1 : 0;
        TestTrue(FString::Printf(TEXT("FM%d: %.3g ch/h against Anderson's %.3g"), Model, ChH, Published[Model - 1]), FMath::Abs(Ratio - 1.0) <= 0.35);
    }
    TestTrue(FString::Printf(TEXT("%d of 13 within 10%% of the published rates"), Within10), Within10 >= 11);

    // intervals enclose every point of their box
    FRandomStream Stream(2018);
    int32 Escapes = 0;
    for (int32 Trial = 0; Trial < 400; ++Trial)
    {
        const int32 Model = 1 + Trial % 13;
        FGrid G = FlatGrid(Model, 5, 300.0);
        for (int32 C = 0; C < G.Num(); ++C)
        {
            G.Z[C] = 40.0 * (C % 5) + 25.0 * Stream.GetFraction() * (C / 5);
        }
        Connect(G);
        FWeatherBox Box;
        for (int32 A = 0; A < AxisCount; ++A)
        {
            const double Lo = A <= AxisM100 ? 0.03 + 0.1 * Stream.GetFraction() : A <= AxisWoody ? 0.5 + Stream.GetFraction() : A == AxisWind ? 6.0 * Stream.GetFraction() : 360.0 * Stream.GetFraction();
            const double Span = A <= AxisM100 ? 0.03 : A <= AxisWoody ? 0.4 : A == AxisWind ? 3.0 : 60.0;
            Box.Lo[A] = Lo, Box.Hi[A] = Lo + Span * Stream.GetFraction();
        }
        TArray<double> Lo, Hi, Rate;
        BoxRates(G, BoxWeather(Box), Lo, Hi);
        double P[AxisCount];
        for (int32 A = 0; A < AxisCount; ++A)
        {
            P[A] = FMath::Lerp(Box.Lo[A], Box.Hi[A], Stream.GetFraction());
        }
        PointRates(G, PointWeather(P), Rate);
        for (int32 I = 0; I < Rate.Num(); ++I)
        {
            Escapes += Rate[I] < Lo[I] || Rate[I] > Hi[I] ? 1 : 0;
        }
    }
    TestEqual(TEXT("no point rate outside its box's enclosure"), Escapes, 0);

    // the flat calm grid: arrival along +X at ten cells is ten cells over the no-wind rate
    {
        const FGrid G = FlatGrid(1, 21, 100.0);
        FWeatherBox Box;
        TArray<double> Rate, T;
        PointRates(G, PointWeather(Box.Lo), Rate);
        Arrivals(G, Rate, ERound::Nearest, T);
        const double R0 = FuelState(G.Beds[0], PointWeather(Box.Lo)).R0;
        const double Expected = 10.0 * 100.0 / CmPerFt / R0;
        TestTrue(FString::Printf(TEXT("calm arrival %.6g min near %.6g"), T[10 * 21 + 20], Expected), FMath::Abs(T[10 * 21 + 20] - Expected) <= 1e-9 * Expected);
        Box.Hi[AxisM1] = 0.09, Box.Hi[AxisWind] = 3.0, Box.Lo[AxisToward] = -20.0, Box.Hi[AxisToward] = 20.0;
        const FBounds B = Prove(G, Box, {10 * 21 + 20, 20 * 21 + 10}, 16, 0.01, 40);
        TestEqual(TEXT("every sampled arrival inside the proof"), B.Outside, 0);
        TestTrue(TEXT("the downwind watch is bounded"), B.Hi[10 * 21 + 20] < Never && B.Lo[10 * 21 + 20] > 0.0);
        TestTrue(TEXT("and its samples fill part of the proven range"), B.SeenHi[10 * 21 + 20] > B.SeenLo[10 * 21 + 20]);
    }
    return true;
}
#endif
