// Copyright (c) 2025 EngineWire Contributors
//
// The vehicle model over Taylor models, its steady turns and its linear handling (McpVehicle.h).

#include "Vehicle/McpVehicle.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"

namespace McpVehicle
{
using McpValidated::FInterval;

double FVehicle::Wheelbase() const
{
    double Front = 0.0, Rear = 0.0;
    int32 NumFront = 0, NumRear = 0;
    for (const FWheel& W : Wheels)
    {
        (W.Axle == 0 ? Front : Rear) += W.X;
        ++(W.Axle == 0 ? NumFront : NumRear);
    }
    return NumFront > 0 && NumRear > 0 ? Front / NumFront - Rear / NumRear : 0.0;
}

double InitialStiffness(const FWheel& W)
{
    return W.Graph.IsEmpty() ? W.Stiffness : (W.Graph.Y[1] - W.Graph.Y[0]) / W.Graph.Step() * (180.0 / UE_DOUBLE_PI);
}

namespace
{
/** A widened by every gap to B over the box: a model of whichever of A and B the true value is, point by point. */
FTaylorModel Between(const FTaylorModel& A, const FTaylorModel& B)
{
    const FInterval Gap = (B - A).Bound();
    return McpValidated::AddInterval(A, FInterval(FMath::Min(0.0, Gap.Lo), FMath::Max(0.0, Gap.Hi)));
}

/** min(A, B) over the box, keeping each side's dependence: with D = A - B over [l, h] holding 0,
 *  max(0, D) lies in lambda D + [0, mu] (lambda = h / (h - l), mu = -l h / (h - l): the chord over the hinge), so
 *  min(A, B) = A - max(0, D) lies in (1 - lambda) A + lambda B - [0, mu]. */
FTaylorModel MinOf(const FTaylorModel& A, const FTaylorModel& B)
{
    const FTaylorModel D = A - B;
    const FInterval Gap = D.Bound();
    if (Gap.Hi <= 0.0)
    {
        return A;
    }
    if (Gap.Lo >= 0.0)
    {
        return B;
    }
    const double Lambda = Gap.Hi / (Gap.Hi - Gap.Lo), Mu = -Gap.Lo * Gap.Hi / (Gap.Hi - Gap.Lo);
    return McpValidated::AddInterval(A - D * Lambda, FInterval(-McpValidated::Up(Mu), 0.0));
}

/** One wheel's lateral force over the box. Where the bounds decide Chaos's branch (slip or stopping force, inside the
 *  grip or clipped) it is that branch's model; where they do not, a relaxation that holds on either branch. */
FTaylorModel ForceModel(const FVehicle& V, const FWheel& W, const FTaylorModel& Vx, const FTaylorModel& Vy, const FTaylorModel& Load)
{
    const FInterval Bx = Vx.Bound(), By = Vy.Bound(), Bl = Load.Bound();
    if (Bl.Hi <= 0.0)
    {
        return Vx * 0.0; // off the ground over the whole box
    }
    if (Bx.Lo <= 0.0)
    {
        FTaylorModel Out = Vx * 0.0; // rolling backwards is outside the model
        Out.Rem = FInterval::Entire();
        return Out;
    }
    // Chaos's force is -sign(vy) min(min(slip, stopping), grip), times SideSlipModifier where the grip clips it
    const double Stop = 0.4 * V.Mass / V.Wheels.Num() / V.Dt;
    const FTaylorModel Grip = Load * (V.Surface * W.Friction);
    FTaylorModel Out;
    if (By.Lo > 0.05 || By.Hi < -0.05)
    {
        // one sign of sideways speed: on magnitudes
        const double Sign = By.Lo > 0.05 ? 1.0 : -1.0;
        const FTaylorModel Angle = McpValidated::Atan(Vy * Sign / Vx);
        const FTaylorModel Slip = W.Graph.IsEmpty() ? Angle * W.Stiffness : GraphModel(W.Graph, Angle * (180.0 / UE_DOUBLE_PI), false), Stopping = Vy * (Sign * Stop);
        const FTaylorModel Force = MinOf(Slip, Stopping);
        FTaylorModel Size = MinOf(Force, Grip);
        if (W.SideSlip != 1.0 && (Force - Grip).Bound().Hi > 0.0)
        {
            // clipped somewhere in the box: there the grip is scaled
            const FInterval Lost = (Grip * (1.0 - W.SideSlip)).Bound();
            Size = (Force - Grip).Bound().Lo > 0.0 ? Grip * W.SideSlip : McpValidated::AddInterval(Size, FInterval(FMath::Min(0.0, -Lost.Hi), FMath::Max(0.0, -Lost.Lo)));
        }
        Out = Size * -Sign;
    }
    else
    {
        // sideways speed of either sign: both forces are odd in vy, one smooth model each through vy = 0; atan(t) / t
        // lies in [1 - t^2 / 3, 1], so the slip force is the smaller in size where the stiffness is below the stopping
        // rate at the slowest vx, the stopping force where it is above it at the fastest
        // (a graph's force is at most its steepest slope times the slip angle where it starts from none)
        const FTaylorModel Angle = McpValidated::Atan(Vy / Vx);
        const FTaylorModel Slip = -(W.Graph.IsEmpty() ? Angle * W.Stiffness : GraphModel(W.Graph, Angle * (180.0 / UE_DOUBLE_PI), true)), Stopping = -(Vy * Stop);
        const double T = (Vy / Vx).Bound().Mag();
        const double Steepest = W.Graph.IsEmpty() ? W.Stiffness : W.Graph.MaxSlopeRad(), Offset = W.Graph.IsEmpty() ? 0.0 : FMath::Abs(W.Graph.Y[0]) + W.Graph.Slack();
        const bool bSlip = Offset == 0.0 && Steepest <= Stop * Bx.Lo, bStop = W.Graph.IsEmpty() && T < 1.0 && W.Stiffness * (1.0 - T * T / 3.0) >= Stop * Bx.Hi;
        Out = bSlip ? Slip : bStop ? Stopping : Between(Slip, Stopping);
        // Chaos gives no force below 0.05 cm/s of sideways speed: at most the force that speed would make
        const double Dead = FMath::Min(Offset + Steepest * 0.05 / Bx.Lo, Stop * 0.05);
        Out = McpValidated::AddInterval(Out, FInterval(-Dead, Dead));
        if (Out.Bound().Mag() >= Bl.Lo * V.Surface * W.Friction)
        {
            // the grip may clip a force whose sign the box does not fix: the clip is a clamp to [-grip, grip], two
            // hinges, each relaxed keeping its dependence
            Out = -MinOf(-MinOf(Out, Grip), Grip);
            if (W.SideSlip != 1.0)
            {
                // and where it clips, the grip is scaled: the force moves by no more than the grip times the change
                const double Lost = Grip.Bound().Mag() * FMath::Abs(1.0 - W.SideSlip);
                Out = McpValidated::AddInterval(Out, FInterval(-Lost, Lost));
            }
        }
    }
    if (Bl.Lo <= 0.0)
    {
        Out = Between(Out, Vx * 0.0); // it may lift
    }
    return Out;
}
} // namespace

void RatesModel(const FVehicle& V, double U, const FTaylorModel& Lat, const FTaylorModel& Yaw, const TArray<FTaylorModel>& Delta,
                FTaylorModel& OutLat, FTaylorModel& OutYaw)
{
    const FTaylorModel Ay = Yaw * U;
    FTaylorModel Fy = Lat * 0.0, Mz = Lat * 0.0;
    for (int32 I = 0; I < V.Wheels.Num(); ++I)
    {
        const FWheel& W = V.Wheels[I];
        const FTaylorModel Gx = U - Yaw * W.Y, Gy = Lat + Yaw * W.X;
        const FTaylorModel C = McpValidated::Cos(Delta[I]), S = McpValidated::Sin(Delta[I]);
        const FTaylorModel Vx = Gx * C + Gy * S, Vy = Gy * C - Gx * S;
        const FTaylorModel Load = W.Resting + (W.Static + Ay * W.Transfer - W.Resting) * W.LoadRatio;
        const FTaylorModel F = ForceModel(V, W, Vx, Vy, Load);
        const FTaylorModel Bx = -(F * S), By = F * C;
        Fy += By;
        Mz += By * W.X - Bx * W.Y;
    }
    OutLat = Fy / V.Mass - Yaw * U;
    OutYaw = Mz / V.Iz;
}

FSteady SteadyTurn(const FVehicle& V, double U, const TArray<double>& Delta, const FSteady* Guess)
{
    FSteady Out;
    TArray<double> X = {1.0, 0.0};
    if (Guess)
    {
        X = {Guess->Lat, Guess->Yaw};
    }
    else
    {
        // start from the linear turn: the Jacobian at a creep of 1 cm/s sideways straight ahead (Chaos gives no force
        // at none), and the steering's column, so Newton starts on the turn's own side and slip branch
        TArray<FDual> Straight;
        for (const double Each : Delta)
        {
            FDual D(0.0);
            D.D[2] = Each;
            Straight.Add(D);
        }
        FDual DLat, DYaw;
        Rates<FDual>(V, U, FDual::Param(1.0, 0), FDual::Param(0.0, 1), Straight, DLat, DYaw);
        const double A = DLat.D[0], B = DLat.D[1], C = DYaw.D[0], D = DYaw.D[1], Det = A * D - B * C;
        if (FMath::Abs(Det) > 0.0)
        {
            X = {-(D * DLat.D[2] - B * DYaw.D[2]) / Det, -(-C * DLat.D[2] + A * DYaw.D[2]) / Det};
        }
    }
    TArray<FDual> Steer;
    for (const double Each : Delta)
    {
        Steer.Add(FDual(Each));
    }
    auto Equations = [&](const TArray<FDual>& P, TArray<FDual>& R) {
        FDual DLat, DYaw;
        Rates<FDual>(V, U, P[0], P[1], Steer, DLat, DYaw);
        // scaled so both rows weigh alike: cm/s^2 and rad/s^2 times a length
        R = {DLat, DYaw * V.Wheelbase()};
    };
    Out.bFound = McpValidated::SolveNewton(X, Equations, 80, 1e-7);
    Out.Lat = X[0], Out.Yaw = X[1];
    Out.AyG = X[1] * U / V.Gravity;
    Out.SideSlipDeg = FMath::RadiansToDegrees(FMath::Atan2(X[0], U));
    for (int32 I = 0; I < V.Wheels.Num(); ++I)
    {
        const FWheel& W = V.Wheels[I];
        const double Gx = U - X[1] * W.Y, Gy = X[0] + X[1] * W.X, C = FMath::Cos(Delta[I]), S = FMath::Sin(Delta[I]);
        const double Vx = Gx * C + Gy * S, Vy = Gy * C - Gx * S;
        const double Load = W.Resting + (W.Static + X[1] * U * W.Transfer - W.Resting) * W.LoadRatio;
        const double Slip = SlipForce(W, FMath::Atan(FMath::Abs(Vy) / Vx));
        const double Stop = FMath::Abs(Vy) * 0.4 * V.Mass / V.Wheels.Num() / V.Dt;
        const double Grip = Load * V.Surface * W.Friction;
        Out.Clipped.Add(FMath::Min(Slip, Stop) > Grip);
        Out.GripUse.Add(Grip > 0.0 ? FMath::Min(Slip, Stop) / Grip : HUGE_VAL);
    }
    return Out;
}

FHandling HandlingAt(const FVehicle& V, double U, const TArray<double>& SteerPerRadian)
{
    FHandling Out;
    // the Jacobian at a creep of 1 cm/s sideways (Chaos gives no force at none), and the steering's column
    TArray<FDual> Delta;
    for (int32 I = 0; I < V.Wheels.Num(); ++I)
    {
        FDual D(0.0);
        D.D[2] = SteerPerRadian[I];
        Delta.Add(D);
    }
    FDual DLat, DYaw;
    Rates<FDual>(V, U, FDual::Param(1.0, 0), FDual::Param(0.0, 1), Delta, DLat, DYaw);
    const double A = DLat.D[0], B = DLat.D[1], C = DYaw.D[0], D = DYaw.D[1];
    const double Trace = A + D, Det = A * D - B * C, Disc = Trace * Trace / 4.0 - Det;
    if (Disc >= 0.0)
    {
        Out.Re[0] = Trace / 2.0 + FMath::Sqrt(Disc), Out.Re[1] = Trace / 2.0 - FMath::Sqrt(Disc);
        Out.Damping = 1.0, Out.FrequencyHz = FMath::Sqrt(FMath::Max(0.0, Det)) / (2.0 * PI);
    }
    else
    {
        Out.Re[0] = Out.Re[1] = Trace / 2.0;
        Out.Im[0] = FMath::Sqrt(-Disc), Out.Im[1] = -Out.Im[0];
        Out.FrequencyHz = FMath::Sqrt(Det) / (2.0 * PI);
        Out.Damping = -Trace / 2.0 / FMath::Sqrt(Det);
    }
    Out.bStable = Out.Re[0] < 0.0 && Out.Re[1] < 0.0;
    // steady state per radian of steer: x = -A^-1 b; K from delta = L r / u + K a_y / g
    const double Bl = DLat.D[2], By = DYaw.D[2];
    if (FMath::Abs(Det) > 0.0)
    {
        Out.YawGain = -(-C * Bl + A * By) / Det;
        const double L = V.Wheelbase();
        if (Out.YawGain > 0.0)
        {
            const double K = (1.0 / Out.YawGain - L / U) * V.Gravity / U; // radians per g
            Out.UndersteerDegPerG = FMath::RadiansToDegrees(K);
            Out.CharacteristicKmh = FMath::Abs(K) > 1e-9 ? FMath::Sqrt(V.Gravity * L / FMath::Abs(K)) * 0.036 : 0.0;
        }
    }
    return Out;
}
} // namespace McpVehicle
