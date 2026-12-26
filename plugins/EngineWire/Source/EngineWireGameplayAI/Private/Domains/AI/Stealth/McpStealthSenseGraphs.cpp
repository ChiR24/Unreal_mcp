// Copyright (c) 2025 EngineWire Contributors
// The guard's senses in plain nodes, each its model (McpStealthSenses.cpp, McpStealthModel.cpp) operation for operation:
//   StealthGatherLights: every light component of every actor into StealthLights (BeginPlay, then once a second).
//   StealthLight(At): the lux at At into StealthLux, and the sight factor it gives into StealthLit (a rect light's
//   part by StealthRectLight, McpStealthRectGraphs.cpp).
//   StealthListen(Source, Level, From): how well the guard hears Level dB made at Source (by From) into StealthHeardNow.
//   StealthHearing: the target's footfalls this step (one each stride walked faster than quietly; speed, crouch, the
//   surface under it) into StealthHeard, StealthHeardFor (the seconds of walking they stand for) and StealthHeardAt,
//   or the louder noise heard since the last step; a guard that saw nothing turns to what it heard.
//   StealthHear(Location, Loudness): a noise for game code to make (a thrown bottle, a door), heard at the next step.
#include "Domains/AI/Stealth/McpStealthGraphs.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "GameFramework/Character.h"

namespace McpStealth::Graph {
namespace {
const TCHAR *const LightBase = TEXT("/Script/Engine.LightComponentBase");
const TCHAR *const LocalLight = TEXT("/Script/Engine.LocalLightComponent");
const TCHAR *const PointLight = TEXT("/Script/Engine.PointLightComponent");
const TCHAR *const SpotLight = TEXT("/Script/Engine.SpotLightComponent");
const TCHAR *const Scene = TEXT("/Script/Engine.SceneComponent");
const TCHAR *const NavLib = TEXT("/Script/NavigationSystem.NavigationSystemV1");
const TCHAR *const NavPath = TEXT("/Script/NavigationSystem.NavigationPath");

FString Greater(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("Greater_DoubleDouble"), A, B); }
FString Select(FWriter &W, const FString &A, const FString &B, const FString &PickA) {
  return W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), A}, {TEXT("B"), B}, {TEXT("bPickA"), PickA}});
}
FString Square(FWriter &W, const FString &A) { return W.Pure(TEXT("Square"), MathLib, {{TEXT("A"), A}}); }
FString Loge(FWriter &W, const FString &A) { return W.Pure(TEXT("Loge"), MathLib, {{TEXT("A"), A}}); }
FString Unit(FWriter &W, const FString &A) { return Clamp(W, A, TEXT("0.0"), TEXT("1.0")); }
FString Forward(FWriter &W, const FString &Component) { return W.Pure(TEXT("GetForwardVector"), Scene, {{TEXT("self"), Component}}); }
// A call whose output's class is Class (DeterminesOutputType); returns its id.
FString TypedCall(FWriter &W, const TCHAR *Fn, const TCHAR *Lib, const TCHAR *Class) {
  const FString Id = W.Id();
  W.S.Call(Id, Fn, Lib)->SetStringField(TEXT("targetClass"), Class);
  return Id;
}
} // namespace

FSteps GatherFunction() {
  FWriter W(TEXT("sgl"), TEXT("$fsgl.then"));
  W.Call(TEXT("Array_Clear"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Lights)}});
  const FString All = W.Id();
  const TSharedPtr<FJsonObject> Find = W.S.Call(All, TEXT("GetAllActorsOfClass"), StaticsLib);
  Find->SetStringField(TEXT("targetClass"), ActorClass);
  W.Do(Find, All, {});
  W.ForEach(FWriter::PinOf(All, TEXT("OutActors")), [&](const FString &Each) {
    const FString Parts = TypedCall(W, TEXT("K2_GetComponentsByClass"), ActorClass, TEXT("/Script/Engine.LightComponent"));
    W.S.Link(Each, FWriter::PinOf(Parts, TEXT("self")));
    W.Call(TEXT("Array_Append"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Lights)}, {TEXT("SourceArray"), FWriter::PinOf(Parts, TEXT("ReturnValue"))}});
  });
  return W.S;
}

FSteps LightFunction() {
  FWriter W(TEXT("sl"), TEXT("$fsl.then"));
  const FString At = TEXT("$fsl.At");
  W.Set(Vars::Lux, W.Get(Vars::AmbientLux));
  W.ForEach(W.Get(Vars::Lights), [&](const FString &Each) {
    W.If(IsValid(W, Each)); // an else left open goes on to the next light
    W.If(And(W, And(W, W.Pure(TEXT("IsVisible"), Scene, {{TEXT("self"), Each}}), Member(W, Each, TEXT("bAffectsWorld"), LightBase)),
             Greater(W, Member(W, Each, TEXT("Intensity"), LightBase), TEXT("0.0"))));
    W.Set(Vars::Part, TEXT("0.0"));
    // A directional light: its intensity is the lux; its shadow is a trace along it.
    const FString Sun = CastTo(W, *UDirectionalLightComponent::StaticClass(), Each);
    const FString NotSun = W.If(IsValid(W, Sun));
    W.Set(Vars::Part, Member(W, Each, TEXT("Intensity"), LightBase));
    W.Set(Vars::ShadowEnd, VSub(W, At, W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), Forward(W, Sun)}, {TEXT("B"), Num(SunReach)}})));
    const TArray<FString> Sunlit = W.Open;
    // A point or spot light: candela over the distance squared, in its window; a spot's cone.
    W.Open = {NotSun};
    const FString Pt = CastTo(W, *UPointLightComponent::StaticClass(), Each);
    const FString NotPt = W.If(IsValid(W, Pt));
    const FString P = W.Pure(TEXT("K2_GetComponentLocation"), Scene, {{TEXT("self"), Pt}});
    W.Set(Vars::LightWay, VSub(W, At, P));
    const FString Dsq = W.Pure(TEXT("VSizeSquared"), MathLib, {{TEXT("A"), W.Get(Vars::LightWay)}});
    const FString R = Member(W, Pt, TEXT("AttenuationRadius"), LocalLight);
    const FString RR = Mul(W, R, R);
    W.If(W.Op(TEXT("Less_DoubleDouble"), Dsq, RR));
    W.Set(Vars::CosOuter, TEXT("-1.0"));
    W.Set(Vars::CosInner, TEXT("1.0"));
    W.Set(Vars::IsSpot, TEXT("false"));
    const FString Spot = CastTo(W, *USpotLightComponent::StaticClass(), Pt);
    const FString NotSpot = W.If(IsValid(W, Spot));
    const FString Inner = Mul(W, Clamp(W, Member(W, Spot, TEXT("InnerConeAngle"), SpotLight), TEXT("0.0"), TEXT("88.9")), Num(UE_DOUBLE_PI / 180.0));
    const FString Outer = Clamp(W, Mul(W, Member(W, Spot, TEXT("OuterConeAngle"), SpotLight), Num(UE_DOUBLE_PI / 180.0)), Add(W, Inner, TEXT("0.001")), Num(88.9 * (UE_DOUBLE_PI / 180.0) + 0.001));
    W.Set(Vars::CosOuter, W.Pure(TEXT("Cos"), MathLib, {{TEXT("A"), Outer}}));
    W.Set(Vars::CosInner, W.Pure(TEXT("Cos"), MathLib, {{TEXT("A"), Inner}}));
    W.Set(Vars::IsSpot, TEXT("true"));
    W.Open.Add(NotSpot);
    const FString I = Member(W, Pt, TEXT("Intensity"), LightBase);
    const FString Units = Member(W, Pt, TEXT("IntensityUnits"), LocalLight);
    const FString Factor = W.Pure(TEXT("GetUnitsConversionFactor"), LocalLight, {{TEXT("SrcUnits"), Units}, {TEXT("TargetUnits"), TEXT("Candelas")}, {TEXT("CosHalfConeAngle"), W.Get(Vars::CosOuter)}});
    const FString R0 = Member(W, Pt, TEXT("SourceRadius"), PointLight);
    const FString Nits = Div(W, Mul(W, Mul(W, Mul(W, I, Num(4.0 * UE_DOUBLE_PI)), R0), Add(W, R0, Mul(W, TEXT("0.5"), Member(W, Pt, TEXT("SourceLength"), PointLight)))), TEXT("10000.0"));
    const FString Ev = W.Pure(TEXT("MultiplyMultiply_FloatFloat"), MathLib, {{TEXT("Base"), TEXT("2.0")}, {TEXT("Exp"), Sub(W, I, TEXT("3.0"))}});
    const FString Cd = Select(W, Ev, Select(W, Nits, Mul(W, I, Factor), W.Op(TEXT("EqualEqual_ByteByte"), Units, TEXT("4"))), W.Op(TEXT("EqualEqual_ByteByte"), Units, TEXT("3")));
    const FString Ratio = Div(W, Dsq, RR);
    const FString Physical = Mul(W, Mul(W, Cd, Div(W, TEXT("10000.0"), Add(W, Dsq, TEXT("1.0")))), Square(W, Unit(W, Sub(W, TEXT("1.0"), Square(W, Ratio)))));
    const FString Legacy = Mul(W, I, W.Pure(TEXT("MultiplyMultiply_FloatFloat"), MathLib, {{TEXT("Base"), Sub(W, TEXT("1.0"), Unit(W, Ratio))}, {TEXT("Exp"), Member(W, Pt, TEXT("LightFalloffExponent"), PointLight)}}));
    W.Set(Vars::Part, Select(W, Physical, Legacy, Member(W, Pt, TEXT("bUseInverseSquaredFalloff"), PointLight)));
    const FString Round = W.If(W.Get(Vars::IsSpot));
    const FString Along = W.Op(TEXT("Dot_VectorVector"), W.Pure(TEXT("Normal"), MathLib, {{TEXT("A"), W.Get(Vars::LightWay)}, {TEXT("Tolerance"), TEXT("0.0001")}}), Forward(W, Pt));
    W.Set(Vars::Part, Mul(W, W.Get(Vars::Part), Square(W, Unit(W, Div(W, Sub(W, Along, W.Get(Vars::CosOuter)), Sub(W, W.Get(Vars::CosInner), W.Get(Vars::CosOuter)))))));
    W.Open.Add(Round);
    W.Set(Vars::ShadowEnd, P);
    // A rect light: StealthRectLight.
    const TArray<FString> Pointed = W.Open;
    W.Open = {NotPt};
    const FString Rc = CastTo(W, *URectLightComponent::StaticClass(), Each);
    W.If(IsValid(W, Rc));
    W.Call(TEXT("StealthRectLight"), FString(), {{TEXT("Light"), Rc}, {TEXT("At"), At}});
    W.Open.Append(Pointed);
    W.Open.Append(Sunlit);
    // Its shadow: anything but the light's own actor or the target between them.
    const FString Unlit = W.If(And(W, Greater(W, W.Get(Vars::Part), TEXT("0.0")), Member(W, Each, TEXT("CastShadows"), LightBase)));
    const FString Ray = Trace(W, At, W.Get(Vars::ShadowEnd));
    const FString Clear = W.If(BlockedBy(W, Ray, W.Pure(TEXT("GetOwner"), TEXT("/Script/Engine.ActorComponent"), {{TEXT("self"), Each}}), W.Get(Vars::Watched)));
    W.Set(Vars::Part, TEXT("0.0"));
    W.Open.Append({Clear, Unlit});
    W.Set(Vars::Lux, Add(W, W.Get(Vars::Lux), W.Get(Vars::Part)));
  });
  SetLit(W);
  return W.S;
}

void SetLit(FWriter &W) {
  const FString DarkLux = W.Get(Vars::DarkLux);
  const FString Over = Unit(W, Div(W, Loge(W, Div(W, W.Op(TEXT("FMax"), W.Get(Vars::Lux), TEXT("0.000000001")), DarkLux)), Loge(W, Div(W, W.Get(Vars::LitLux), W.Get(Vars::DarkLux)))));
  const FString Dark = W.Get(Vars::DarkFactor);
  W.Set(Vars::Lit, Select(W, Add(W, Dark, Mul(W, Sub(W, TEXT("1.0"), W.Get(Vars::DarkFactor)), Over)), TEXT("1.0"), W.Get(Vars::LightAware)));
}

FSteps ListenFunction() {
  FWriter W(TEXT("sh"), TEXT("$fsh.then"));
  const FString Source = TEXT("$fsh.Source"), Level = TEXT("$fsh.Level"), From = TEXT("$fsh.From");
  W.Set(Vars::HeardNow, TEXT("0.0"));
  W.If(W.Get(Vars::Hear)); // deaf: nothing heard
  const FString Ears = VAdd(W, Location(W), Up(W, W.Get(Vars::EyeHeight)));
  const FString D = W.Op(TEXT("FMax"), Distance(W, Ears, Source), TEXT("100.0"));
  W.Set(Vars::HearDb, Sub(W, Level, Mul(W, TEXT("20.0"), Log10(W, Div(W, D, TEXT("100.0"))))));
  W.If(Greater(W, W.Get(Vars::HearDb), W.Get(Vars::HearAt))); // too faint even in the open
  // The things in the way, nearest first: each blocking actor met once (the guard and From never) and counted by the
  // walls of it crossed (StealthCrossings), at most MaxWalls in all.
  W.Call(TEXT("Array_Clear"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Through)}});
  const FString Alone = W.If(IsValid(W, From));
  W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Through)}, {TEXT("NewItem"), From}});
  W.Open.Add(Alone);
  W.Set(Vars::Walls, TEXT("0"));
  W.Set(Vars::Counting, TEXT("true"));
  const FString Loop = W.Id();
  W.Feed(Loop, W.S.Node(Loop, TEXT("ForLoop")), {{TEXT("FirstIndex"), TEXT("1")}, {TEXT("LastIndex"), FString::FromInt(MaxWalls)}});
  W.Join(Loop);
  W.Open = {FWriter::PinOf(Loop, TEXT("LoopBody"))};
  W.If(And(W, W.Get(Vars::Counting), W.Op(TEXT("Less_IntInt"), W.Get(Vars::Walls), FString::FromInt(MaxWalls))));
  const FString Ray = W.Call(TEXT("LineTraceSingle"), SystemLib, {{TEXT("Start"), Ears}, {TEXT("End"), Source}, {TEXT("TraceChannel"), TEXT("TraceTypeQuery1")},
                                                                  {TEXT("ActorsToIgnore"), W.Get(Vars::Through)}, {TEXT("bIgnoreSelf"), TEXT("true")}});
  const FString Open = W.If(FWriter::PinOf(Ray, TEXT("ReturnValue")));
  const FString By = W.Pure(TEXT("BreakHitResult"), StaticsLib, {{TEXT("Hit"), FWriter::PinOf(Ray, TEXT("OutHit"))}}, TEXT("HitActor"));
  const FString Nothing = W.If(IsValid(W, By));
  // Each wall of it the sound crosses, at least the one it was met by.
  W.Call(TEXT("StealthCrossings"), FString(), {{TEXT("Of"), By}, {TEXT("Ears"), Ears}, {TEXT("Source"), Source}});
  W.Add(Vars::Walls, W.Pure(TEXT("Max"), MathLib, {{TEXT("A"), W.Get(Vars::Crossed)}, {TEXT("B"), TEXT("1")}}));
  W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Through)}, {TEXT("NewItem"), By}});
  W.Open = {Nothing}; // the counted one's flow ends here: the loop goes on
  W.Add(Vars::Walls, TEXT("1"));
  W.Open.Add(Open);
  W.Set(Vars::Counting, TEXT("false"));
  W.Open = {FWriter::PinOf(Loop, TEXT("Completed"))};
  W.Set(Vars::Walls, W.Pure(TEXT("Min"), MathLib, {{TEXT("A"), W.Get(Vars::Walls)}, {TEXT("B"), FString::FromInt(MaxWalls)}}));
  const FString Clear = W.If(W.Op(TEXT("Greater_IntInt"), W.Get(Vars::Walls), TEXT("0")));
  W.Set(Vars::HearDb, Sub(W, W.Get(Vars::HearDb), Mul(W, W.Get(Vars::WallDb), W.Pure(TEXT("Conv_IntToDouble"), MathLib, {{TEXT("InInt"), W.Get(Vars::Walls)}}))));
  // Or round the wall along the nav mesh, if that is louder.
  const FString Way = W.Call(TEXT("FindPathToLocationSynchronously"), NavLib, {{TEXT("PathStart"), Location(W)}, {TEXT("PathEnd"), Source}});
  const FString Path = FWriter::PinOf(Way, TEXT("ReturnValue"));
  const FString NoPath = W.If(IsValid(W, Path));
  const FString Partial = W.If(And(W, W.Pure(TEXT("IsValid"), NavPath, {{TEXT("self"), Path}}), Not(W, W.Pure(TEXT("IsPartial"), NavPath, {{TEXT("self"), Path}}))));
  const FString Length = W.Op(TEXT("FMax"), W.Pure(TEXT("GetPathLength"), NavPath, {{TEXT("self"), Path}}), TEXT("100.0"));
  W.Set(Vars::HearDb, W.Op(TEXT("FMax"), W.Get(Vars::HearDb), Sub(W, Level, Mul(W, TEXT("20.0"), Log10(W, Div(W, Length, TEXT("100.0")))))));
  W.Open.Append({NoPath, Partial, Clear});
  W.Set(Vars::HeardNow, Unit(W, Div(W, Sub(W, W.Get(Vars::HearDb), W.Get(Vars::HearAt)), W.Get(Vars::HearSpan))));
  return W.S;
}

FSteps HearingFunction() {
  FWriter W(TEXT("sn"), TEXT("$fsn.then"));
  W.Set(Vars::Heard, TEXT("0.0"));
  W.Set(Vars::HeardFor, TEXT("0.0"));
  const FString Nobody = W.If(IsValid(W, W.Get(Vars::Watched)));
  const FString To = W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {{TEXT("self"), W.Get(Vars::Watched)}});
  const FString Speed = W.Pure(TEXT("VSizeXY"), MathLib, {{TEXT("A"), W.Pure(TEXT("GetVelocity"), ActorClass, {{TEXT("self"), W.Get(Vars::Watched)}})}});
  // Its footfalls this step: one each stride walked, the rest of a stride carried over; none when it goes quietly.
  const FString Still = W.If(Greater(W, Speed, W.Get(Vars::QuietSpeed)));
  W.Set(Vars::Walked, Add(W, W.Get(Vars::Walked), Mul(W, Speed, Num(StepSeconds))));
  W.Set(Vars::Falls, W.Pure(TEXT("FFloor"), MathLib, {{TEXT("A"), Div(W, W.Get(Vars::Walked), W.Get(Vars::Stride))}}));
  const FString Falls = W.Pure(TEXT("Conv_IntToDouble"), MathLib, {{TEXT("InInt"), W.Get(Vars::Falls)}});
  W.Set(Vars::Walked, Sub(W, W.Get(Vars::Walked), Mul(W, Falls, W.Get(Vars::Stride))));
  const FString NoFall = W.If(W.Op(TEXT("Greater_IntInt"), W.Get(Vars::Falls), TEXT("0")));
  W.Set(Vars::HeardFor, Div(W, Mul(W, Falls, W.Get(Vars::Stride)), Speed));
  W.Set(Vars::Crouching, TEXT("false"));
  const FString AsCharacter = CastTo(W, *ACharacter::StaticClass(), W.Get(Vars::Watched));
  const FString NotCharacter = W.If(IsValid(W, AsCharacter));
  W.Set(Vars::Crouching, Member(W, AsCharacter, TEXT("bIsCrouched"), TEXT("/Script/Engine.Character")));
  W.Open.Add(NotCharacter);
  // The surface under it.
  W.Set(Vars::SurfaceNow, TEXT("0.0"));
  const FString Ray = Trace(W, To, VSub(W, To, Up(W, Num(FloorProbe))));
  const FString Air = W.If(BlockedBy(W, Ray, W.Get(Vars::Watched)));
  const FString Type = W.Pure(TEXT("Conv_ByteToInt"), MathLib, {{TEXT("InByte"), W.Pure(TEXT("GetSurfaceType"), StaticsLib, {{TEXT("Hit"), FWriter::PinOf(Ray, TEXT("OutHit"))}})}});
  const FString Unknown = W.If(W.Pure(TEXT("Array_IsValidIndex"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::SurfaceDb)}, {TEXT("IndexToTest"), Type}}));
  W.Set(Vars::SurfaceNow, W.At(Vars::SurfaceDb, Type));
  W.Open.Append({Air, Unknown});
  // Its footsteps' loudness, and how well they are heard.
  const FString Rate = Div(W, W.Op(TEXT("FMax"), Speed, W.Get(Vars::QuietSpeed)), W.Get(Vars::StepSpeed));
  const FString Raw = Add(W, Add(W, Add(W, W.Get(Vars::StepDb), Mul(W, TEXT("20.0"), Log10(W, Rate))), Select(W, W.Get(Vars::CrouchDb), TEXT("0.0"), W.Get(Vars::Crouching))),
                          W.Get(Vars::SurfaceNow));
  const FString Level = Select(W, Num(Silent), Raw, W.Op(TEXT("LessEqual_DoubleDouble"), Speed, W.Get(Vars::QuietSpeed)));
  W.Call(TEXT("StealthListen"), FString(), {{TEXT("Source"), To}, {TEXT("Level"), Level}, {TEXT("From"), W.Get(Vars::Watched)}});
  W.Set(Vars::Heard, W.Get(Vars::HeardNow));
  W.Set(Vars::HeardAt, To);
  W.Open.Append({Nobody, Still, NoFall});
  // A louder noise since the last step.
  const FString Softer = W.If(Greater(W, W.Get(Vars::Noise), W.Get(Vars::Heard)));
  W.Set(Vars::Heard, W.Get(Vars::Noise));
  W.Set(Vars::HeardFor, Num(StepSeconds));
  W.Set(Vars::HeardAt, W.Get(Vars::NoiseAt));
  W.Open.Add(Softer);
  W.Set(Vars::Noise, TEXT("0.0"));
  const FString Looked = W.If(And(W, W.Op(TEXT("LessEqual_DoubleDouble"), W.Get(Vars::Seen), TEXT("0.0")), Greater(W, W.Get(Vars::Heard), TEXT("0.0"))));
  W.Set(Vars::LastKnown, W.Get(Vars::HeardAt));
  W.Open.Add(Looked);
  return W.S;
}

FSteps HearFunction() {
  FWriter W(TEXT("se"), TEXT("$fse.then"));
  W.Call(TEXT("StealthListen"), FString(), {{TEXT("Source"), TEXT("$fse.Location")}, {TEXT("Level"), TEXT("$fse.Loudness")}});
  const FString Softer = W.If(Greater(W, W.Get(Vars::HeardNow), W.Get(Vars::Noise)));
  W.Set(Vars::Noise, W.Get(Vars::HeardNow));
  W.Set(Vars::NoiseAt, TEXT("$fse.Location"));
  W.Open.Add(Softer);
  return W.S;
}
} // namespace McpStealth::Graph
