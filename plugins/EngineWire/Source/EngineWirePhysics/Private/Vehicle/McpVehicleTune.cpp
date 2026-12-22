// Copyright (c) 2025 EngineWire Contributors
//
// compile_vehicle's tuning (McpVehicleTune.h).

#include "Vehicle/McpVehicleTune.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"
#include "Vehicle/McpVehicleAudit.h"

namespace McpVehicle
{
void AxleLimits(const FVehicle& V, double& OutFrontG, double& OutRearG)
{
    double Capacity[2] = {0.0, 0.0}, X[2] = {0.0, 0.0};
    int32 Count[2] = {0, 0};
    for (const FWheel& W : V.Wheels)
    {
        const double Load = W.Resting + (W.Static - W.Resting) * W.LoadRatio;
        // a graph's force tops out at its highest sample, whatever the grip
        double Peak = HUGE_VAL;
        for (const double Y : W.Graph.Y)
        {
            Peak = Peak == HUGE_VAL ? Y : FMath::Max(Peak, Y);
        }
        Capacity[W.Axle] += FMath::Min(Peak, Load * V.Surface * W.Friction);
        X[W.Axle] += W.X, ++Count[W.Axle];
    }
    OutFrontG = OutRearG = 0.0;
    if (!Count[0] || !Count[1])
    {
        return;
    }
    const double A = X[0] / Count[0], B = -X[1] / Count[1];
    // in a steady turn the front axle carries m a b / L of the lateral force, the rear m a a / L
    const double Weight = V.Mass * V.Gravity;
    OutFrontG = Capacity[0] / (Weight * B / (A + B));
    OutRearG = Capacity[1] / (Weight * A / (A + B));
}

namespace
{
/** Friction passes before a tuning whose limits do not settle on what was asked refuses. */
constexpr int32 MaxFrictionPasses = 24;
/** How near the asked limits each axle's limit, read from the graphs as written, must come (relative). */
constexpr double LimitTolerance = 1e-6;

/** One wheel with a tuning's stiffness and friction scales on it, a graph over its slip range times Span. */
void ScaleTunedWheel(FWheel& W, double Stiffness, double Friction, double Span)
{
    W.Friction *= Friction;
    if (W.Graph.IsEmpty())
    {
        W.Stiffness *= Stiffness;
        return;
    }
    if (W.bTyre)
    {
        // a Magic Formula's peak D moves with the friction and its stiffness factor B with the stiffness over it, so
        // the cornering stiffness B C D moves with the stiffness alone
        W.Tyre.D *= Friction, W.Tyre.B *= Stiffness / Friction;
    }
    else
    {
        // a read graph the same way: its force times the friction at its slip axis stretched by the stiffness over it,
        // sampled once from the graph as read (GraphValues, SlipForce's own scale: the tuning sees the graph written)
        W.Read = W.Read.IsEmpty() ? W.Graph : W.Read;
        W.ReadForce *= Friction, W.ReadStretch *= Stiffness / Friction;
    }
    if (Span > 1.0)
    {
        W.Graph.X = ChaosSamplePoints(GraphSpanDeg(W.Graph.X.Last() * Span));
    }
    W.Graph.Y = GraphValues(W, W.Graph.X, 1.0);
}

/** The front and rear cornering stiffness scales that give the understeer gradient at U, keeping their mean, on the car
 *  with Out's friction scales and graph spans: into Out (with its iterations), or false with Out.Why. */
bool FitBalance(const FCar& Car, const FTuneTargets& Targets, FTuning& Out)
{
    const double U = Targets.Speed;
    FTuning Grip = Out;
    Grip.FrontStiffness = Grip.RearStiffness = 1.0;
    const FCar Gripped = Tuned(Car, Grip);
    const FVehicle V = ModelAt(Gripped, U);
    const double L = V.Wheelbase();
    const TArray<double> Per = SteerPerRadian(Gripped, U);
    const FHandling Now = HandlingAt(V, U, Per);
    if (L <= 0.0 || Now.YawGain <= 0.0)
    {
        Out.Why = TEXT("the car does not turn into a steady yaw at that speed (no steering, or no stable turn)");
        return false;
    }
    // a steer for a tenth of a g, well inside every tyre's grip: the linear turn the gradient is defined on
    const double Gain = 1.0 / (L / U + FMath::DegreesToRadians(Targets.UndersteerDegPerG) * U / V.Gravity);
    if (Gain <= 0.0)
    {
        Out.Why = FString::Printf(TEXT("an understeer gradient of %g deg/g is past the critical speed at %.0f km/h: no stable turn has it"), Targets.UndersteerDegPerG, U * 0.036);
        return false;
    }
    const double Mean = 0.1 * V.Gravity / (U * Now.YawGain);
    TArray<double> Delta;
    for (const double Each : Per)
    {
        Delta.Add(Each * Mean);
    }
    const FSteady Start = SteadyTurn(V, U, Delta);
    if (!Start.bFound)
    {
        Out.Why = TEXT("no steady turn at a tenth of a g to start from");
        return false;
    }
    const double Target = Mean * Gain;
    const McpValidated::FTuneResult Fit = McpValidated::Tune(
        {{TEXT("front"), 1.0, 0.05, 20.0}, {TEXT("rear"), 1.0, 0.05, 20.0}, {TEXT("v"), Start.Lat, -1e5, 1e5}, {TEXT("r"), Start.Yaw, -50.0, 50.0}},
        [&](const TArray<FDual>& P, TArray<FDual>& R) {
            TArray<FDual> Scale, Steer;
            for (int32 I = 0; I < V.Wheels.Num(); ++I)
            {
                Scale.Add(V.Wheels[I].Axle == 0 ? P[0] : P[1]);
                Steer.Add(FDual(Delta[I]));
            }
            FDual DLat, DYaw;
            Rates<FDual>(V, U, P[2], P[3], Steer, DLat, DYaw, &Scale);
            // cm/s^2 and rad/s^2 times the wheelbase, the yaw rate as lateral acceleration in hundredths of a g
            R = {DLat * 0.01, DYaw * (L * 0.01), (P[3] - Target) * (U / V.Gravity * 100.0), (P[0] + P[1]) * 0.5 - 1.0};
        });
    Out.Iterations += Fit.Iterations;
    if (!Fit.bConverged || Fit.Cost > 1e-8)
    {
        Out.Why = FString::Printf(TEXT("no cornering stiffness balance gives %g deg/g at %.0f km/h while keeping the mean (cost %.3g)"), Targets.UndersteerDegPerG, U * 0.036, Fit.Cost);
        return false;
    }
    Out.FrontStiffness = Fit.Values[0], Out.RearStiffness = Fit.Values[1];
    return true;
}

/** Whether an axle has a wheel with a graph, whose slip range a tuning stretches. */
bool AxleHasGraph(const FCar& Car, int32 Axle)
{
    return Car.Model.Wheels.ContainsByPredicate([Axle](const FWheel& W) { return W.Axle == Axle && !W.Graph.IsEmpty(); });
}
} // namespace

FCar Tuned(const FCar& Car, const FTuning& Tuning)
{
    FCar Out = Car;
    for (FWheel& W : Out.Model.Wheels)
    {
        const bool bFront = W.Axle == 0;
        ScaleTunedWheel(W, bFront ? Tuning.FrontStiffness : Tuning.RearStiffness, bFront ? Tuning.FrontFriction : Tuning.RearFriction, bFront ? Tuning.FrontSpan : Tuning.RearSpan);
    }
    return Out;
}

FTuning TuneCar(const FCar& Car, const FTuneTargets& Targets)
{
    FTuning Out;
    const double U = Targets.Speed;
    // the grip first: each axle's limit (FrictionForceMultiplier, a graph's peak) moves with its friction scale
    double Front = 0.0, Rear = 0.0;
    AxleLimits(ModelAt(Car, U), Front, Rear);
    if (Front <= 0.0 || Rear <= 0.0)
    {
        Out.Why = TEXT("the car needs wheels on both axles");
        return Out;
    }
    const double WantFront = Targets.LimitG > 0.0 ? Targets.LimitG : Targets.FrontG > 0.0 ? Targets.FrontG : Front;
    const double RearHeld = Targets.LimitG > 0.0 ? 0.0 : Targets.RearG > 0.0 ? Targets.RearG : Rear;
    const double WantRear = FMath::Max(RearHeld, (1.0 + Targets.RearMargin) * WantFront);
    Out.FrontAskG = WantFront, Out.RearAskG = WantRear;
    Out.FrontFriction = WantFront / Front, Out.RearFriction = WantRear / Rear;
    const bool bGraph[2] = {AxleHasGraph(Car, 0), AxleHasGraph(Car, 1)};
    while (Out.Passes < MaxFrictionPasses)
    {
        ++Out.Passes;
        if (!FitBalance(Car, Targets, Out))
        {
            return Out;
        }
        // a graph's peak moves along the slip axis by the friction over the stiffness: its range is stretched as far
        // (2% over, so the next fit rarely needs more) and the balance fitted again on the graphs Chaos will sample
        const double FrontNeeds = Out.FrontFriction / Out.FrontStiffness, RearNeeds = Out.RearFriction / Out.RearStiffness;
        const bool bFrontShort = bGraph[0] && FrontNeeds > Out.FrontSpan, bRearShort = bGraph[1] && RearNeeds > Out.RearSpan;
        Out.FrontSpan = bFrontShort ? 1.02 * FrontNeeds : Out.FrontSpan, Out.RearSpan = bRearShort ? 1.02 * RearNeeds : Out.RearSpan;
        if (bFrontShort || bRearShort)
        {
            continue;
        }
        // each axle's limit as Chaos samples the graphs written, the friction scaled again until both are as asked
        AxleLimits(ModelAt(Tuned(Car, Out), U), Out.FrontLimitG, Out.RearLimitG);
        if (FMath::Abs(Out.FrontLimitG / WantFront - 1.0) <= LimitTolerance && FMath::Abs(Out.RearLimitG / WantRear - 1.0) <= LimitTolerance)
        {
            Out.bOk = true;
            return Out;
        }
        if (Out.FrontLimitG <= 0.0 || Out.RearLimitG <= 0.0)
        {
            break;
        }
        Out.FrontFriction *= WantFront / Out.FrontLimitG, Out.RearFriction *= WantRear / Out.RearLimitG;
    }
    Out.Why = FString::Printf(TEXT("no friction brings the front axle's grip limit to %.3f g and the rear's to %.3f g on the graphs as written (%d passes: %.3f g and %.3f g)"),
                              WantFront, WantRear, Out.Passes, Out.FrontLimitG, Out.RearLimitG);
    return Out;
}
} // namespace McpVehicle
