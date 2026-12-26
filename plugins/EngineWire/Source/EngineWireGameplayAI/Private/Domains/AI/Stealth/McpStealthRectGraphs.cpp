// Copyright (c) 2025 EngineWire Contributors
// StealthRectLight(Light, At): a rect light's lux at At into StealthLightPart (0 outside its radius, behind it, or
// hidden by its barn doors) and its centre into StealthShadowEnd, operation for operation as RectLux in
// McpStealthSenses.cpp: the rect its barn doors leave visible (GetRect in RectLight.ush), its corners clipped to the
// hemisphere of a target facing that rect's centre, Lambert's polygon formula over them, times the luminance.
#include "Domains/AI/Stealth/McpStealthGraphs.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpStealth::Graph {
namespace {
const TCHAR *const RectClass = TEXT("/Script/Engine.RectLightComponent");
const TCHAR *const RectBase = TEXT("/Script/Engine.LightComponentBase");
const TCHAR *const RectLocal = TEXT("/Script/Engine.LocalLightComponent");
const TCHAR *const RectScene = TEXT("/Script/Engine.SceneComponent");

FString RFn(FWriter &W, const TCHAR *Fn, const FString &A) { return W.Pure(Fn, MathLib, {{TEXT("A"), A}}); }
FString RMax(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("FMax"), A, B); }
FString RScale(FWriter &W, const FString &V, const FString &K) { return W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), V}, {TEXT("B"), K}}); }
FString RDot(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("Dot_VectorVector"), A, B); }
FString RNormal(FWriter &W, const FString &A) { return W.Pure(TEXT("Normal"), MathLib, {{TEXT("A"), A}, {TEXT("Tolerance"), TEXT("1e-08")}}); }
FString RVec2(FWriter &W, const FString &X, const FString &Y) { return W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("X"), X}, {TEXT("Y"), Y}}); }
FString RSelect(FWriter &W, const FString &A, const FString &B, const FString &PickA) {
  return W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), A}, {TEXT("B"), B}, {TEXT("bPickA"), PickA}});
}
FString RNext(FWriter &W, const FString &Element, const TCHAR *Array) {
  const FString Length = W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}});
  return W.At(Array, W.Op(TEXT("Percent_IntInt"), W.Op(TEXT("Add_IntInt"), IndexOf(Element), TEXT("1")), Length));
}
void RPush(FWriter &W, const TCHAR *Array, const FString &Item) { W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}, {TEXT("NewItem"), Item}}); }
} // namespace

FSteps RectFunction() {
  FWriter W(TEXT("sr"), TEXT("$fsr.then"));
  const FString Light = TEXT("$fsr.Light"), At = TEXT("$fsr.At");
  W.Set(Vars::Part, TEXT("0.0"));
  const FString P = W.Pure(TEXT("K2_GetComponentLocation"), RectScene, {{TEXT("self"), Light}});
  W.Set(Vars::RectWay, VSub(W, P, At));
  const FString Way = W.Get(Vars::RectWay);
  const FString Dsq = W.Pure(TEXT("VSizeSquared"), MathLib, {{TEXT("A"), Way}});
  const FString R = Member(W, Light, TEXT("AttenuationRadius"), RectLocal);
  const FString RR = Mul(W, R, R);
  const FString Ax1 = W.Pure(TEXT("GetUpVector"), RectScene, {{TEXT("self"), Light}});
  const FString Ax2 = RFn(W, TEXT("NegateVector"), W.Pure(TEXT("GetForwardVector"), RectScene, {{TEXT("self"), Light}}));
  const FString Ax0 = W.Op(TEXT("Cross_VectorVector"), Ax1, Ax2);
  const FString Sz = RDot(W, Ax2, Way);
  W.If(And(W, W.Op(TEXT("Less_DoubleDouble"), Dsq, RR), W.Op(TEXT("Greater_DoubleDouble"), Sz, TEXT("0.0"))));
  const FString Wd = RMax(W, TEXT("1.0"), Member(W, Light, TEXT("SourceWidth"), RectClass));
  const FString Ht = RMax(W, TEXT("1.0"), Member(W, Light, TEXT("SourceHeight"), RectClass));
  const FString Ex = Mul(W, TEXT("0.5"), Wd), Ey = Mul(W, TEXT("0.5"), Ht);
  W.Set(Vars::RectMin, RVec2(W, Sub(W, TEXT("0.0"), Ex), Sub(W, TEXT("0.0"), Ey)));
  W.Set(Vars::RectMax, RVec2(W, Ex, Ey));
  // Its barn doors: how much of each side they hide from At.
  const FString CosT = RFn(W, TEXT("Cos"), Mul(W, Clamp(W, Member(W, Light, TEXT("BarnDoorAngle"), RectClass), TEXT("0.0"), TEXT("88.0")), Num(UE_DOUBLE_PI / 180.0)));
  const FString Open = W.If(W.Op(TEXT("Greater_DoubleDouble"), CosT, TEXT("0.035")));
  const FString Len = RMax(W, TEXT("0.1"), Member(W, Light, TEXT("BarnDoorLength"), RectClass));
  const FString Reach = Mul(W, CosT, Len);
  const FString Depth = W.Op(TEXT("FMin"), Sz, Reach);
  const FString Db = Mul(W, Mul(W, RFn(W, TEXT("Sqrt"), Sub(W, TEXT("1.0"), Mul(W, CosT, CosT))), Len), Div(W, Depth, RMax(W, TEXT("0.0001"), Reach)));
  const FString CosEta = RMax(W, Sub(W, Sz, Depth), TEXT("0.001"));
  const auto Side = [&](const FString &S, const FString &Ext, bool bMax) {
    const FString Sign = RFn(W, TEXT("SignOfFloat"), S);
    const FString Edge = Add(W, Ext, Db);
    const FString Clamped = Mul(W, Sign, RMax(W, RFn(W, TEXT("Abs"), S), Edge));
    const FString Ds = Mul(W, Depth, Div(W, RFn(W, TEXT("Abs"), Sub(W, Clamped, Mul(W, Sign, Edge))), CosEta));
    const FString Cut = Mul(W, Sub(W, Ds, Db), RMax(W, TEXT("0.0"), bMax ? Sign : Sub(W, TEXT("0.0"), Sign)));
    return Clamp(W, bMax ? Sub(W, Ext, Cut) : Add(W, Sub(W, TEXT("0.0"), Ext), Cut), Sub(W, TEXT("0.0"), Ext), Ext);
  };
  const FString Sx = RDot(W, Ax0, Way), Sy = RDot(W, Ax1, Way);
  W.Set(Vars::RectMin, RVec2(W, Side(Sx, Ex, false), Side(Sy, Ey, false)));
  W.Set(Vars::RectMax, RVec2(W, Side(Sx, Ex, true), Side(Sy, Ey, true)));
  W.Open.Add(Open);
  const FString Min = W.Get(Vars::RectMin), Mx = W.Get(Vars::RectMax);
  const FString Wide = Sub(W, Part(W, Mx, TEXT("X")), Part(W, Min, TEXT("X"))), Tall = Sub(W, Part(W, Mx, TEXT("Y")), Part(W, Min, TEXT("Y")));
  W.If(And(W, W.Op(TEXT("Greater_DoubleDouble"), Wide, TEXT("0.0")), W.Op(TEXT("Greater_DoubleDouble"), Tall, TEXT("0.0"))));
  const FString Mid = RScale(W, VAdd(W, Min, Mx), TEXT("0.5"));
  W.Set(Vars::RectOrigin, VSub(W, VSub(W, Way, RScale(W, Ax0, Part(W, Mid, TEXT("X")))), RScale(W, Ax1, Part(W, Mid, TEXT("Y")))));
  const FString O = W.Get(Vars::RectOrigin);
  const FString Hx = RScale(W, Ax0, Mul(W, TEXT("0.5"), Wide)), Hy = RScale(W, Ax1, Mul(W, TEXT("0.5"), Tall));
  W.Set(Vars::RectNormal, RNormal(W, O));
  const FString N = W.Get(Vars::RectNormal);
  for (const TCHAR *Array : {Vars::RectCorners, Vars::RectClipped}) {
    W.Call(TEXT("Array_Clear"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}});
  }
  RPush(W, Vars::RectCorners, VSub(W, VSub(W, O, Hx), Hy));
  RPush(W, Vars::RectCorners, VSub(W, VAdd(W, O, Hx), Hy));
  RPush(W, Vars::RectCorners, VAdd(W, VAdd(W, O, Hx), Hy));
  RPush(W, Vars::RectCorners, VAdd(W, VSub(W, O, Hx), Hy));
  // Clipped to the hemisphere At faces.
  W.ForEach(W.Get(Vars::RectCorners), [&](const FString &A) {
    const FString B = RNext(W, A, Vars::RectCorners);
    const FString Da = RDot(W, A, N), Dn = RDot(W, B, N);
    const FString AIn = W.Op(TEXT("GreaterEqual_DoubleDouble"), Da, TEXT("0.0"));
    const FString Out = W.If(AIn);
    RPush(W, Vars::RectClipped, A);
    W.Open.Add(Out);
    const FString Same = W.If(W.Op(TEXT("NotEqual_BoolBool"), AIn, W.Op(TEXT("GreaterEqual_DoubleDouble"), Dn, TEXT("0.0"))));
    RPush(W, Vars::RectClipped, VAdd(W, A, RScale(W, VSub(W, B, A), Div(W, Da, Sub(W, Da, Dn)))));
    W.Open.Add(Same);
  });
  W.Set(Vars::RectSum, TEXT("0.0"));
  W.ForEach(W.Get(Vars::RectClipped), [&](const FString &A) {
    const FString B = RNext(W, A, Vars::RectClipped);
    const FString Cos = Clamp(W, RDot(W, RNormal(W, A), RNormal(W, B)), TEXT("-1.0"), TEXT("1.0"));
    W.Set(Vars::RectSum, Add(W, W.Get(Vars::RectSum), Mul(W, RFn(W, TEXT("Acos"), Cos), RDot(W, RNormal(W, W.Op(TEXT("Cross_VectorVector"), A, B)), N))));
  });
  // Its brightness as URectLightComponent::ComputeLightBrightness gives it, over its area.
  const FString I = Member(W, Light, TEXT("Intensity"), RectBase);
  const FString Units = Member(W, Light, TEXT("IntensityUnits"), RectLocal);
  const auto Is = [&](const TCHAR *Unit) { return W.Op(TEXT("EqualEqual_ByteByte"), Units, Unit); };
  const FString Raw = Mul(W, Member(W, Light, TEXT("SourceWidth"), RectClass), Member(W, Light, TEXT("SourceHeight"), RectClass));
  const FString Ev = Mul(W, W.Pure(TEXT("MultiplyMultiply_FloatFloat"), MathLib, {{TEXT("Base"), TEXT("2.0")}, {TEXT("Exp"), I}}), TEXT("10000.0"));
  const FString Bright = RSelect(W, Mul(W, I, TEXT("10000.0")),
                                RSelect(W, Mul(W, I, Num(10000.0 / UE_DOUBLE_PI)), RSelect(W, Ev, RSelect(W, Mul(W, I, Raw), Mul(W, I, TEXT("16.0")), Is(TEXT("4"))), Is(TEXT("3"))), Is(TEXT("2"))),
                                Is(TEXT("1")));
  const FString Window = W.Pure(TEXT("Square"), MathLib, {{TEXT("A"), Clamp(W, Sub(W, TEXT("1.0"), W.Pure(TEXT("Square"), MathLib, {{TEXT("A"), Div(W, Dsq, RR)}})), TEXT("0.0"), TEXT("1.0"))}});
  W.Set(Vars::Part, Mul(W, Mul(W, Div(W, Bright, Mul(W, Wd, Ht)), Mul(W, TEXT("0.5"), RFn(W, TEXT("Abs"), W.Get(Vars::RectSum)))), Window));
  W.Set(Vars::ShadowEnd, P);
  return W.S;
}
} // namespace McpStealth::Graph
