// Copyright (c) 2025 EngineWire Contributors
//
// The flight director as a behaviour recipe (McpBlueprintBehaviour::Author), with plain engine nodes only, so the
// aircraft flies in a packaged game with no plugin code:
//   BeginPlay: nothing when the level holds another build than the class (McpPhysicsDirector::AddBuildCheck: the trim
//     is for the aircraft's body and attitude as the compile left them); else FlightBody becomes the primitive at FlightAircraft's root (read here, never held in the editor: a
//     Blueprint aircraft's construction script makes its root anew whenever it reruns); with FlightStartInTrim, the
//     body starts at the trim speed along its flight path, not rotating.
//   Tick: while the body simulates and moves forward faster than 1 m/s, its velocity and rotation rate are read in body
//     axes (x forward, y right, z down; from Unreal's x forward, y right, z up, so w = -z and, the frames being mirror
//     images, p = -wx, q = -wy, r = wz), the model's coefficients CL, CD, CY, Cl, Cm and Cn are formed exactly as in
//     McpFlight.h, and the force (X, Y, -Z) and torque (-L, -M, N) go to the body in world axes. Chaos adds gravity
//     and integrates the rigid body.
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Flight/McpFlightDirector.h"
#include "McpPhysicsDirector.h"

namespace McpFlight
{
namespace
{
using namespace McpRecipeSteps;
const FString VariableCategory = TEXT("Flight");
const TCHAR* const PrimitiveLib = TEXT("/Script/Engine.PrimitiveComponent");
const TCHAR* const SceneLib = TEXT("/Script/Engine.SceneComponent");

FString Mul(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Multiply_DoubleDouble"), A, B); }
FString Add(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Add_DoubleDouble"), A, B); }
FString Sub(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Subtract_DoubleDouble"), A, B); }
FString Div(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Divide_DoubleDouble"), A, B); }
FString Dot(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Dot_VectorVector"), A, B); }
FString Times(FWriter& W, const FString& V, const FString& K) { return W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), V}, {TEXT("B"), K}}); }
FString Plus(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Add_VectorVector"), A, B); }
FString Var(FWriter& W, double FAircraft::*Member)
{
    for (const FField& F : Fields())
    {
        if (F.Member == Member)
        {
            return W.Get(F.Var);
        }
    }
    return TEXT("0.0");
}

/** Sum of Terms[i].Key * the variable Terms[i].Value, plus the variable Constant (when given). */
FString Linear(FWriter& W, std::initializer_list<TPair<FString, double FAircraft::*>> Terms, double FAircraft::*Constant = nullptr)
{
    FString Sum = Constant ? Var(W, Constant) : FString();
    for (const TPair<FString, double FAircraft::*>& Term : Terms)
    {
        const FString Each = Mul(W, Term.Key, Var(W, Term.Value));
        Sum = Sum.IsEmpty() ? Each : Add(W, Sum, Each);
    }
    return Sum;
}

/** The body's world axes: forward, right and up of its world rotation. */
struct FAxes
{
    FString Fwd, Right, Up;
};
FAxes AxesOf(FWriter& W, const FString& Body)
{
    const FString Rot = W.Pure(TEXT("K2_GetComponentRotation"), SceneLib, {{TEXT("self"), Body}});
    return {W.Pure(TEXT("GetForwardVector"), MathLib, {{TEXT("InRot"), Rot}}), W.Pure(TEXT("GetRightVector"), MathLib, {{TEXT("InRot"), Rot}}),
            W.Pure(TEXT("GetUpVector"), MathLib, {{TEXT("InRot"), Rot}})};
}
/** Fwd * A + Right * B + Up * C. */
FString World(FWriter& W, const FAxes& Ax, const FString& A, const FString& B, const FString& C)
{
    return Plus(W, Plus(W, Times(W, Ax.Fwd, A), Times(W, Ax.Right, B)), Times(W, Ax.Up, C));
}

FSteps BeginSteps()
{
    FWriter W(TEXT("fb"), TEXT("$flight_begin.then"));
    McpPhysicsDirector::AddBuildCheck(W, Vars::Build,
                                      TEXT("Flight director: this level does not hold the aircraft its Blueprint was trimmed for (that compile's level step was undone, "
                                           "or the level was not saved after it), so it applies no force. Run compile_flight again."));
    const FString Aircraft = W.Get(Vars::Aircraft);
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Aircraft}}));
    // the aircraft's root as a primitive (a pure cast: a root that is none leaves FlightBody empty and the director idle)
    const FString ToPrimitive = W.Id();
    const TSharedPtr<FJsonObject> CastStep = W.S.Node(ToPrimitive, TEXT("Cast"));
    CastStep->SetStringField(TEXT("targetClass"), PrimitiveLib), CastStep->SetBoolField(TEXT("pure"), true);
    W.S.Link(W.Pure(TEXT("K2_GetRootComponent"), ActorClass, {{TEXT("self"), Aircraft}}), FWriter::PinOf(ToPrimitive, TEXT("Object")));
    W.Set(Vars::Body, FWriter::PinOf(ToPrimitive, TEXT("AsPrimitiveComponent")));
    const FString Body = W.Get(Vars::Body);
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Body}}));
    W.If(W.Get(Vars::StartInTrim));
    const FAxes Ax = AxesOf(W, Body);
    const FString Speed = W.Get(Vars::TrimSpeed), Alpha = W.Get(Vars::TrimAlpha);
    const FString U = Mul(W, Speed, W.Pure(TEXT("Cos"), MathLib, {{TEXT("A"), Alpha}}));
    const FString Wd = Mul(W, Speed, W.Pure(TEXT("Sin"), MathLib, {{TEXT("A"), Alpha}}));
    W.Call(TEXT("SetPhysicsLinearVelocity"), PrimitiveLib,
           {{TEXT("self"), Body}, {TEXT("NewVel"), World(W, Ax, U, TEXT("0.0"), Mul(W, Wd, TEXT("-1.0")))}, {TEXT("bAddToCurrent"), TEXT("false")}, {TEXT("BoneName"), TEXT("None")}});
    W.Call(TEXT("SetPhysicsAngularVelocityInRadians"), PrimitiveLib,
           {{TEXT("self"), Body}, {TEXT("NewAngVel"), TEXT("0,0,0")}, {TEXT("bAddToCurrent"), TEXT("false")}, {TEXT("BoneName"), TEXT("None")}});
    return W.S;
}

FSteps TickSteps()
{
    FWriter W(TEXT("ft"), TEXT("$flight_tick.then"));
    const FString Body = W.Get(Vars::Body);
    W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Body}}));
    W.If(W.Pure(TEXT("IsSimulatingPhysics"), PrimitiveLib, {{TEXT("self"), Body}, {TEXT("BoneName"), TEXT("None")}}));
    const FAxes Ax = AxesOf(W, Body);
    const FString Vel = W.CallFor(TEXT("GetPhysicsLinearVelocity"), PrimitiveLib, {{TEXT("self"), Body}, {TEXT("BoneName"), TEXT("None")}});
    const FString Spin = W.Pure(TEXT("GetPhysicsAngularVelocityInRadians"), PrimitiveLib, {{TEXT("self"), Body}, {TEXT("BoneName"), TEXT("None")}});
    const FString U = Dot(W, Vel, Ax.Fwd), V = Dot(W, Vel, Ax.Right), Wd = Mul(W, Dot(W, Vel, Ax.Up), TEXT("-1.0"));
    const FString P = Mul(W, Dot(W, Spin, Ax.Fwd), TEXT("-1.0")), Q = Mul(W, Dot(W, Spin, Ax.Right), TEXT("-1.0")), R = Dot(W, Spin, Ax.Up);
    W.If(W.Op(TEXT("Greater_DoubleDouble"), U, TEXT("100.0")));
    const FString Speed = W.Pure(TEXT("VSize"), MathLib, {{TEXT("A"), Vel}});
    const FString Vxz = W.Pure(TEXT("Sqrt"), MathLib, {{TEXT("A"), Add(W, Mul(W, U, U), Mul(W, Wd, Wd))}});
    const FString Alpha = Div(W, Wd, U), Beta = Div(W, V, Speed);
    const FString QS = Mul(W, Mul(W, Mul(W, Speed, Speed), TEXT("0.5")), Mul(W, Var(W, &FAircraft::Rho), Var(W, &FAircraft::Area)));
    const FString Half = Div(W, TEXT("0.5"), Speed);
    const FString Ph = Mul(W, Mul(W, P, Half), Var(W, &FAircraft::Span)), Qh = Mul(W, Mul(W, Q, Half), Var(W, &FAircraft::Chord));
    const FString Rh = Mul(W, Mul(W, R, Half), Var(W, &FAircraft::Span));
    const FString De = W.Get(Vars::Elevator), Da = W.Get(Vars::Aileron), Dr = W.Get(Vars::Rudder);
    const FString CL = Linear(W, {{Alpha, &FAircraft::CLa}, {Qh, &FAircraft::CLq}, {De, &FAircraft::CLde}}, &FAircraft::CL0);
    const FString CD = Add(W, Mul(W, Mul(W, CL, CL), Var(W, &FAircraft::K)), Var(W, &FAircraft::CD0));
    const FString CY = Linear(W, {{Beta, &FAircraft::CYb}, {Dr, &FAircraft::CYdr}});
    const FString Cl = Linear(W, {{Beta, &FAircraft::Clb}, {Ph, &FAircraft::Clp}, {Rh, &FAircraft::Clr}, {Da, &FAircraft::Clda}, {Dr, &FAircraft::Cldr}});
    const FString Cm = Linear(W, {{Alpha, &FAircraft::Cma}, {Qh, &FAircraft::Cmq}, {De, &FAircraft::Cmde}}, &FAircraft::Cm0);
    const FString Cn = Linear(W, {{Beta, &FAircraft::Cnb}, {Ph, &FAircraft::Cnp}, {Rh, &FAircraft::Cnr}, {Da, &FAircraft::Cnda}, {Dr, &FAircraft::Cndr}});
    const FString SinA = Div(W, Wd, Vxz), CosA = Div(W, U, Vxz);
    const FString X = Add(W, Mul(W, QS, Sub(W, Mul(W, CL, SinA), Mul(W, CD, CosA))), Mul(W, W.Get(Vars::Throttle), Var(W, &FAircraft::MaxThrust)));
    const FString Y = Mul(W, QS, CY);
    const FString MinusZ = Mul(W, QS, Add(W, Mul(W, CL, CosA), Mul(W, CD, SinA)));
    const FString Span = Var(W, &FAircraft::Span);
    const FString L = Mul(W, Mul(W, QS, Span), Cl), M = Mul(W, Mul(W, QS, Var(W, &FAircraft::Chord)), Cm), N = Mul(W, Mul(W, QS, Span), Cn);
    W.Call(TEXT("AddForce"), PrimitiveLib, {{TEXT("self"), Body}, {TEXT("Force"), World(W, Ax, X, Y, MinusZ)}, {TEXT("BoneName"), TEXT("None")}, {TEXT("bAccelChange"), TEXT("false")}});
    W.Call(TEXT("AddTorqueInRadians"), PrimitiveLib,
           {{TEXT("self"), Body}, {TEXT("Torque"), World(W, Ax, Mul(W, L, TEXT("-1.0")), Mul(W, M, TEXT("-1.0")), N)}, {TEXT("BoneName"), TEXT("None")}, {TEXT("bAccelChange"), TEXT("false")}});
    return W.S;
}

TSharedPtr<FJsonValue> Hook(const TCHAR* Id, const TCHAR* Event)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("id"), Id);
    Out->SetStringField(TEXT("event"), Event);
    return MakeShared<FJsonValueObject>(Out);
}
} // namespace

TSharedPtr<FJsonObject> DirectorRecipe(const FAircraft& A, const FTrim& T)
{
    TArray<TSharedPtr<FJsonValue>> Variables = {
        Variable(Vars::Aircraft, TEXT("Object:/Script/Engine.Actor"), FString(), true, VariableCategory),
        Variable(Vars::Body, TEXT("Object:/Script/Engine.PrimitiveComponent"), FString(), false, VariableCategory), // set at BeginPlay
        Variable(Vars::Elevator, TEXT("Double"), Num(T.Elevator), true, VariableCategory),
        Variable(Vars::Aileron, TEXT("Double"), TEXT("0.0"), true, VariableCategory),
        Variable(Vars::Rudder, TEXT("Double"), TEXT("0.0"), true, VariableCategory),
        Variable(Vars::Throttle, TEXT("Double"), Num(T.Throttle), true, VariableCategory),
        Variable(Vars::TrimSpeed, TEXT("Double"), Num(T.Speed), true, VariableCategory),
        Variable(Vars::TrimAlpha, TEXT("Double"), Num(T.Alpha), true, VariableCategory),
        Variable(Vars::StartInTrim, TEXT("Bool"), TEXT("true"), true, VariableCategory)};
    for (const FField& F : Fields())
    {
        Variables.Add(Variable(F.Var, TEXT("Double"), Num(A.*F.Member), true, VariableCategory));
    }
    McpPhysicsDirector::AddBuildVariables(Variables, Vars::Build, VariableCategory);
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("description"), TEXT("Flight director: the aerodynamic forces and moments of a 6-DOF stability-derivative model applied to the aircraft's physics body every tick."));
    Out->SetStringField(TEXT("tag"), Tag);
    Out->SetArrayField(TEXT("variables"), Variables);
    Out->SetArrayField(TEXT("hooks"), {Hook(TEXT("flight_begin"), TEXT("ReceiveBeginPlay")), Hook(TEXT("flight_tick"), TEXT("ReceiveTick"))});
    TArray<TSharedPtr<FJsonValue>> Graph = BeginSteps().Out;
    Graph.Append(TickSteps().Out);
    Out->SetArrayField(TEXT("eventGraph"), Graph);
    return Out;
}
} // namespace McpFlight
