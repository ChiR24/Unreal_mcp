// Copyright (c) 2025 EngineWire Contributors
//
// The soil director as a behaviour recipe (McpSoilDirector.h). Each body passes through the ground by a joint of its
// own placed with it (McpSoilBuild.cpp), so the director changes no collision. BeginPlay first checks that the level
// holds the build this graph was written for (McpPhysicsDirector::AddBuildCheck): the graph bakes the grid and bodies.

#include "Soil/McpSoilDirector.h"
#include "Soil/McpSoilModel.h"

namespace McpSoil
{
namespace
{
using namespace McpRecipeSteps;
const FString SoilCategory = TEXT("Soil");
const TCHAR* const PrimClass = TEXT("/Script/Engine.PrimitiveComponent");

FString SoilInt(int32 V) { return FString::FromInt(V); }
FExpr SoilPin(FWriter& W, const FString& Pin) { return FExpr(W, Pin); }
FString SoilBreak(FWriter& W, const FString& Vector, const TCHAR* Axis)
{
    const FString Id = W.Id();
    W.S.Call(Id, TEXT("BreakVector"), MathLib);
    W.S.Link(Vector, FWriter::PinOf(Id, TEXT("InVec")));
    return FWriter::PinOf(Id, Axis);
}
FString SoilVector(FWriter& W, const FString& X, const FString& Y, const FString& Z) { return W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("X"), X}, {TEXT("Y"), Y}, {TEXT("Z"), Z}}); }
FString SoilAbs(FWriter& W, const FString& A) { return W.Pure(TEXT("Abs"), MathLib, {{TEXT("A"), A}}); }
FString SoilAnd(FWriter& W, const FString& A, const FString& B) { return W.Pure(TEXT("BooleanAND"), MathLib, {{TEXT("A"), A}, {TEXT("B"), B}}); }
/** The cell index range a footprint of half size Reach around Centre covers along one axis. */
FString SoilCellOf(FWriter& W, const FString& Centre, double Shift, double Origin, double Cell, int32 Count)
{
    const FString Raw = W.Pure(TEXT("FFloor"), MathLib, {{TEXT("A"), W.Op(TEXT("Divide_DoubleDouble"), W.Op(TEXT("Subtract_DoubleDouble"), W.Op(TEXT("Add_DoubleDouble"), Centre, Num(Shift)), Num(Origin)), Num(Cell))}});
    return W.Pure(TEXT("Clamp"), MathLib, {{TEXT("Value"), Raw}, {TEXT("Min"), TEXT("0")}, {TEXT("Max"), SoilInt(Count - 1)}});
}

void BeginSteps(FWriter& W)
{
    const TCHAR* const Names[] = {Vars::Kc, Vars::Kphi, Vars::N};
    for (int32 A = 0; A < 3; ++A)
    {
        W.Set(Names[A], W.Pure(TEXT("RandomFloatInRange"), MathLib, {{TEXT("Min"), W.At(Vars::Lo, SoilInt(A))}, {TEXT("Max"), W.At(Vars::Hi, SoilInt(A))}}));
    }
    W.Call(TEXT("SetActorHiddenInGame"), TEXT("/Script/Engine.Actor"), {{TEXT("self"), W.Get(Vars::Ground)}, {TEXT("bNewHidden"), TEXT("true")}});
}

/** One body's tick: force while in the soil, and the rut under it. */
void BodySteps(FWriter& W, const FSpec& Spec, const FBody& B, const FSinkage& S, int32 K)
{
    const FString Comp = W.At(Vars::Bodies, SoilInt(K));
    const FString Loc = W.Pure(TEXT("K2_GetComponentLocation"), TEXT("/Script/Engine.SceneComponent"), {{TEXT("self"), Comp}});
    const FString X = SoilBreak(W, Loc, TEXT("X")), Y = SoilBreak(W, Loc, TEXT("Y")), Zc = SoilBreak(W, Loc, TEXT("Z"));
    const FExpr Sink = FExpr(B.SurfaceZ + B.LowCm) - SoilPin(W, Zc);
    W.Set(FString::Printf(TEXT("%s%d"), Vars::SinkPrefix, K), Sink.Ref());
    const FString Else = W.If(W.Op(TEXT("Greater_DoubleDouble"), Sink.Ref(), TEXT("0.0")));
    // the soil's push, the same law the proof bounds, less the settling damping
    const FExpr Depth = B.Shape == EShape::Wheel ? McpFire::Min(Sink, FExpr(0.999 * B.RadiusCm)) : Sink;
    const FExpr Force = BodyForce<FExpr>(B, Depth, SoilPin(W, W.Get(Vars::Kc)), SoilPin(W, W.Get(Vars::Kphi)), SoilPin(W, W.Get(Vars::N)));
    const FString Vz = SoilBreak(W, W.CallFor(TEXT("GetPhysicsLinearVelocity"), PrimClass, {{TEXT("self"), Comp}}), TEXT("Z"));
    const FExpr Up = McpFire::Max(Force - FExpr(S.Damping) * SoilPin(W, Vz), FExpr(0.0));
    W.Call(TEXT("AddForce"), PrimClass, {{TEXT("self"), Comp}, {TEXT("Force"), SoilVector(W, TEXT("0.0"), TEXT("0.0"), Up.Ref())}, {TEXT("bAccelChange"), TEXT("false")}});
    // the rut: every cell the footprint covers, lowered to the body's depth there
    const double Reach = B.Shape == EShape::Plate ? FMath::Max(B.Half.X, B.Half.Y) : FMath::Max(B.RadiusCm, 0.5 * B.WidthCm);
    const FString Ix0 = SoilCellOf(W, X, -Reach, Spec.Min.X, Spec.CellCm, Spec.Nx), Ix1 = SoilCellOf(W, X, Reach, Spec.Min.X, Spec.CellCm, Spec.Nx);
    const FString Iy0 = SoilCellOf(W, Y, -Reach, Spec.Min.Y, Spec.CellCm, Spec.Ny), Iy1 = SoilCellOf(W, Y, Reach, Spec.Min.Y, Spec.CellCm, Spec.Ny);
    W.ForRange(Iy0, Iy1, [&](const FString& Iy) {
        W.ForRange(Ix0, Ix1, [&](const FString& Ix) {
            const FString Cell = W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Multiply_IntInt"), Iy, SoilInt(Spec.Nx)), Ix);
            auto Centre = [&W, &Spec](const FString& I, double Origin) {
                return W.Op(TEXT("Add_DoubleDouble"), W.Op(TEXT("Multiply_DoubleDouble"), W.Pure(TEXT("Conv_IntToDouble"), MathLib, {{TEXT("InInt"), I}}), Num(Spec.CellCm)), Num(Origin + 0.5 * Spec.CellCm));
            };
            const FString Cx = Centre(Ix, Spec.Min.X), Cy = Centre(Iy, Spec.Min.Y);
            const FExpr Dx = SoilPin(W, Cx) - SoilPin(W, X), Dy = SoilPin(W, Cy) - SoilPin(W, Y);
            FString Inside;
            FExpr Here = Sink;
            if (B.Shape == EShape::Plate)
            {
                Inside = SoilAnd(W, W.Op(TEXT("LessEqual_DoubleDouble"), SoilAbs(W, Dx.Ref()), Num(B.Half.X)), W.Op(TEXT("LessEqual_DoubleDouble"), SoilAbs(W, Dy.Ref()), Num(B.Half.Y)));
            }
            else
            {
                const FExpr Along = Dx * FExpr(B.Axle.X) + Dy * FExpr(B.Axle.Y), Across = Dx * FExpr(-B.Axle.Y) + Dy * FExpr(B.Axle.X);
                Inside = SoilAnd(W, W.Op(TEXT("LessEqual_DoubleDouble"), SoilAbs(W, Along.Ref()), Num(0.5 * B.WidthCm)), W.Op(TEXT("Less_DoubleDouble"), SoilAbs(W, Across.Ref()), Num(B.RadiusCm)));
                Here = Sink - (FExpr(B.RadiusCm) - McpFire::FireSqrt(FExpr(B.RadiusCm * B.RadiusCm) - Across * Across));
            }
            W.If(SoilAnd(W, Inside, W.Op(TEXT("Greater_DoubleDouble"), Here.Ref(), W.At(Vars::Depth, Cell))));
            W.Call(TEXT("Array_Set"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Depth)}, {TEXT("Index"), Cell}, {TEXT("Item"), Here.Ref()}, {TEXT("bSizeToFit"), TEXT("false")}});
            const FString Place = W.Pure(TEXT("MakeTransform"), MathLib,
                                         {{TEXT("Location"), SoilVector(W, Cx, Cy, (FExpr(CellZ(Spec, 0.0)) - Here).Ref())},
                                          {TEXT("Scale"), SoilVector(W, Num(Spec.CellCm / 100.0), Num(Spec.CellCm / 100.0), Num(CellThicknessCm / 100.0))}});
            W.Call(TEXT("UpdateInstanceTransform"), TEXT("/Script/Engine.InstancedStaticMeshComponent"),
                   {{TEXT("self"), W.Get(Vars::Cells)}, {TEXT("InstanceIndex"), Cell}, {TEXT("NewInstanceTransform"), Place}, {TEXT("bWorldSpace"), TEXT("true")},
                    {TEXT("bMarkRenderStateDirty"), TEXT("true")}, {TEXT("bTeleport"), TEXT("true")}});
        });
    });
    // the rut under the body's centre
    const FString Middle = W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Multiply_IntInt"), SoilCellOf(W, Y, 0.0, Spec.Min.Y, Spec.CellCm, Spec.Ny), SoilInt(Spec.Nx)),
                                SoilCellOf(W, X, 0.0, Spec.Min.X, Spec.CellCm, Spec.Nx));
    W.Set(FString::Printf(TEXT("%s%d"), Vars::RutPrefix, K), W.At(Vars::Depth, Middle));
    W.Open.Add(Else);
}

TSharedPtr<FJsonValue> SoilHook(const TCHAR* Id, const TCHAR* Event)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("id"), Id), Out->SetStringField(TEXT("event"), Event);
    return MakeShared<FJsonValueObject>(Out);
}
} // namespace

TSharedPtr<FJsonObject> DirectorRecipe(const FSpec& Spec, const TArray<FSinkage>& Sink)
{
    FWriter Begin(TEXT("sb"), TEXT("$soil_begin.then"));
    McpPhysicsDirector::AddBuildCheck(Begin, Vars::Build,
                                      TEXT("Soil director: this level does not hold the soil its Blueprint was compiled for (that compile's level step was undone, or the "
                                           "level was not saved after it), so it holds no body up. Run compile_soil_sinkage again."));
    BeginSteps(Begin);
    FWriter Tick(TEXT("st"), TEXT("$soil_tick.then"));
    for (int32 K = 0; K < Spec.Bodies.Num(); ++K)
    {
        BodySteps(Tick, Spec, Spec.Bodies[K], Sink[K], K);
    }
    TArray<double> Zeros;
    Zeros.Init(0.0, Spec.Nx * Spec.Ny);
    TArray<TSharedPtr<FJsonValue>> Variables = {
        Reals(Vars::Lo, {Spec.Soil.Kc.Lo, Spec.Soil.Kphi.Lo, Spec.Soil.N.Lo}, SoilCategory), Reals(Vars::Hi, {Spec.Soil.Kc.Hi, Spec.Soil.Kphi.Hi, Spec.Soil.N.Hi}, SoilCategory),
        Variable(Vars::Kc, TEXT("Double"), Num(Spec.Soil.Kc.Mid()), true, SoilCategory), Variable(Vars::Kphi, TEXT("Double"), Num(Spec.Soil.Kphi.Mid()), true, SoilCategory),
        Variable(Vars::N, TEXT("Double"), Num(Spec.Soil.N.Mid()), true, SoilCategory),
        Variable(Vars::Bodies, TEXT("Array:Object:/Script/Engine.PrimitiveComponent"), FString(), true, SoilCategory),
        Variable(Vars::Cells, TEXT("Object:/Script/Engine.InstancedStaticMeshComponent"), FString(), true, SoilCategory), Reals(Vars::Depth, Zeros, SoilCategory),
        Variable(Vars::Ground, TEXT("Object:/Script/Engine.Actor"), FString(), true, SoilCategory)};
    McpPhysicsDirector::AddBuildVariables(Variables, Vars::Build, SoilCategory);
    for (int32 K = 0; K < Spec.Bodies.Num(); ++K)
    {
        Variables.Add(Variable(FString::Printf(TEXT("%s%d"), Vars::SinkPrefix, K), TEXT("Double"), TEXT("0.0"), true, SoilCategory));
        Variables.Add(Variable(FString::Printf(TEXT("%s%d"), Vars::RutPrefix, K), TEXT("Double"), TEXT("0.0"), true, SoilCategory));
    }
    TArray<TSharedPtr<FJsonValue>> Graph = Begin.S.Out;
    Graph.Append(Tick.S.Out);
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("description"), TEXT("Soil director: Bekker's pressure-sinkage law holds each body up, and the heightfield takes the rut it leaves."));
    Out->SetStringField(TEXT("tag"), Tag);
    Out->SetArrayField(TEXT("variables"), Variables);
    Out->SetArrayField(TEXT("hooks"), {SoilHook(TEXT("soil_begin"), TEXT("ReceiveBeginPlay")), SoilHook(TEXT("soil_tick"), TEXT("ReceiveTick"))});
    Out->SetArrayField(TEXT("eventGraph"), Graph);
    return Out;
}
} // namespace McpSoil
