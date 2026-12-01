// Copyright (c) 2025 EngineWire Contributors
// StealthBodyLight(At, HalfHeight): the light on a target's body, into StealthLux and StealthLit, operation for
// operation as BodyLux (McpStealthSenses.cpp) and BodyPoint (McpStealthModel.cpp): StealthLight at each of its
// StealthLightSamples points, spaced evenly from StealthBodySpan of HalfHeight below At to as far above (one point: At
// alone), their lux summed and taken over the count, and the sight factor that mean gives.
#include "Domains/AI/Stealth/McpStealthGraphs.h"

namespace McpStealth::Graph {
FSteps BodyLightFunction() {
  FWriter W(TEXT("sk"), TEXT("$fsk.then"));
  const FString At = TEXT("$fsk.At"), Half = TEXT("$fsk.HalfHeight");
  const FString ToDouble = TEXT("Conv_IntToDouble");
  W.Set(Vars::BodySum, TEXT("0.0"));
  const FString Samples = W.Get(Vars::LightSamples);
  const FString Loop = W.Id();
  W.Feed(Loop, W.S.Node(Loop, TEXT("ForLoop")), {{TEXT("FirstIndex"), TEXT("0")}, {TEXT("LastIndex"), W.Op(TEXT("Subtract_IntInt"), Samples, TEXT("1"))}});
  W.Join(Loop);
  W.Open = {FWriter::PinOf(Loop, TEXT("LoopBody"))};
  const FString Index = W.Pure(ToDouble, MathLib, {{TEXT("InInt"), FWriter::PinOf(Loop, TEXT("Index"))}});
  const FString Last = W.Pure(ToDouble, MathLib, {{TEXT("InInt"), W.Pure(TEXT("Max"), MathLib, {{TEXT("A"), W.Op(TEXT("Subtract_IntInt"), W.Get(Vars::LightSamples), TEXT("1"))}, {TEXT("B"), TEXT("1")}})}});
  const FString Share = Sub(W, Mul(W, TEXT("2.0"), Div(W, Index, Last)), TEXT("1.0"));
  const FString Rise = W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), Mul(W, Mul(W, Half, W.Get(Vars::BodySpan)), Share)}, {TEXT("B"), TEXT("0.0")},
                                                             {TEXT("bPickA"), W.Op(TEXT("Greater_IntInt"), W.Get(Vars::LightSamples), TEXT("1"))}});
  W.Call(TEXT("StealthLight"), FString(), {{TEXT("At"), VAdd(W, At, Up(W, Rise))}});
  W.Set(Vars::BodySum, Add(W, W.Get(Vars::BodySum), W.Get(Vars::Lux)));
  W.Open = {FWriter::PinOf(Loop, TEXT("Completed"))};
  W.Set(Vars::Lux, Div(W, W.Get(Vars::BodySum), W.Pure(ToDouble, MathLib, {{TEXT("InInt"), W.Get(Vars::LightSamples)}})));
  SetLit(W);
  return W.S;
}
} // namespace McpStealth::Graph
