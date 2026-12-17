// Copyright (c) 2025 EngineWire Contributors
//
// The orbit director as a behaviour recipe (McpBlueprintBehaviour::Author), with plain engine nodes only, so the
// orbits run in a packaged game with no plugin code:
//   Event Tick: OrbitClock += DeltaSeconds * OrbitTimeScale; the centre actor's location is read into OrbitCentreAt;
//     OrbitStep(i, OrbitClock) for every body, parents first (the list is ordered so).
//   OrbitStep(Index, Time): M = M0 + n t, reduced to [-pi, pi] (the % node, then 2 pi off or on); Kepler's equation
//     M = E - e sin E solved as McpOrbitKepler.cpp solves it, with no loop: Markley's starter on |M| (a cubic's root),
//     one fifth-order correction, and E given M's sign (good to 6e-16 of a in position for every e < 1); the perifocal
//     position a (cos E - e), b sin E along the axes P and Q; plus the parent's location (a body earlier in the list) or
//     the centre; the body is moved there (teleport). The parent read takes index max(parent, 0), so a body about the
//     centre reads no index outside the list.
//   OrbitRecipe: RecipeVersion, which audit_orbits checks before it proves a director (McpOrbitDirector.h).
//   BeginPlay: the tick turned off when the level holds another build than the class (McpPhysicsDirector::AddBuildCheck).
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "McpPhysicsDirector.h"
#include "Orbits/McpOrbitDirector.h"

namespace McpOrbit
{
namespace
{
using namespace McpRecipeSteps;
const FString Category = TEXT("Orbits");
const TCHAR* const ActorLib = TEXT("/Script/Engine.Actor");
constexpr double RecipePi = McpValidated::Pi;

FString Mul(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Multiply_DoubleDouble"), A, B); }
FString Add(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Add_DoubleDouble"), A, B); }
FString Sub(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Subtract_DoubleDouble"), A, B); }
FString Sin(FWriter& W, const FString& A) { return W.Pure(TEXT("Sin"), MathLib, {{TEXT("A"), A}}); }
FString Cos(FWriter& W, const FString& A) { return W.Pure(TEXT("Cos"), MathLib, {{TEXT("A"), A}}); }
FString Vec(FWriter& W, const TCHAR* X, const TCHAR* Y, const TCHAR* Z, const FString& Index)
{
    return W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("X"), W.At(X, Index)}, {TEXT("Y"), W.At(Y, Index)}, {TEXT("Z"), W.At(Z, Index)}});
}
FString Times(FWriter& W, const FString& V, const FString& K)
{
    return W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), V}, {TEXT("B"), K}});
}

FString Div(FWriter& W, const FString& A, const FString& B) { return W.Op(TEXT("Divide_DoubleDouble"), A, B); }
FString OfOne(FWriter& W, const TCHAR* Fn, const FString& A) { return W.Pure(Fn, MathLib, {{TEXT("A"), A}}); }
FString Pick(FWriter& W, const FString& A, const FString& B, const FString& PickA)
{
    return W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), A}, {TEXT("B"), B}, {TEXT("bPickA"), PickA}});
}

/** M = M0 + n t into LocalM, reduced to [-pi, pi]. */
void StepMeanAnomaly(FWriter& W, const FString& Index)
{
    const FString Turn = Num(2.0 * RecipePi);
    W.Set(Vars::LocalM, Add(W, W.At(Vars::M0, Index), Mul(W, W.At(Vars::N, Index), TEXT("$fos.Time"))));
    W.Set(Vars::LocalM, W.Pure(TEXT("Percent_FloatFloat"), MathLib, {{TEXT("A"), W.Get(Vars::LocalM)}, {TEXT("B"), Turn}}));
    const FString High = W.Get(Vars::LocalM);
    W.Set(Vars::LocalM, Pick(W, Sub(W, High, Turn), High, W.Op(TEXT("Greater_DoubleDouble"), High, Num(RecipePi))));
    const FString Low = W.Get(Vars::LocalM);
    W.Set(Vars::LocalM, Pick(W, Add(W, Low, Turn), Low, W.Op(TEXT("Less_DoubleDouble"), Low, Num(-RecipePi))));
}

/** E from LocalM into LocalE: Markley's starter on X = |M|, then one fifth-order correction and M's sign. */
void StepKepler(FWriter& W, const FString& Index)
{
    const FString X = OfOne(W, TEXT("Abs"), W.Get(Vars::LocalM));
    const FString Ecc = W.At(Vars::E, Index);
    const FString OneMinusE = Sub(W, TEXT("1.0"), Ecc);
    const FString Alpha = Div(W, Add(W, Num(3.0 * RecipePi * RecipePi), Div(W, Mul(W, Num(1.6 * RecipePi), Sub(W, Num(RecipePi), X)), Add(W, TEXT("1.0"), Ecc))),
                                Num(RecipePi * RecipePi - 6.0));
    const FString D = Add(W, Mul(W, TEXT("3.0"), OneMinusE), Mul(W, Alpha, Ecc));
    const FString Q = Sub(W, Mul(W, Mul(W, Mul(W, TEXT("2.0"), Alpha), D), OneMinusE), Mul(W, X, X));
    const FString R = Add(W, Mul(W, Mul(W, Mul(W, Mul(W, TEXT("3.0"), Alpha), D), Sub(W, D, OneMinusE)), X), Mul(W, Mul(W, X, X), X));
    const FString Root = OfOne(W, TEXT("Sqrt"), Add(W, Mul(W, Mul(W, Q, Q), Q), Mul(W, R, R)));
    const FString Wc = W.Pure(TEXT("MultiplyMultiply_FloatFloat"), MathLib, {{TEXT("Base"), Add(W, Root, R)}, {TEXT("Exp"), Num(2.0 / 3.0)}});
    const FString Cubic = Add(W, Add(W, Mul(W, Wc, Wc), Mul(W, Wc, Q)), Mul(W, Q, Q));
    W.Set(Vars::LocalE, Div(W, Add(W, Div(W, Mul(W, Mul(W, TEXT("2.0"), R), Wc), Cubic), X), D));
    const FString E1 = W.Get(Vars::LocalE);
    const FString Se = Mul(W, Ecc, Sin(W, E1)), Ce = Mul(W, Ecc, Cos(W, E1)); // f2 = e sin E, f3 = e cos E, f4 = -f2
    const FString F0 = Sub(W, Sub(W, E1, Se), X);
    const FString F1 = Sub(W, TEXT("1.0"), Ce);
    const FString Minus = Sub(W, TEXT("0.0"), F0);
    const FString D3 = Div(W, Minus, Sub(W, F1, Div(W, Mul(W, F0, Se), Mul(W, TEXT("2.0"), F1))));
    const FString D4 = Div(W, Minus, Add(W, Add(W, F1, Mul(W, Mul(W, D3, Se), TEXT("0.5"))), Div(W, Mul(W, Mul(W, D3, D3), Ce), TEXT("6.0"))));
    const FString D4Sq = Mul(W, D4, D4);
    const FString D5 = Div(W, Minus, Sub(W, Add(W, Add(W, F1, Mul(W, Mul(W, D4, Se), TEXT("0.5"))), Div(W, Mul(W, D4Sq, Ce), TEXT("6.0"))),
                                      Div(W, Mul(W, Mul(W, D4Sq, D4), Se), TEXT("24.0"))));
    W.Set(Vars::LocalE, Mul(W, OfOne(W, TEXT("SignOfFloat"), W.Get(Vars::LocalM)), Add(W, E1, D5)));
}

FSteps StepSteps()
{
    FWriter W(TEXT("os"), TEXT("$fos.then"));
    const FString Index = TEXT("$fos.Index");
    StepMeanAnomaly(W, Index);
    StepKepler(W, Index);
    const FString E = W.Get(Vars::LocalE);
    const FString X = Mul(W, W.At(Vars::A, Index), Sub(W, Cos(W, E), W.At(Vars::E, Index)));
    const FString Y = Mul(W, W.At(Vars::B, Index), Sin(W, E));
    const FString Parent = W.At(Vars::Parent, Index);
    const FString ParentAt = W.Pure(TEXT("K2_GetActorLocation"), ActorLib, {{TEXT("self"), W.At(Vars::Bodies, W.Op(TEXT("Max"), Parent, TEXT("0")))}});
    const FString Origin = W.Pure(TEXT("SelectVector"), MathLib,
                                  {{TEXT("A"), W.Get(Vars::CentreAt)}, {TEXT("B"), ParentAt}, {TEXT("bPickA"), W.Op(TEXT("Less_IntInt"), Parent, TEXT("0"))}});
    const FString Offset = W.Op(TEXT("Add_VectorVector"), Times(W, Vec(W, Vars::Px, Vars::Py, Vars::Pz, Index), X), Times(W, Vec(W, Vars::Qx, Vars::Qy, Vars::Qz, Index), Y));
    W.Call(TEXT("K2_SetActorLocation"), ActorLib,
           {{TEXT("self"), W.At(Vars::Bodies, Index)}, {TEXT("NewLocation"), W.Op(TEXT("Add_VectorVector"), Origin, Offset)}, {TEXT("bSweep"), TEXT("false")},
            {TEXT("bTeleport"), TEXT("true")}});
    return W.S;
}

FSteps TickSteps()
{
    FWriter W(TEXT("ot"), TEXT("$orbit_tick.then"));
    W.Set(Vars::Clock, Add(W, W.Get(Vars::Clock), Mul(W, TEXT("$orbit_tick_event.DeltaSeconds"), W.Get(Vars::TimeScale))));
    const FString NoCentre = W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), W.Get(Vars::Centre)}}));
    W.Set(Vars::CentreAt, W.Pure(TEXT("K2_GetActorLocation"), ActorLib, {{TEXT("self"), W.Get(Vars::Centre)}}));
    W.Open.Add(NoCentre);
    W.ForRange(TEXT("0"), W.Pure(TEXT("Array_LastIndex"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Bodies)}}), [&W](const FString& Index) {
        W.Call(TEXT("OrbitStep"), FString(), {{TEXT("Index"), Index}, {TEXT("Time"), W.Get(Vars::Clock)}});
    });
    return W.S;
}

TSharedPtr<FJsonValue> Local(const TCHAR* Name, const TCHAR* Type)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("name"), Name);
    Out->SetStringField(TEXT("type"), Type);
    return MakeShared<FJsonValueObject>(Out);
}
} // namespace

TSharedPtr<FJsonObject> DirectorRecipe(const FSystem& System)
{
    TArray<double> A, E, B, N, M0, Px, Py, Pz, Qx, Qy, Qz;
    TArray<int32> Parents;
    TArray<double> Radii;
    for (const FBody& Body : System.Bodies)
    {
        A.Add(Body.El.A);
        E.Add(Body.El.E);
        B.Add(Body.B);
        N.Add(Body.N);
        M0.Add(Body.El.M0);
        Px.Add(Body.P.X), Py.Add(Body.P.Y), Pz.Add(Body.P.Z), Qx.Add(Body.Q.X), Qy.Add(Body.Q.Y), Qz.Add(Body.Q.Z);
        Parents.Add(Body.Parent);
        Radii.Add(Body.RadiusCm);
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("description"), TEXT("Orbit director: bodies on Kepler orbits about a centre or about one another, moved every tick."));
    Out->SetStringField(TEXT("tag"), Tag);
    TArray<TSharedPtr<FJsonValue>> Variables = {Variable(Vars::Recipe, TEXT("Int"), FString::FromInt(RecipeVersion), false, Category),
                        Variable(Vars::Bodies, TEXT("Array:Object:/Script/Engine.Actor"), FString(), true, Category),
                        Variable(Vars::Centre, TEXT("Object:/Script/Engine.Actor"), FString(), true, Category),
                        Variable(Vars::CentreAt, TEXT("Vector"),
                                 FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"), *Num(System.CentreAt.X), *Num(System.CentreAt.Y), *Num(System.CentreAt.Z)), true, Category),
                        Variable(Vars::TimeScale, TEXT("Double"), Num(System.TimeScale), true, Category),
                        Variable(Vars::CentreRadius, TEXT("Double"), Num(System.CentreRadiusCm), true, Category),
                        Variable(Vars::KeepOut, TEXT("Double"), Num(System.KeepOutCm), true, Category), Reals(Vars::Radii, Radii, Category),
                        Variable(Vars::Clock, TEXT("Double"), TEXT("0.0"), false, Category), Ints(Vars::Parent, Parents, Category), Reals(Vars::A, A, Category),
                        Reals(Vars::E, E, Category), Reals(Vars::B, B, Category), Reals(Vars::N, N, Category), Reals(Vars::M0, M0, Category),
                        Reals(Vars::Px, Px, Category), Reals(Vars::Py, Py, Category), Reals(Vars::Pz, Pz, Category), Reals(Vars::Qx, Qx, Category),
                        Reals(Vars::Qy, Qy, Category), Reals(Vars::Qz, Qz, Category)};
    McpPhysicsDirector::AddBuildVariables(Variables, Vars::Build, Category);
    Out->SetArrayField(TEXT("variables"), Variables);
    const TSharedPtr<FJsonValue> Step = Function(TEXT("fos"), TEXT("OrbitStep"), {Pin(TEXT("Index"), TEXT("Int")), Pin(TEXT("Time"), TEXT("Double"))}, {}, false, StepSteps());
    Step->AsObject()->SetArrayField(TEXT("localVariables"), {Local(Vars::LocalM, TEXT("Double")), Local(Vars::LocalE, TEXT("Double"))});
    Step->AsObject()->SetBoolField(TEXT("isPublic"), true);
    Out->SetArrayField(TEXT("functions"), {Step});
    const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
    Hook->SetStringField(TEXT("id"), TEXT("orbit_tick"));
    Hook->SetStringField(TEXT("event"), TEXT("ReceiveTick"));
    const TSharedPtr<FJsonObject> Begin = MakeShared<FJsonObject>();
    Begin->SetStringField(TEXT("id"), TEXT("orbit_begin"));
    Begin->SetStringField(TEXT("event"), TEXT("ReceiveBeginPlay"));
    Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook), MakeShared<FJsonValueObject>(Begin)});
    FWriter Check(TEXT("ob"), TEXT("$orbit_begin.then"));
    McpPhysicsDirector::AddBuildCheck(Check, Vars::Build,
                                      TEXT("Orbit director: this level does not hold the bodies its Blueprint's system was compiled for (that compile's level step was "
                                           "undone, or the level was not saved after it), so it moves nothing. Run compile_orbits again."));
    TArray<TSharedPtr<FJsonValue>> Graph = TickSteps().Out;
    Graph.Append(Check.S.Out);
    Out->SetArrayField(TEXT("eventGraph"), Graph);
    return Out;
}
} // namespace McpOrbit
