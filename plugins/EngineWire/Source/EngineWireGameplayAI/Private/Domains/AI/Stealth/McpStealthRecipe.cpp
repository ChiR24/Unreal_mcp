// Copyright (c) 2025 EngineWire Contributors
// The guard's recipe: its variables (tunables instance-editable, the rest its state and working values), the
// OnStealthStateChanged dispatcher, its functions (McpStealthGraphs.cpp, McpStealthSenseGraphs.cpp) and the BeginPlay
// that starts it.
#include "Domains/AI/Stealth/McpStealthGraphs.h"

namespace McpStealth {
namespace {
using McpRecipeSteps::Function;
using McpRecipeSteps::List;
using McpRecipeSteps::Pin;
using McpRecipeSteps::Reals;

TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &S) {
  using namespace McpStealth::Graph;
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const TPair<const TCHAR *, double> &Each : TArray<TPair<const TCHAR *, double>>{
           {Vars::EyeHeight, S.EyeHeight}, {Vars::Near, S.Near}, {Vars::Far, S.Far}, {Vars::Focus, S.Focus}, {Vars::Peripheral, S.Peripheral},
           {Vars::PeripheralFactor, S.PeripheralFactor}, {Vars::CrouchFactor, S.CrouchFactor}, {Vars::Gain, S.Gain}, {Vars::Decay, S.Decay},
           {Vars::SuspiciousAt, S.SuspiciousAt}, {Vars::AlertAt, S.AlertAt}, {Vars::CalmAt, S.CalmAt}, {Vars::Speed, S.Speed}, {Vars::Wait, S.Wait},
           {Vars::ScanAngle, S.ScanAngle}, {Vars::ScanPeriod, S.ScanPeriod}, {Vars::Phase, S.Phase}, {Vars::GroundOffset, S.GroundOffset},
           {Vars::DarkLux, S.DarkLux}, {Vars::LitLux, S.LitLux}, {Vars::DarkFactor, S.DarkFactor}, {Vars::AmbientLux, S.AmbientLux}, {Vars::StepDb, S.StepDb},
           {Vars::StepSpeed, S.StepSpeed}, {Vars::QuietSpeed, S.QuietSpeed}, {Vars::CrouchDb, S.CrouchDb}, {Vars::HearAt, S.HearAt}, {Vars::HearSpan, S.HearSpan},
           {Vars::WallDb, S.WallDb}, {Vars::HearGain, S.HearGain}, {Vars::HearCap, S.HearCap}, {Vars::Stride, S.Stride}, {Vars::BodySpan, S.BodySpan}}) {
    Out.Add(Tunable(Each.Key, TEXT("Double"), Num(Each.Value)));
  }
  Out.Add(Tunable(Vars::LightSamples, TEXT("Int"), FString::FromInt(S.LightSamples)));
  Out.Add(Tunable(Vars::ForgetSteps, TEXT("Int"), FString::FromInt(S.ForgetSteps())));
  Out.Add(Tunable(Vars::LightAware, TEXT("Bool"), S.bLight ? TEXT("true") : TEXT("false")));
  Out.Add(Tunable(Vars::Hear, TEXT("Bool"), S.bHear ? TEXT("true") : TEXT("false")));
  Out.Add(Tunable(Vars::Target, TEXT("Object:/Script/Engine.Actor"), FString()));
  Out.Add(Reals(Vars::SurfaceDb, S.SurfaceDb, Category));
  Out.Add(List<FVector>(Vars::Route, TEXT("Vector"), S.Route, Category, [](const FVector &P) -> TSharedPtr<FJsonValue> {
    const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
    V->SetNumberField(TEXT("x"), P.X);
    V->SetNumberField(TEXT("y"), P.Y);
    V->SetNumberField(TEXT("z"), P.Z);
    return MakeShared<FJsonValueObject>(V);
  }));
  for (const TCHAR *Name : {Vars::Time, Vars::Alertness, Vars::Seen, Vars::BaseYaw, Vars::Cycle, Vars::Into, Vars::Yaw, Vars::Lux, Vars::Lit, Vars::Heard,
                            Vars::HeardNow, Vars::Noise, Vars::Part, Vars::BodyHalf, Vars::BodySum, Vars::CosOuter, Vars::CosInner, Vars::HearDb, Vars::SurfaceNow, Vars::RectSum, Vars::Walked, Vars::HeardFor}) {
    Out.Add(State(Name, TEXT("Double")));
  }
  for (const TCHAR *Name : {Vars::Unseen, Vars::State, TEXT("StealthWas"), Vars::LightsAge, Vars::Walls, Vars::Falls, Vars::Crossed}) {
    Out.Add(State(Name, TEXT("Int")));
  }
  for (const TCHAR *Name : {Vars::Changed, Vars::Found, Vars::IsSpot, Vars::Crouching, Vars::Counting, Vars::Crossing}) {
    Out.Add(State(Name, TEXT("Bool")));
  }
  for (const TCHAR *Name : {Vars::LastKnown, Vars::Base, Vars::At, Vars::HeardAt, Vars::NoiseAt, Vars::ShadowEnd, Vars::LightWay, Vars::RectWay, Vars::RectMin, Vars::RectMax,
                            Vars::RectOrigin, Vars::RectNormal, Vars::CrossFrom}) {
    Out.Add(State(Name, TEXT("Vector")));
  }
  for (const TCHAR *Name : {Vars::RectCorners, Vars::RectClipped}) {
    Out.Add(State(Name, TEXT("Array:Vector")));
  }
  Out.Add(State(Vars::Watched, TEXT("Object:/Script/Engine.Actor")));
  Out.Add(State(Vars::Through, TEXT("Array:Object:/Script/Engine.Actor")));
  Out.Add(State(Vars::Lights, TEXT("Array:Object:/Script/Engine.LightComponent")));
  return Out;
}
} // namespace

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec) {
  using namespace McpStealth::Graph;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Stealth guard: a patrol, a sight cone with range, posture and light, hearing, and alertness with states."));
  Out->SetStringField(TEXT("tag"), TEXT("StealthGuard"));
  Out->SetArrayField(TEXT("variables"), Variables(Spec));
  const TSharedPtr<FJsonObject> Changed = MakeShared<FJsonObject>();
  Changed->SetStringField(TEXT("name"), TEXT("OnStealthStateChanged"));
  Changed->SetArrayField(TEXT("parameters"), {Pin(TEXT("State"), TEXT("Int")), Pin(TEXT("Alertness"), TEXT("Double"))});
  Out->SetArrayField(TEXT("dispatchers"), {MakeShared<FJsonValueObject>(Changed)});
  // Called before they are defined: the senses first, so that StealthSee and the tick can call them.
  Out->SetArrayField(TEXT("functions"),
                     {Function(TEXT("fsgl"), TEXT("StealthGatherLights"), {}, {}, false, GatherFunction()),
                      Function(TEXT("fsr"), TEXT("StealthRectLight"), {Pin(TEXT("Light"), TEXT("Object:/Script/Engine.RectLightComponent")), Pin(TEXT("At"), TEXT("Vector"))}, {}, false,
                               RectFunction()),
                      Function(TEXT("fsl"), TEXT("StealthLight"), {Pin(TEXT("At"), TEXT("Vector"))}, {}, false, LightFunction()),
                      Function(TEXT("fsk"), TEXT("StealthBodyLight"), {Pin(TEXT("At"), TEXT("Vector")), Pin(TEXT("HalfHeight"), TEXT("Double"))}, {}, false, BodyLightFunction()),
                      Function(TEXT("fsx"), TEXT("StealthCrossings"), {Pin(TEXT("Of"), TEXT("Object:/Script/Engine.Actor")), Pin(TEXT("Ears"), TEXT("Vector")), Pin(TEXT("Source"), TEXT("Vector"))},
                               {}, false, CrossingsFunction()),
                      Function(TEXT("fsh"), TEXT("StealthListen"), {Pin(TEXT("Source"), TEXT("Vector")), Pin(TEXT("Level"), TEXT("Double")), Pin(TEXT("From"), TEXT("Object:/Script/Engine.Actor"))}, {},
                               false, ListenFunction()),
                      Function(TEXT("fsn"), TEXT("StealthHearing"), {}, {}, false, HearingFunction()),
                      Function(TEXT("fse"), TEXT("StealthHear"), {Pin(TEXT("Location"), TEXT("Vector")), Pin(TEXT("Loudness"), TEXT("Double"))}, {}, false, HearFunction()),
                      Function(TEXT("fsp"), TEXT("StealthPose"), {}, {}, false, PoseFunction()), Function(TEXT("fsv"), TEXT("StealthSee"), {}, {}, false, SeeFunction()),
                      Function(TEXT("fss"), TEXT("StealthStep"), {Pin(TEXT("Seen"), TEXT("Double")), Pin(TEXT("Heard"), TEXT("Double")), Pin(TEXT("For"), TEXT("Double"))}, {}, false, StepFunction())});
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("sbBegin"));
  Hook->SetStringField(TEXT("event"), TEXT("BeginPlay"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  Out->SetArrayField(TEXT("eventGraph"), EventGraph());
  return Out;
}
} // namespace McpStealth
