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
/** One wheel with a tuning's stiffness and friction scales on it. */
void ScaleTunedWheel(FWheel& W, double Stiffness, double Friction)
{
    W.Friction *= Friction;
    if (W.bTyre)
    {
        // a Magic Formula's peak D moves with the friction and its stiffness factor B with the stiffness over it, so
        // the cornering stiffness B C D moves with the stiffness alone
        W.Tyre.D *= Friction, W.Tyre.B *= Stiffness / Friction;
        W.Graph.Y = TyreGraph(W.Tyre, W.TyreLoad, W.Graph.X, 1.0);
    }
    else if (!W.Graph.IsEmpty())
    {
        // a read graph the same way, at Chaos's sample points: first its force times the friction over its slip axis
        // stretched by one over it (the peak moves with the friction, the slope at no slip stays), then its slip axis
        // stretched by the stiffness (SlipForce's own scale, so the tuning sees exactly the graph written)
        const TArray<double> Gripped = StretchedGraph(W.Graph, 1.0 / Friction);
        for (int32 K = 0; K < W.Graph.Y.Num(); ++K)
        {
            W.Graph.Y[K] = Friction * Gripped[K];
        }
        W.Graph.Y = StretchedGraph(W.Graph, Stiffness);
    }
    else
    {
        W.Stiffness *= Stiffness;
    }
}
} // namespace

FCar Tuned(const FCar& Car, const FTuning& Tuning)
{
    FCar Out = Car;
    for (FWheel& W : Out.Model.Wheels)
    {
        ScaleTunedWheel(W, W.Axle == 0 ? Tuning.FrontStiffness : Tuning.RearStiffness, W.Axle == 0 ? Tuning.FrontFriction : Tuning.RearFriction);
    }
    return Out;
}

FTuning TuneCar(const FCar& Car, const FTuneTargets& Targets)
{
    FTuning Out;
    const double U = Targets.Speed;
    // the grip first: each axle's limit (FrictionForceMultiplier, a graph's peak) moves with the friction and not with
    // the stiffness, up to where Chaos's samples of a reshaped graph fall, so the limits are read again once it is tuned
    double Front = 0.0, Rear = 0.0;
    AxleLimits(ModelAt(Car, U), Front, Rear);
    if (Front <= 0.0 || Rear <= 0.0)
    {
        Out.Why = TEXT("the car needs wheels on both axles");
        return Out;
    }
    Out.FrontFriction = Targets.LimitG > 0.0 ? Targets.LimitG / Front : 1.0;
    const double Needed = (1.0 + Targets.RearMargin) * Front * Out.FrontFriction / Rear;
    Out.RearFriction = Targets.LimitG > 0.0 ? Needed : FMath::Max(1.0, Needed);
    FTuning Grip;
    Grip.FrontFriction = Out.FrontFriction, Grip.RearFriction = Out.RearFriction;
    const FCar Gripped = Tuned(Car, Grip);
    const FVehicle V = ModelAt(Gripped, U);
    const double L = V.Wheelbase();
    const TArray<double> Per = SteerPerRadian(Gripped, U);
    const FHandling Now = HandlingAt(V, U, Per);
    if (L <= 0.0 || Now.YawGain <= 0.0)
    {
        Out.Why = TEXT("the car does not turn into a steady yaw at that speed (no steering, or no stable turn)");
        return Out;
    }
    // a steer for a tenth of a g, well inside every tyre's grip: the linear turn the gradient is defined on
    const double Gain = 1.0 / (L / U + FMath::DegreesToRadians(Targets.UndersteerDegPerG) * U / V.Gravity);
    if (Gain <= 0.0)
    {
        Out.Why = FString::Printf(TEXT("an understeer gradient of %g deg/g is past the critical speed at %.0f km/h: no stable turn has it"), Targets.UndersteerDegPerG, U * 0.036);
        return Out;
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
        return Out;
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
    Out.Iterations = Fit.Iterations;
    if (!Fit.bConverged || Fit.Cost > 1e-8)
    {
        Out.Why = FString::Printf(TEXT("no cornering stiffness balance gives %g deg/g at %.0f km/h while keeping the mean (cost %.3g)"), Targets.UndersteerDegPerG, U * 0.036, Fit.Cost);
        return Out;
    }
    Out.FrontStiffness = Fit.Values[0], Out.RearStiffness = Fit.Values[1];
    AxleLimits(ModelAt(Tuned(Car, Out), U), Out.FrontLimitG, Out.RearLimitG);
    Out.bOk = true;
    return Out;
}
} // namespace McpVehicle
