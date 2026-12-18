// Copyright (c) 2025 EngineWire Contributors
// What the guard's graph writers share (McpStealthGraphs.cpp, McpStealthSenseGraphs.cpp, McpStealthRecipe.cpp): the
// node helpers in the model's operations, and each function's steps.
#pragma once

#include "Domains/AI/Stealth/McpStealth.h"
#include "Domains/AI/Stealth/McpStealthVars.h"

namespace McpStealth::Graph {
using McpRecipeSteps::FSteps;
using McpRecipeSteps::FWriter;
using McpRecipeSteps::MathLib;
using McpRecipeSteps::SystemLib;
using McpRecipeSteps::StaticsLib;
using McpRecipeSteps::ActorClass;
using McpRecipeSteps::ArrayLib;
using McpRecipeSteps::Num;
using McpRecipeSteps::Variable;

inline const TCHAR *const Category = TEXT("Stealth");
inline const TCHAR *const PawnLib = TEXT("/Script/Engine.Pawn");

inline TSharedPtr<FJsonValue> Tunable(const TCHAR *Name, const TCHAR *Type, const FString &Value) { return Variable(Name, Type, Value, true, Category); }
inline TSharedPtr<FJsonValue> State(const TCHAR *Name, const TCHAR *Type, const FString &Value = FString()) { return Variable(Name, Type, Value, false, Category); }
inline FString D(FWriter &W, const TCHAR *Fn, const FString &A, const FString &B) { return W.Op(Fn, A, B); }
inline FString Mul(FWriter &W, const FString &A, const FString &B) { return D(W, TEXT("Multiply_DoubleDouble"), A, B); }
inline FString Add(FWriter &W, const FString &A, const FString &B) { return D(W, TEXT("Add_DoubleDouble"), A, B); }
inline FString Sub(FWriter &W, const FString &A, const FString &B) { return D(W, TEXT("Subtract_DoubleDouble"), A, B); }
inline FString Div(FWriter &W, const FString &A, const FString &B) { return D(W, TEXT("Divide_DoubleDouble"), A, B); }
inline FString Clamp(FWriter &W, const FString &V, const FString &Min, const FString &Max) {
  return W.Pure(TEXT("FClamp"), MathLib, {{TEXT("Value"), V}, {TEXT("Min"), Min}, {TEXT("Max"), Max}});
}
inline FString Part(FWriter &W, const FString &Vector, const TCHAR *Axis) { return W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Vector}}, Axis); }
inline FString Atan2(FWriter &W, const FString &From, const FString &To) {
  return W.Pure(TEXT("DegAtan2"), MathLib, {{TEXT("Y"), Sub(W, Part(W, To, TEXT("Y")), Part(W, From, TEXT("Y")))}, {TEXT("X"), Sub(W, Part(W, To, TEXT("X")), Part(W, From, TEXT("X")))}});
}
inline FString Sin(FWriter &W, const FString &A) { return W.Pure(TEXT("Sin"), MathLib, {{TEXT("A"), A}}); }
inline FString Yawed(FWriter &W, const FString &Yaw) { return W.Pure(TEXT("MakeRotator"), MathLib, {{TEXT("Yaw"), Yaw}}); }
inline FString Distance(FWriter &W, const FString &A, const FString &B) { return W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), A}, {TEXT("V2"), B}}); }
inline FString Location(FWriter &W) { return W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {}); }
inline FString IntEq(FWriter &W, const FString &A, const TCHAR *B) { return W.Op(TEXT("EqualEqual_IntInt"), A, B); }
// The index pin of a ForEach whose element pin is Element.
inline FString IndexOf(const FString &Element) { return Element.Replace(TEXT("Array Element"), TEXT("Array Index")); }
// A pure Cast of Object to Class; its result pin.
inline FString CastTo(FWriter &W, const UClass &Class, const FString &Object) {
  const FString Id = W.Id();
  const TSharedPtr<FJsonObject> Step = W.S.Node(Id, TEXT("Cast"));
  Step->SetStringField(TEXT("targetClass"), Class.GetPathName());
  Step->SetBoolField(TEXT("pure"), true);
  W.S.Link(Object, FWriter::PinOf(Id, TEXT("Object")));
  return FWriter::PinOf(Id, TEXT("As") + Class.GetDisplayNameText().ToString());
}
// A member variable of an object of Class (Object: its pin).
inline FString Member(FWriter &W, const FString &Object, const TCHAR *Name, const TCHAR *Class) {
  const FString Id = W.Id();
  W.S.Node(Id, TEXT("VariableGet"), Name, Class);
  W.S.Link(Object, FWriter::PinOf(Id, TEXT("self")));
  return FWriter::PinOf(Id, Name);
}
inline FString IsValid(FWriter &W, const FString &Object) { return W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Object}}); }
inline FString Not(FWriter &W, const FString &A) { return W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), A}}); }
inline FString And(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanAND"), A, B); }
inline FString Or(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanOR"), A, B); }
inline FString Log10(FWriter &W, const FString &A) { return W.Pure(TEXT("Log"), MathLib, {{TEXT("A"), A}, {TEXT("Base"), TEXT("10.0")}}); }
inline FString Up(FWriter &W, const FString &Z) { return W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("Z"), Z}}); }
inline FString VAdd(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("Add_VectorVector"), A, B); }
inline FString VSub(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("Subtract_VectorVector"), A, B); }
// A Visibility LineTraceSingle from Start to End ignoring the guard; returns its id.
inline FString Trace(FWriter &W, const FString &Start, const FString &End) {
  return W.Call(TEXT("LineTraceSingle"), SystemLib, {{TEXT("Start"), Start}, {TEXT("End"), End}, {TEXT("TraceChannel"), TEXT("TraceTypeQuery1")}, {TEXT("bIgnoreSelf"), TEXT("true")}});
}
// The trace hit something that is not A (nor B): a null actor never matches.
inline FString BlockedBy(FWriter &W, const FString &TraceId, const FString &A, const FString &B = FString()) {
  const FString By = W.Pure(TEXT("BreakHitResult"), StaticsLib, {{TEXT("Hit"), FWriter::PinOf(TraceId, TEXT("OutHit"))}}, TEXT("HitActor"));
  FString Match = W.Op(TEXT("EqualEqual_ObjectObject"), By, A);
  if (!B.IsEmpty()) {
    Match = Or(W, Match, W.Op(TEXT("EqualEqual_ObjectObject"), By, B));
  }
  return And(W, FWriter::PinOf(TraceId, TEXT("ReturnValue")), Not(W, And(W, IsValid(W, By), Match)));
}

FSteps PoseFunction();
FSteps SeeFunction();
FSteps StepFunction();
FSteps LightFunction();
// StealthLux's sight factor into StealthLit (LitFactor), from where W is.
void SetLit(FWriter &W);
FSteps BodyLightFunction();
FSteps RectFunction();
FSteps GatherFunction();
// StealthCrossings(Of, Ears, Source): Crossings in McpStealthSenses.cpp into StealthCrossed (McpStealthWallGraphs.cpp).
FSteps CrossingsFunction();
FSteps ListenFunction();
FSteps HearingFunction();
FSteps HearFunction();
TArray<TSharedPtr<FJsonValue>> EventGraph();
} // namespace McpStealth::Graph
