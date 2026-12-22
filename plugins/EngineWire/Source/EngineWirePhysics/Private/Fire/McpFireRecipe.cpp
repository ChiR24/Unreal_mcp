// Copyright (c) 2025 EngineWire Contributors
//
// The fire director as a behaviour recipe (McpBlueprintBehaviour::Author), plain engine nodes only (McpFireDirector.h):
//   BeginPlay: nothing when the level holds another build than the class (McpPhysicsDirector::AddBuildCheck); else
//     each weather axis drawn uniformly from the box; every fuel's state and every step's rate written by
//     McpFireModel.h's formulas over FExpr (McpFireExpr.h), so the game runs the very model the proof bounds (one loop
//     over the fuels, each fuel's coefficients read from FireFuelBed, so the graph does not grow with the fuels); each
//     step's end cell, half length and crossability from the cells' heights, as McpFireGrid.cpp's Connect has them;
//     every cell's instance unlit; the fire's start time.
//   Tick: the clock (game seconds since the start) to the look's collection; up to FireSweepsPerTick sweeps, while
//     one changed anything, over the cells whose arrival is due and not yet relaxed at its value: relaxed (each step to
//     a burnable cell is offered at the arrival plus half its length over each end's rate), and its instance lit at
//     its arrival; then each watched cell's arrival, once due, into FireWatch<i>.

#include "Fire/McpFireDirector.h"
#include "Fire/McpFireExpr.h"

namespace McpFire
{
namespace
{
using namespace McpRecipeSteps;
const FString RecipeCategory = TEXT("Fire");
const TCHAR* const IsmClass = TEXT("/Script/Engine.InstancedStaticMeshComponent");

FExpr Read(FWriter& W, const TCHAR* Var) { return FExpr(W, W.Get(Var)); }
FExpr ReadAt(FWriter& W, const TCHAR* Array, const FString& Index) { return FExpr(W, W.At(Array, Index)); }
void Store(FWriter& W, const TCHAR* Array, const FString& Index, const FString& Item)
{
    W.Call(TEXT("Array_Set"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}, {TEXT("Index"), Index}, {TEXT("Item"), Item}, {TEXT("bSizeToFit"), TEXT("true")}});
}
FString And(FWriter& W, const FString& A, const FString& B) { return W.Pure(TEXT("BooleanAND"), MathLib, {{TEXT("A"), A}, {TEXT("B"), B}}); }
void Light(FWriter& W, const FString& Cell, const FString& Value)
{
    W.Call(TEXT("SetCustomDataValue"), IsmClass,
           {{TEXT("self"), W.Get(Vars::Cells)}, {TEXT("InstanceIndex"), Cell}, {TEXT("CustomDataIndex"), TEXT("0")}, {TEXT("CustomDataValue"), Value}, {TEXT("bMarkRenderStateDirty"), TEXT("true")}});
}

// A fuel's FuelState coefficients in the director's FireFuelBed array, BedStride a fuel, in this order (C / F and B are
// the fuel's FireFuelCoverF and FireFuelB). A dead fuel's K1 is written as zero: its live term adds nothing.
enum EBedK : int32
{
    KMxDead, KDeadToLive, KK0, KK1, KXi, KWaf, KFd, KFl = KFd + 3, KFine = KFl + 2, KSd = KFine + 3, KSl = KSd + 3, BedStride = KSl + 2
};
void AddBed(const FFuelBed& Bed, TArray<double>& Out)
{
    const TFuelCoefficients<double> K = CoefficientsOf(Bed);
    Out.Append({K.MxDead, K.DeadToLive, K.K0, K.bLive ? K.K1 : 0.0, K.Xi, K.Waf, K.Fd[0], K.Fd[1], K.Fd[2], K.Fl[0], K.Fl[1], K.Fine[0], K.Fine[1],
                K.Fine[2], K.Sd[0], K.Sd[1], K.Sd[2], K.Sl[0], K.Sl[1]});
}

FSteps BeginSteps(const FGrid& G)
{
    FWriter W(TEXT("fb"), TEXT("$fire_begin.then"));
    McpPhysicsDirector::AddBuildCheck(W, Vars::Build,
                                      TEXT("Fire director: this level does not hold the fire grid its Blueprint was compiled for (that compile's level step was undone, "
                                           "or the level was not saved after it), so it burns nothing. Run compile_fire_spread again."));
    W.ForRange(TEXT("0"), FString::FromInt(AxisCount - 1), [&W](const FString& Axis) {
        Store(W, Vars::Drawn, Axis, W.Pure(TEXT("RandomFloatInRange"), MathLib, {{TEXT("Min"), W.At(Vars::Lo, Axis)}, {TEXT("Max"), W.At(Vars::Hi, Axis)}}));
    });
    for (int32 M = 0; M < 5; ++M)
    {
        W.Set(Vars::M[M], W.At(Vars::Drawn, FString::FromInt(M)));
    }
    W.Set(Vars::Wind, (ReadAt(W, Vars::Drawn, FString::FromInt(AxisWind)) * FtMinPerMs).Ref());
    W.Set(Vars::ToX, W.Pure(TEXT("DegCos"), MathLib, {{TEXT("A"), W.At(Vars::Drawn, FString::FromInt(AxisToward))}}));
    W.Set(Vars::ToY, W.Pure(TEXT("DegSin"), MathLib, {{TEXT("A"), W.At(Vars::Drawn, FString::FromInt(AxisToward))}}));
    W.ForRange(TEXT("0"), FString::FromInt(G.Beds.Num() - 1), [&W](const FString& F) {
        TWeather<FExpr> Weather;
        Weather.M1 = Read(W, Vars::M[0]), Weather.M10 = Read(W, Vars::M[1]), Weather.M100 = Read(W, Vars::M[2]), Weather.Herb = Read(W, Vars::M[3]), Weather.Woody = Read(W, Vars::M[4]);
        Weather.Wind = Read(W, Vars::Wind), Weather.ToX = Read(W, Vars::ToX), Weather.ToY = Read(W, Vars::ToY);
        const FString Base = W.Op(TEXT("Multiply_IntInt"), F, FString::FromInt(BedStride));
        auto K = [&W, &Base](int32 J) { return ReadAt(W, Vars::BedK, W.Op(TEXT("Add_IntInt"), Base, FString::FromInt(J))); };
        TFuelCoefficients<FExpr> C;
        C.MxDead = K(KMxDead), C.DeadToLive = K(KDeadToLive), C.K0 = K(KK0), C.K1 = K(KK1), C.Xi = K(KXi), C.Waf = K(KWaf);
        for (int32 J = 0; J < 3; ++J)
        {
            C.Fd[J] = K(KFd + J), C.Fine[J] = K(KFine + J), C.Sd[J] = K(KSd + J);
        }
        for (int32 J = 0; J < 2; ++J)
        {
            C.Fl[J] = K(KFl + J), C.Sl[J] = K(KSl + J);
        }
        C.CoverF = ReadAt(W, Vars::CoverF, F), C.B = ReadAt(W, Vars::FuelB, F);
        const TFuelState<FExpr> S = FuelStateOf(C, Weather);
        Store(W, Vars::R0, F, S.R0.Ref());
        Store(W, Vars::PhiCap, F, S.PhiCap.Ref());
        Store(W, Vars::Midflame, F, S.Midflame.Ref());
    });
    W.ForRange(TEXT("0"), FString::FromInt(G.Num() * Dirs - 1), [&W, &G](const FString& I) {
        const FString C = W.Op(TEXT("Divide_IntInt"), I, FString::FromInt(Dirs)), K = W.Op(TEXT("Percent_IntInt"), I, FString::FromInt(Dirs));
        const FString Nx = W.Get(Vars::Nx), Ny = W.Get(Vars::Ny);
        const FString Jx = W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Percent_IntInt"), C, Nx), W.At(Vars::StepX, K));
        const FString Jy = W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Divide_IntInt"), C, Nx), W.At(Vars::StepY, K));
        auto Inside = [&W](const FString& V, const FString& Count) {
            return W.Pure(TEXT("InRange_IntInt"), MathLib, {{TEXT("Value"), V}, {TEXT("Min"), TEXT("0")}, {TEXT("Max"), W.Op(TEXT("Subtract_IntInt"), Count, TEXT("1"))}, {TEXT("InclusiveMin"), TEXT("true")}, {TEXT("InclusiveMax"), TEXT("true")}});
        };
        const FString J = W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Multiply_IntInt"), Jy, Nx), Jx);
        const FString JSafe = W.Pure(TEXT("Clamp"), MathLib, {{TEXT("Value"), J}, {TEXT("Min"), TEXT("0")}, {TEXT("Max"), FString::FromInt(G.Num() - 1)}});
        const FString Fc = W.At(Vars::Fuel, C), Fj = W.At(Vars::Fuel, JSafe);
        const FExpr Rise = ReadAt(W, Vars::Z, JSafe) - ReadAt(W, Vars::Z, C);
        const FExpr Run = ReadAt(W, Vars::Run, K);
        const FString Gentle = W.Op(TEXT("LessEqual_DoubleDouble"), W.Pure(TEXT("Abs"), MathLib, {{TEXT("A"), Rise.Ref()}}), (Read(W, Vars::MaxSlope) * Run).Ref());
        const FString Burnable = And(W, W.Op(TEXT("GreaterEqual_IntInt"), Fc, TEXT("0")), W.Op(TEXT("GreaterEqual_IntInt"), Fj, TEXT("0")));
        const FString Valid = And(W, And(W, Inside(Jx, Nx), Inside(Jy, Ny)), And(W, Burnable, Gentle));
        Store(W, Vars::Nb, I, W.Pure(TEXT("SelectInt"), MathLib, {{TEXT("A"), J}, {TEXT("B"), TEXT("-1")}, {TEXT("bPickA"), Valid}}));
        Store(W, Vars::Half, I, (0.5 * FireSqrt(Run * Run + Rise * Rise) / CmPerFt).Ref());
        // the cell's own rate along the step's direction on its slope plane
        const FString Fs = W.Pure(TEXT("Max"), MathLib, {{TEXT("A"), Fc}, {TEXT("B"), TEXT("0")}});
        TFuelState<FExpr> S;
        S.R0 = ReadAt(W, Vars::R0, Fs), S.PhiCap = ReadAt(W, Vars::PhiCap, Fs), S.Midflame = ReadAt(W, Vars::Midflame, Fs);
        TGround<FExpr> Gr;
        Gr.Gx = ReadAt(W, Vars::Gx, C), Gr.Gy = ReadAt(W, Vars::Gy, C), Gr.PhiS = ReadAt(W, Vars::PhiS, C);
        Gr.Ux = ReadAt(W, Vars::Ux, C), Gr.Uy = ReadAt(W, Vars::Uy, C), Gr.Uz = ReadAt(W, Vars::Uz, C);
        const FExpr Sx = ReadAt(W, Vars::StepDx, K), Sy = ReadAt(W, Vars::StepDy, K);
        const FExpr Sz = Sx * Gr.Gx + Sy * Gr.Gy;
        const FExpr L = FireSqrt(Sx * Sx + Sy * Sy + Sz * Sz);
        const FExpr Rate = SpreadRate(S, ReadAt(W, Vars::FuelB, Fs), ReadAt(W, Vars::CoverF, Fs), ReadAt(W, Vars::InvB, Fs), ReadAt(W, Vars::FoverC, Fs), Read(W, Vars::ToX),
                                      Read(W, Vars::ToY), Gr, Sx / L, Sy / L, Sz / L);
        Store(W, Vars::Rate, I, Rate.Ref());
    });
    W.ForRange(TEXT("0"), FString::FromInt(G.Num() - 1), [&W](const FString& C) { Light(W, C, Num(Never)); });
    W.Set(Vars::Start, W.Pure(TEXT("GetGameTimeInSeconds"), StaticsLib, {{TEXT("WorldContextObject"), W.Self()}}));
    return W.S;
}

FSteps TickSteps(const FGrid& G, int32 Watches)
{
    FWriter W(TEXT("ft"), TEXT("$fire_tick.then"));
    const FExpr Clock = FExpr(W, W.Pure(TEXT("GetGameTimeInSeconds"), StaticsLib, {{TEXT("WorldContextObject"), W.Self()}})) - Read(W, Vars::Start);
    W.Set(Vars::Now, (Clock * Read(W, Vars::TimeScale)).Ref());
    W.Call(TEXT("SetScalarParameterValue"), TEXT("/Script/Engine.KismetMaterialLibrary"),
           {{TEXT("WorldContextObject"), W.Self()}, {TEXT("Collection"), W.Get(Vars::Clock)}, {TEXT("ParameterName"), Vars::ClockName}, {TEXT("ParameterValue"), Clock.Ref()}});
    W.Set(Vars::Changed, TEXT("true"));
    W.ForRange(TEXT("1"), W.Get(Vars::Sweeps), [&W, &G](const FString&) {
        W.If(W.Get(Vars::Changed));
        W.Set(Vars::Changed, TEXT("false"));
        W.ForRange(TEXT("0"), FString::FromInt(G.Num() - 1), [&W](const FString& C) {
            const FExpr A = ReadAt(W, Vars::Arrival, C);
            W.If(And(W, W.Op(TEXT("LessEqual_DoubleDouble"), A.Ref(), W.Get(Vars::Now)), W.Op(TEXT("NotEqual_DoubleDouble"), A.Ref(), W.At(Vars::Relaxed, C))));
            Store(W, Vars::Relaxed, C, A.Ref());
            Light(W, C, (A / Read(W, Vars::TimeScale)).Ref());
            W.ForRange(TEXT("0"), FString::FromInt(Dirs - 1), [&W, &C, &A](const FString& K) {
                const FString I = W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Multiply_IntInt"), C, FString::FromInt(Dirs)), K);
                const FString To = W.At(Vars::Nb, I);
                W.If(W.Op(TEXT("GreaterEqual_IntInt"), To, TEXT("0")));
                const FExpr Ra = ReadAt(W, Vars::Rate, I), Rb = ReadAt(W, Vars::Rate, W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Multiply_IntInt"), To, FString::FromInt(Dirs)), K));
                W.If(And(W, W.Op(TEXT("Greater_DoubleDouble"), Ra.Ref(), Num(NoRate)), W.Op(TEXT("Greater_DoubleDouble"), Rb.Ref(), Num(NoRate))));
                const FExpr Cand = A + ReadAt(W, Vars::Half, I) * (1.0 / Ra + 1.0 / Rb);
                W.If(W.Op(TEXT("Less_DoubleDouble"), Cand.Ref(), W.At(Vars::Arrival, To)));
                Store(W, Vars::Arrival, To, Cand.Ref());
                W.Set(Vars::Changed, TEXT("true"));
            });
        });
    });
    for (int32 Index = 0; Index < Watches; ++Index)
    {
        const FString A = W.At(Vars::Arrival, W.At(Vars::WatchCells, FString::FromInt(Index)));
        W.Set(FString::Printf(TEXT("%s%d"), Vars::WatchPrefix, Index),
              W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), A}, {TEXT("B"), TEXT("-1.0")}, {TEXT("bPickA"), W.Op(TEXT("LessEqual_DoubleDouble"), A, W.Get(Vars::Now))}}));
    }
    return W.S;
}

TSharedPtr<FJsonValue> RecipeHook(const TCHAR* Id, const TCHAR* Event)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("id"), Id);
    Out->SetStringField(TEXT("event"), Event);
    return MakeShared<FJsonValueObject>(Out);
}

TSharedPtr<FJsonValue> RecipeScalar(const TCHAR* Name, const TCHAR* Type, const FString& Default) { return Variable(Name, Type, Default, true, RecipeCategory); }
} // namespace

TSharedPtr<FJsonObject> DirectorRecipe(const FGrid& G, const FWeatherBox& Box, double TimeScale, const TArray<int32>& Watch)
{
    TArray<double> Lo, Hi, Zero, B, CoverF, InvB, FoverC, BedK, Z, Gx, Gy, PhiS, Ux, Uy, Uz, Arrival, Relaxed, Run, Dx, Dy;
    TArray<int32> Fuel, Sx, Sy;
    for (int32 A = 0; A < AxisCount; ++A)
    {
        Lo.Add(Box.Lo[A]), Hi.Add(Box.Hi[A]), Zero.Add(0.0);
    }
    for (const FFuelBed& Bed : G.Beds)
    {
        B.Add(Bed.B), CoverF.Add(Bed.C / Bed.F), InvB.Add(1.0 / Bed.B), FoverC.Add(Bed.F / Bed.C);
        AddBed(Bed, BedK);
    }
    TArray<double> FuelZero;
    FuelZero.Init(0.0, G.Beds.Num());
    for (int32 C = 0; C < G.Num(); ++C)
    {
        const TGround<double>& Gr = G.Ground[C];
        Fuel.Add(G.Fuel[C]), Z.Add(FMath::IsNaN(G.Z[C]) ? 0.0 : G.Z[C]);
        Gx.Add(Gr.Gx), Gy.Add(Gr.Gy), PhiS.Add(Gr.PhiS), Ux.Add(Gr.Ux), Uy.Add(Gr.Uy), Uz.Add(Gr.Uz);
        Arrival.Add(G.Ignitions.Contains(C) ? 0.0 : Never), Relaxed.Add(-1.0);
    }
    for (int32 K = 0; K < Dirs; ++K)
    {
        Sx.Add(StepX[K]), Sy.Add(StepY[K]), Dx.Add(StepX[K]), Dy.Add(StepY[K]);
        Run.Add(G.CellCm * FMath::Sqrt(double(StepX[K] * StepX[K] + StepY[K] * StepY[K])));
    }
    TArray<TSharedPtr<FJsonValue>> Variables = {
        Variable(Vars::Cells, FString(TEXT("Object:")) + IsmClass, FString(), true, RecipeCategory),
        Variable(Vars::Clock, TEXT("Object:/Script/Engine.MaterialParameterCollection"), FString(), true, RecipeCategory),
        RecipeScalar(Vars::TimeScale, TEXT("Double"), Num(TimeScale)), RecipeScalar(Vars::Nx, TEXT("Int"), FString::FromInt(G.Nx)), RecipeScalar(Vars::Ny, TEXT("Int"), FString::FromInt(G.Ny)),
        RecipeScalar(Vars::CellCm, TEXT("Double"), Num(G.CellCm)), RecipeScalar(Vars::MaxSlope, TEXT("Double"), Num(G.MaxSlope)), RecipeScalar(Vars::Sweeps, TEXT("Int"), TEXT("8")),
        Reals(Vars::Lo, Lo, RecipeCategory), Reals(Vars::Hi, Hi, RecipeCategory), Reals(Vars::Drawn, Zero, RecipeCategory),
        Ints(Vars::StepX, Sx, RecipeCategory), Ints(Vars::StepY, Sy, RecipeCategory), Reals(Vars::StepDx, Dx, RecipeCategory), Reals(Vars::StepDy, Dy, RecipeCategory), Reals(Vars::Run, Run, RecipeCategory),
        Reals(Vars::FuelB, B, RecipeCategory), Reals(Vars::CoverF, CoverF, RecipeCategory), Reals(Vars::InvB, InvB, RecipeCategory), Reals(Vars::FoverC, FoverC, RecipeCategory),
        Reals(Vars::BedK, BedK, RecipeCategory), Reals(Vars::R0, FuelZero, RecipeCategory), Reals(Vars::PhiCap, FuelZero, RecipeCategory), Reals(Vars::Midflame, FuelZero, RecipeCategory),
        Ints(Vars::Fuel, Fuel, RecipeCategory), Reals(Vars::Z, Z, RecipeCategory), Reals(Vars::Gx, Gx, RecipeCategory), Reals(Vars::Gy, Gy, RecipeCategory), Reals(Vars::PhiS, PhiS, RecipeCategory),
        Reals(Vars::Ux, Ux, RecipeCategory), Reals(Vars::Uy, Uy, RecipeCategory), Reals(Vars::Uz, Uz, RecipeCategory),
        Reals(Vars::Rate, {}, RecipeCategory), Reals(Vars::Half, {}, RecipeCategory), Ints(Vars::Nb, {}, RecipeCategory),
        Reals(Vars::Arrival, Arrival, RecipeCategory), Reals(Vars::Relaxed, Relaxed, RecipeCategory), Ints(Vars::WatchCells, Watch, RecipeCategory),
        RecipeScalar(Vars::Start, TEXT("Double"), TEXT("0.0")), RecipeScalar(Vars::Now, TEXT("Double"), TEXT("0.0")), RecipeScalar(Vars::Changed, TEXT("Bool"), TEXT("false")),
        RecipeScalar(Vars::Wind, TEXT("Double"), TEXT("0.0")), RecipeScalar(Vars::ToX, TEXT("Double"), TEXT("1.0")), RecipeScalar(Vars::ToY, TEXT("Double"), TEXT("0.0"))};
    for (const TCHAR* M : Vars::M)
    {
        Variables.Add(RecipeScalar(M, TEXT("Double"), TEXT("0.0")));
    }
    McpPhysicsDirector::AddBuildVariables(Variables, Vars::Build, RecipeCategory);
    for (int32 Index = 0; Index < Watch.Num(); ++Index)
    {
        Variables.Add(RecipeScalar(*FString::Printf(TEXT("%s%d"), Vars::WatchPrefix, Index), TEXT("Double"), TEXT("-1.0")));
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("description"), TEXT("Fire director: Rothermel surface fire spread over a fuel grid, burnt cell by cell by least travel time under a weather drawn from its box."));
    Out->SetStringField(TEXT("tag"), Tag);
    Out->SetArrayField(TEXT("variables"), Variables);
    Out->SetArrayField(TEXT("hooks"), {RecipeHook(TEXT("fire_begin"), TEXT("ReceiveBeginPlay")), RecipeHook(TEXT("fire_tick"), TEXT("ReceiveTick"))});
    TArray<TSharedPtr<FJsonValue>> Graph = BeginSteps(G).Out;
    Graph.Append(TickSteps(G, Watch.Num()).Out);
    Out->SetArrayField(TEXT("eventGraph"), Graph);
    return Out;
}
} // namespace McpFire
