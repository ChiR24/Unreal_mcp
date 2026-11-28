// Copyright (c) 2025 EngineWire Contributors
//
// The orbit director as a behaviour recipe (McpBlueprintBehaviour::Author), with plain engine nodes only, so the
// orbits run in a packaged game with no plugin code:
//   Event Tick: OrbitClock += DeltaSeconds * OrbitTimeScale; the centre actor's location is read into OrbitCentreAt;
//     OrbitStep(i, OrbitClock) for every body, parents first (the list is ordered so).
//   OrbitStep(Index, Time): M = M0 + n t; Kepler's equation M = E - e sin E by eight Newton steps from E = M + e sin M
//     (for e < 0.9 that is past double precision); the perifocal position a (cos E - e), b sin E along the axes P and
//     Q; plus the parent's location (a body earlier in the list) or the centre; the body is moved there (teleport).
//     The parent read takes index max(parent, 0), so a body about the centre reads no index outside the list.
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Orbits/McpOrbitDirector.h"

namespace McpOrbit
{
namespace
{
using namespace McpRecipeSteps;
const FString Category = TEXT("Orbits");
const TCHAR* const ActorLib = TEXT("/Script/Engine.Actor");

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

/** A ForLoop from First to Last: Body writes the loop body from the index pin; the flow goes on from Completed. */
void ForRange(FWriter& W, const FString& First, const FString& Last, TFunctionRef<void(const FString& Index)> Body)
{
    const FString I = W.Id();
    W.S.Node(I, TEXT("ForLoop"));
    W.Feed(I, W.S.Out.Last()->AsObject(), {{TEXT("FirstIndex"), First}, {TEXT("LastIndex"), Last}});
    W.Join(I, TEXT("execute"));
    W.Open = {FWriter::PinOf(I, TEXT("LoopBody"))};
    Body(FWriter::PinOf(I, TEXT("Index")));
    W.Open = {FWriter::PinOf(I, TEXT("Completed"))};
}

FSteps StepSteps()
{
    FWriter W(TEXT("os"), TEXT("$fos.then"));
    const FString Index = TEXT("$fos.Index");
    const FString Ecc = W.At(Vars::E, Index);
    W.Set(Vars::LocalM, Add(W, W.At(Vars::M0, Index), Mul(W, W.At(Vars::N, Index), TEXT("$fos.Time"))));
    W.Set(Vars::LocalE, Add(W, W.Get(Vars::LocalM), Mul(W, Ecc, Sin(W, W.Get(Vars::LocalM)))));
    ForRange(W, TEXT("0"), TEXT("7"), [&W, &Index](const FString&) {
        const FString E = W.Get(Vars::LocalE);
        const FString G = Sub(W, Sub(W, E, Mul(W, W.At(Vars::E, Index), Sin(W, E))), W.Get(Vars::LocalM));
        const FString Slope = Sub(W, TEXT("1.0"), Mul(W, W.At(Vars::E, Index), Cos(W, E)));
        W.Set(Vars::LocalE, Sub(W, E, W.Op(TEXT("Divide_DoubleDouble"), G, Slope)));
    });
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
    ForRange(W, TEXT("0"), W.Pure(TEXT("Array_LastIndex"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Bodies)}}), [&W](const FString& Index) {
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
        TV3<double> P, Q;
        Axes(Body.El, P, Q);
        A.Add(Body.El.A);
        E.Add(Body.El.E);
        B.Add(Body.El.A * FMath::Sqrt(1.0 - Body.El.E * Body.El.E));
        N.Add(MeanMotion(Body.El.A, Body.ParentMu));
        M0.Add(Body.El.M0);
        Px.Add(P.X), Py.Add(P.Y), Pz.Add(P.Z), Qx.Add(Q.X), Qy.Add(Q.Y), Qz.Add(Q.Z);
        Parents.Add(Body.Parent);
        Radii.Add(Body.RadiusCm);
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("description"), TEXT("Orbit director: bodies on Kepler orbits about a centre or about one another, moved every tick."));
    Out->SetStringField(TEXT("tag"), Tag);
    Out->SetArrayField(TEXT("variables"),
                       {Variable(Vars::Bodies, TEXT("Array:Object:/Script/Engine.Actor"), FString(), true, Category),
                        Variable(Vars::Centre, TEXT("Object:/Script/Engine.Actor"), FString(), true, Category),
                        Variable(Vars::CentreAt, TEXT("Vector"),
                                 FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"), *Num(System.CentreAt.X), *Num(System.CentreAt.Y), *Num(System.CentreAt.Z)), true, Category),
                        Variable(Vars::TimeScale, TEXT("Double"), Num(System.TimeScale), true, Category),
                        Variable(Vars::CentreRadius, TEXT("Double"), Num(System.CentreRadiusCm), true, Category),
                        Variable(Vars::KeepOut, TEXT("Double"), Num(System.KeepOutCm), true, Category), Reals(Vars::Radii, Radii, Category),
                        Variable(Vars::Clock, TEXT("Double"), TEXT("0.0"), false, Category), Ints(Vars::Parent, Parents, Category), Reals(Vars::A, A, Category),
                        Reals(Vars::E, E, Category), Reals(Vars::B, B, Category), Reals(Vars::N, N, Category), Reals(Vars::M0, M0, Category),
                        Reals(Vars::Px, Px, Category), Reals(Vars::Py, Py, Category), Reals(Vars::Pz, Pz, Category), Reals(Vars::Qx, Qx, Category),
                        Reals(Vars::Qy, Qy, Category), Reals(Vars::Qz, Qz, Category)});
    const TSharedPtr<FJsonValue> Step = Function(TEXT("fos"), TEXT("OrbitStep"), {Pin(TEXT("Index"), TEXT("Int")), Pin(TEXT("Time"), TEXT("Double"))}, {}, false, StepSteps());
    Step->AsObject()->SetArrayField(TEXT("localVariables"), {Local(Vars::LocalM, TEXT("Double")), Local(Vars::LocalE, TEXT("Double"))});
    Step->AsObject()->SetBoolField(TEXT("isPublic"), true);
    Out->SetArrayField(TEXT("functions"), {Step});
    const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
    Hook->SetStringField(TEXT("id"), TEXT("orbit_tick"));
    Hook->SetStringField(TEXT("event"), TEXT("ReceiveTick"));
    Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
    Out->SetArrayField(TEXT("eventGraph"), TickSteps().Out);
    return Out;
}
} // namespace McpOrbit
