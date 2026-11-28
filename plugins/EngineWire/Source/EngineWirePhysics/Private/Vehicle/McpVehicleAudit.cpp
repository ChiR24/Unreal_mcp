// Copyright (c) 2025 EngineWire Contributors
//
// audit_vehicle's rules (McpVehicleAudit.h): the linear yaw and sideslip modes straight ahead by the exact Jacobian
// (dual numbers) of Chaos's own wheel forces, the steady turn's grip limit by Newton continuation over held inputs,
// the speed below which Chaos's per-step stopping cap sets the handling, and the spin proof.

#include "Vehicle/McpVehicleAudit.h"

#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Vehicle/McpVehicleProof.h"

namespace McpVehicle
{
namespace
{
using McpFindings::Finding;
using McpFindings::Round;

constexpr double KmhToCms = 100000.0 / 3600.0;

const TCHAR* AxleName(int32 Axle)
{
    return Axle == 0 ? TEXT("front") : Axle == 1 ? TEXT("rear") : TEXT("none");
}

TSharedPtr<FJsonObject> SpinRow(const FSpinProof& Proof, double Kmh, double Bound)
{
    static const TCHAR* Verdicts[] = {TEXT("proved"), TEXT("violated"), TEXT("unproved")};
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("verdict"), Verdicts[static_cast<int32>(Proof.Verdict)]);
    Row->SetNumberField(TEXT("speedKmh"), Kmh);
    Row->SetNumberField(TEXT("sideSlipMaxDeg"), Bound);
    Row->SetNumberField(TEXT("boxes"), Proof.Boxes);
    Row->SetNumberField(TEXT("unprovedBoxes"), Proof.Unproved);
    Row->SetNumberField(TEXT("provedSideSlipDeg"), Round(Proof.ProvedSideSlipDeg, 1e-3));
    Row->SetNumberField(TEXT("flownSideSlipDeg"), Round(Proof.FlownSideSlipDeg, 1e-3));
    Row->SetNumberField(TEXT("worstInput"), Round(Proof.WorstInput, 1e-4));
    Row->SetNumberField(TEXT("settledBySeconds"), Round(Proof.SettledBy, 1e-2));
    if (!Proof.Why.IsEmpty())
    {
        Row->SetStringField(TEXT("why"), Proof.Why);
    }
    return Row;
}
} // namespace

TArray<double> SteerPerRadian(const FCar& Car, double Speed)
{
    TArray<double> Delta;
    SteerAtShaped(Car, Speed, 0.01, Delta); // the ratios between wheels at a small steer
    double Mean = 0.0;
    int32 Steered = 0;
    for (int32 I = 0; I < Delta.Num(); ++I)
    {
        if (Car.Model.Wheels[I].bSteers)
        {
            Mean += Delta[I], ++Steered;
        }
    }
    Mean = Steered ? Mean / Steered : 0.0;
    for (double& Each : Delta)
    {
        Each = FMath::Abs(Mean) > 0.0 ? Each / Mean : 0.0;
    }
    return Delta;
}

FLimit LimitAt(const FCar& Car, double Speed)
{
    FLimit Out;
    const FVehicle V = ModelAt(Car, Speed);
    for (const double Sign : {1.0, -1.0})
    {
        FSteady Last;
        bool bHave = false;
        double Input = 0.0, Step = 1.0 / 40.0;
        // continued from the last turn found, so Newton follows the branch of turns from straight running; where it
        // finds none the step halves (the turns bend sharply where a wheel saturates), down to 1/40960 of full input
        while (Input < 1.0 && Step > 1.0 / 40960.0)
        {
            const double Next = FMath::Min(1.0, Input + Step);
            TArray<double> Delta;
            SteerAt(Car, Speed, Sign * Next, Delta);
            const FSteady Turn = SteadyTurn(V, Speed, Delta, bHave ? &Last : nullptr);
            if (!Turn.bFound)
            {
                Step *= 0.5;
                continue;
            }
            Input = Next;
            if (FMath::Abs(Turn.AyG) > Out.AyG)
            {
                Out.AyG = FMath::Abs(Turn.AyG), Out.AtInput = Sign * Input, Out.SideSlipDeg = Turn.SideSlipDeg;
            }
            for (int32 I = 0; I < Turn.Clipped.Num(); ++I)
            {
                if (Turn.Clipped[I] && (Out.FirstAxle < 0 || Input < FMath::Abs(Out.FirstInput)))
                {
                    Out.FirstAxle = V.Wheels[I].Axle, Out.FirstInput = Sign * Input;
                }
            }
            Last = Turn, bHave = true;
        }
    }
    return Out;
}

TSharedPtr<FJsonObject> AuditCar(const FCar& Car, const FAuditOptions& Options)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Problems, Notes, Speeds;
    const FVehicle& V = Car.Model;
    TArray<FString> Unstable, RearFirst, Capped;
    // the stopping cap: below C n dt / (0.4 m) the cap, not the stiffness, sets a wheel's force at small slip
    double CapKmh = 0.0;
    for (const FWheel& W : V.Wheels)
    {
        CapKmh = FMath::Max(CapKmh, InitialStiffness(W) * V.Wheels.Num() * V.Dt / (0.4 * V.Mass) / KmhToCms);
    }
    for (const double Kmh : Options.SpeedsKmh)
    {
        const double Speed = Kmh * KmhToCms;
        const FHandling H = HandlingAt(ModelAt(Car, Speed), Speed, SteerPerRadian(Car, Speed));
        const FLimit Limit = LimitAt(Car, Speed);
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("speedKmh"), Kmh);
        Row->SetBoolField(TEXT("stable"), H.bStable);
        Row->SetNumberField(TEXT("damping"), Round(H.Damping, 1e-3));
        Row->SetNumberField(TEXT("frequencyHz"), Round(H.FrequencyHz, 1e-3));
        Row->SetNumberField(TEXT("understeerDegPerG"), Round(H.UndersteerDegPerG, 1e-3));
        // within a hundredth of a degree per g the car is neutral: no characteristic or critical speed to speak of
        const bool bNeutral = FMath::Abs(H.UndersteerDegPerG) < 0.01;
        Row->SetStringField(TEXT("balance"), bNeutral ? TEXT("neutral") : H.UndersteerDegPerG > 0.0 ? TEXT("understeer") : TEXT("oversteer"));
        if (!bNeutral)
        {
            Row->SetNumberField(H.UndersteerDegPerG > 0.0 ? TEXT("characteristicKmh") : TEXT("criticalKmh"), Round(H.CharacteristicKmh));
        }
        Row->SetNumberField(TEXT("yawGain"), Round(H.YawGain, 1e-3));
        Row->SetNumberField(TEXT("limitG"), Round(Limit.AyG, 1e-3));
        Row->SetNumberField(TEXT("limitInput"), Round(Limit.AtInput, 1e-3));
        Row->SetNumberField(TEXT("limitSideSlipDeg"), Round(Limit.SideSlipDeg, 1e-3));
        Row->SetStringField(TEXT("firstToClip"), AxleName(Limit.FirstAxle));
        Row->SetBoolField(TEXT("stoppingCapped"), Kmh < CapKmh);
        Speeds.Add(MakeShared<FJsonValueObject>(Row));
        const FString At = FString::Printf(TEXT("%g km/h"), Kmh);
        if (!H.bStable)
        {
            Unstable.Add(At);
        }
        if (Limit.FirstAxle == 1)
        {
            RearFirst.Add(At);
        }
        if (Kmh < CapKmh)
        {
            Capped.Add(At);
        }
    }
    Out->SetArrayField(TEXT("speeds"), Speeds);
    Finding(Problems, TEXT("stability"), Unstable.Num(), TEXT("The straight-ahead yaw and sideslip motion is unstable: the car oversteers past its critical speed (more rear cornering stiffness, or the centre of mass further forward)."), Unstable);
    Finding(Notes, TEXT("frame_rate"), Capped.Num(), FString::Printf(TEXT("Below %.1f km/h Chaos's per-step stopping cap, not the cornering stiffness, sets the tyre force, so the handling there changes with the physics step (%.4g s%s)."),
                                                                        CapKmh, V.Dt, Options.bAsyncPhysics ? TEXT(", fixed") : TEXT(", the frame: tick physics async for a fixed step")), Capped);
    int32 Steered = 0;
    for (const FWheel& W : V.Wheels)
    {
        Steered += W.bSteers && W.MaxSteer > 0.0 ? 1 : 0;
    }
    Finding(Problems, TEXT("steering"), Steered ? 0 : 1, TEXT("No wheel is affected by steering (bAffectedBySteering with a MaxSteerAngle above 0): the car cannot turn."));
    Finding(Notes, TEXT("loads"), Car.bMeasuredLoads ? 0 : 1, TEXT("Loads from statics: Chaos's wheel load mixes its spring force (rate times compression), and its PBD suspension constraint carries part of the weight, so at rest the springs read less than the weight's share and grip is lower than shown. Audit in Play with the car at rest to measure them."));
    bool bUnproved = false;
    const bool bMonotone = MonotoneInput(Car.Steering);
    Finding(Notes, TEXT("spin"), Options.ProveKmh > 0.0 && Steered && !bMonotone ? 1 : 0, TEXT("Not proved: the steering input's custom curve (SteeringInputRate.UserCurve) falls or overshoots somewhere, and the proof bounds each input box by its ends' steers. Give it rising keys with linear interpolation."));
    bUnproved = Options.ProveKmh > 0.0 && Steered && !bMonotone;
    if (Options.ProveKmh > 0.0 && Steered && bMonotone)
    {
        const double Speed = Options.ProveKmh * KmhToCms;
        FSpinBox Box;
        Box.Speed = Speed;
        Box.SideSlipMaxDeg = Options.SideSlipMaxDeg;
        Box.MaxDepth = 8;
        Box.MaxSeconds = Options.ProofSeconds;
        // A squared input (the default) maps [-m, m] one to one onto [-m^2, m^2]: the proof runs over the shaped input,
        // where the steer is affine again, and its worst input maps back. A custom curve's boxes take their hulls.
        const bool bSquared = Car.Steering.InputFunction == 1;
        const bool bCurve = Car.Steering.InputFunction == 2 && !Car.Steering.InputCurve.IsEmpty();
        Box.InputMax = bSquared ? FMath::Square(Options.SteerMax) : Options.SteerMax;
        Box.bAffine = Car.Steering.Type != 2 && !bCurve; // Ackermann's steer is not affine in the input
        FSpinProof Proof = ProveSpin(ModelAt(Car, Speed), Box, [&Car, Speed, bSquared](double Input, TArray<double>& Delta) {
            bSquared ? SteerAtShaped(Car, Speed, Input, Delta) : SteerAt(Car, Speed, Input, Delta);
        });
        Proof.WorstInput = bSquared ? FMath::Sign(Proof.WorstInput) * FMath::Sqrt(FMath::Abs(Proof.WorstInput)) : Proof.WorstInput;
        const TSharedPtr<FJsonObject> Spin = SpinRow(Proof, Options.ProveKmh, Options.SideSlipMaxDeg);
        Spin->SetNumberField(TEXT("steerMax"), Options.SteerMax);
        Out->SetObjectField(TEXT("spin"), Spin);
        Finding(Problems, TEXT("spin"), Proof.Verdict == FSpinProof::EVerdict::Violated ? 1 : 0, FString::Printf(TEXT("A held input of %.2f at %g km/h spins the car past %g deg of sideslip."), Proof.WorstInput, Options.ProveKmh, Options.SideSlipMaxDeg));
        Finding(Notes, TEXT("spin"), Proof.Verdict == FSpinProof::EVerdict::Unproved ? 1 : 0, FString::Printf(TEXT("No flown input spins the car, but the proof found no certificate for some inputs: %s"), *Proof.Why));
        bUnproved = Proof.Verdict == FSpinProof::EVerdict::Unproved;
        if (Proof.Verdict == FSpinProof::EVerdict::Violated)
        {
            Finding(Problems, TEXT("limit_balance"), RearFirst.Num(), TEXT("The rear axle reaches its grip first in a steady turn, and a held input spins the car: more rear grip (FrictionForceMultiplier) or less front."), RearFirst);
            RearFirst.Reset();
        }
    }
    Finding(Notes, TEXT("limit_balance"), RearFirst.Num(), TEXT("The rear axle reaches its grip first in a steady turn: at its limit the car oversteers."), RearFirst);
    Finding(Notes, TEXT("unmodelled"), Car.Unmodelled.Num(), TEXT("The car does what the model leaves out; its numbers hold without these."), Car.Unmodelled);
    const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetNumberField(TEXT("massKg"), Round(V.Mass, 1e-3));
    Body->SetNumberField(TEXT("yawInertiaKgM2"), Round(V.Iz * 1e-4, 1e-3));
    Body->SetNumberField(TEXT("comHeightCm"), Round(Car.ComHeight, 1e-2));
    Body->SetNumberField(TEXT("wheelbaseCm"), Round(V.Wheelbase(), 1e-2));
    Body->SetNumberField(TEXT("physicsStepSeconds"), Round(V.Dt, 1e-6));
    Body->SetNumberField(TEXT("surfaceFriction"), Round(V.Surface, 1e-4));
    Body->SetNumberField(TEXT("stoppingCapKmh"), Round(CapKmh));
    Body->SetStringField(TEXT("loads"), Car.bMeasuredLoads ? TEXT("measured in Play") : TEXT("statics"));
    TArray<TSharedPtr<FJsonValue>> Wheels;
    for (int32 I = 0; I < V.Wheels.Num(); ++I)
    {
        const FWheel& W = V.Wheels[I];
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("bone"), W.Bone.ToString());
        Row->SetStringField(TEXT("wheelClass"), Car.WheelClasses[I]);
        Row->SetStringField(TEXT("axle"), AxleName(W.Axle));
        Row->SetNumberField(TEXT("xCm"), Round(W.X, 1e-2));
        Row->SetNumberField(TEXT("yCm"), Round(W.Y, 1e-2));
        Row->SetNumberField(TEXT("staticLoadN"), Round(W.Static * 0.01, 1e-2));
        Row->SetNumberField(TEXT("restingForceN"), Round(W.Resting * 0.01, 1e-2));
        Row->SetNumberField(TEXT("corneringStiffness"), Round(W.Stiffness * 1e-4, 1e-3));
        Row->SetNumberField(TEXT("frictionForceMultiplier"), Round(W.Friction, 1e-4));
        // the stiffness Chaos runs at small slip: the graph's first segment where the wheel has one
        Row->SetNumberField(TEXT("slipStiffnessNPerDeg"), Round(InitialStiffness(W) * 0.01 * UE_DOUBLE_PI / 180.0, 1e-2));
        Row->SetBoolField(TEXT("lateralSlipGraph"), !W.Graph.IsEmpty());
        Row->SetNumberField(TEXT("maxSteerDeg"), Round(Car.MaxSteerDeg[I], 1e-3));
        Wheels.Add(MakeShared<FJsonValueObject>(Row));
    }
    Body->SetArrayField(TEXT("wheels"), Wheels);
    // the loads as one list, for compile_vehicle's staticLoadsN once they are measured in Play
    TArray<TSharedPtr<FJsonValue>> Loads;
    for (const FWheel& W : V.Wheels)
    {
        Loads.Add(MakeShared<FJsonValueNumber>(Round(W.Static * 0.01, 1e-2)));
    }
    Body->SetArrayField(TEXT("staticLoadsN"), Loads);
    static const TCHAR* const InputFunctions[] = {TEXT("linear"), TEXT("squared"), TEXT("customCurve")};
    Body->SetStringField(TEXT("steeringInputFunction"), InputFunctions[FMath::Min<int32>(Car.Steering.InputFunction, 2)]);
    Out->SetObjectField(TEXT("car"), Body);
    Out->SetArrayField(TEXT("problems"), Problems);
    Out->SetArrayField(TEXT("notes"), Notes);
    Out->SetStringField(TEXT("verdict"), Problems.Num() ? TEXT("problems") : bUnproved ? TEXT("unproved") : TEXT("ok"));
    return Out;
}
} // namespace McpVehicle
