// Copyright (c) 2025 EngineWire Contributors
// The audit's light rule and the replies' route and walk. Light: for each light that reaches the guard's ground (up
// to 16), the target at three seeded spots inside its reach (a directional light: about the guard; a rect light: ahead
// of it), and the probe's compiled StealthLight there held to the model's lux and sight factor; so every kind of light
// and its shadow is checked even where the seeded sight spots never stand in it; and its StealthBodyLight on the target
// there held to the model's mean over the body, so each sample point of it is checked against that light. Walls: see McpStealthWorld.h.
#include "Domains/AI/Stealth/McpStealthVars.h"
#include "Domains/AI/Stealth/McpStealthWorld.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Components/CapsuleComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Dom/JsonObject.h"
#include "GameFramework/Character.h"
#include "Math/RandomStream.h"

namespace McpStealth {
namespace {
TSharedPtr<FJsonValue> Vec(const FVector &V) {
  return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)});
}
bool Near(double A, double B) { return FMath::Abs(A - B) <= 1e-6 * FMath::Max(1.0, FMath::Abs(B)); }
} // namespace

void JudgeLight(UWorld &World, AActor &Probe, const FGuard &AsProbe, ACharacter &Target, const FVector &Ground, FMcpRuleJudge &Judge, int32 &Checks) {
  FRandomStream Random(11);
  int32 Judged = 0;
  for (const ULightComponent *Light : AsProbe.Lights) {
    const ULocalLightComponent *Pt = Cast<ULocalLightComponent>(Light);
    if (!IsValid(Light) || Judged >= 16 || !((Pt && (Pt->IsA<UPointLightComponent>() || Pt->IsA<URectLightComponent>())) || Light->IsA<UDirectionalLightComponent>())) {
      continue;
    }
    const double Reach = Pt ? FMath::Sqrt(FMath::Max(0.0, FMath::Square(static_cast<double>(Pt->AttenuationRadius)) - FMath::Square(Pt->GetComponentLocation().Z - Ground.Z - 88.0))) : 1500.0;
    if (Pt && Reach <= 0.0) {
      continue; // it does not reach the guard's ground
    }
    // A rect light lights only its front: its spots are about the ground half its reach ahead of it.
    const FVector Ahead = Pt && Pt->IsA<URectLightComponent>() ? Pt->GetForwardVector().GetSafeNormal2D() * (0.5 * Reach) : FVector::ZeroVector;
    const FVector Centre = Pt ? FVector(Pt->GetComponentLocation().X, Pt->GetComponentLocation().Y, Ground.Z) + Ahead : Ground;
    ++Judged;
    for (int32 K = 0; K < 3; ++K) {
      const FVector Spot = Centre + FRotator(0, Random.FRandRange(-180.f, 180.f), 0).Vector() * Random.FRandRange(0.f, 0.9f) * Reach + FVector(0, 0, 88.0);
      Target.SetActorLocation(Spot, false, nullptr, ETeleportType::TeleportPhysics);
      const FVector At = Target.GetActorLocation();
      double Lux = -1, Lit = -1;
      const bool bLit = CallLight(Probe, At, &Target, Lux, Lit);
      const double Model = LuxAt(World, &Probe, AsProbe.Lights, AsProbe.Spec, At, &Target);
      ++Checks;
      Judge(TEXT("conformance"), bLit && Near(Lux, Model) && Near(Lit, LitFactor(AsProbe.Spec, Model)),
            FString::Printf(TEXT("%s finds %.6f lux (sight factor %.6f) at %s by %s, the model %.6f (%.6f)"), *AsProbe.Name, Lux, Lit, *At.ToString(), Light->GetOwner() ? *Light->GetOwner()->GetActorLabel() : *Light->GetName(),
                            Model, LitFactor(AsProbe.Spec, Model)));
      const double Half = Target.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
      double Body = -1, BodyLit = -1;
      const bool bBody = CallBodyLight(Probe, At, Half, &Target, Body, BodyLit);
      const double Mean = BodyLux(World, &Probe, AsProbe.Lights, AsProbe.Spec, At, Half, &Target);
      ++Checks;
      Judge(TEXT("conformance"), bBody && Near(Body, Mean) && Near(BodyLit, LitFactor(AsProbe.Spec, Mean)),
            FString::Printf(TEXT("%s finds %.6f lux on the body (sight factor %.6f) at %s by %s, the model %.6f (%.6f)"), *AsProbe.Name, Body, BodyLit, *At.ToString(),
                            Light->GetOwner() ? *Light->GetOwner()->GetActorLabel() : *Light->GetName(), Mean, LitFactor(AsProbe.Spec, Mean)));
    }
  }
}

TArray<TSharedPtr<FJsonValue>> UnreadLights(const TArray<ULightComponent *> &Lights) {
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const ULightComponent *Light : Lights) {
    if (!IsValid(Light)) {
      continue;
    }
    TArray<FString> Why;
    if (Light->IESTexture) {
      Why.Add(TEXT("an IES profile: its brightness and shape by direction are not Blueprint readable, so the guard takes the light's own intensity in every direction"));
    }
    if (const URectLightComponent *Rect = Cast<URectLightComponent>(Light)) {
      if (Rect->SourceTexture) {
        Why.Add(TEXT("a source texture: the guard takes the rect as evenly bright"));
      }
      const FBoolProperty *Legacy = CastField<FBoolProperty>(URectLightComponent::StaticClass()->FindPropertyByName(TEXT("bLightRequiresBrokenEVMath")));
      if (Legacy && Legacy->GetPropertyValue_InContainer(Rect) && static_cast<uint8>(Rect->IntensityUnits) == 3) {
        Why.Add(TEXT("the engine's legacy EV formula for old content: the guard takes the corrected EV brightness"));
      }
    }
    if (Why.Num() > 0) {
      const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
      Each->SetStringField(TEXT("light"), Light->GetOwner() ? Light->GetOwner()->GetActorLabel() : Light->GetName());
      Each->SetStringField(TEXT("why"), FString::Join(Why, TEXT("; ")));
      Out.Add(MakeShared<FJsonValueObject>(Each));
    }
  }
  return Out;
}

int32 JudgeWalls(UWorld &World, AActor &Probe, const FSpec &Spec, FMcpRuleJudge &Judge, int32 &Checks) {
  const FVector At = Probe.GetActorLocation();
  const FVector Ears = At + FVector(0, 0, Spec.EyeHeight);
  FVector Best = At + FVector(0, 0, 300.0);
  int32 Most = -1;
  for (int32 I = 0; I < 48; ++I) {
    const FVector Spot = At + FRotator(0, 22.5 * (I % 16), 0).Vector() * (1000.0 * (1 + I / 16)) + FVector(0, 0, 300.0);
    const int32 Walls = WallsBetween(World, &Probe, Ears, Spot, nullptr);
    if (Walls > Most) {
      Most = Walls;
      Best = Spot;
    }
  }
  // Loud enough to be heard half way through its walls, so a wall more or less moves it.
  const double Level = Spec.HearAt + 0.5 * Spec.HearSpan + 20.0 * FMath::LogX(10.0, FMath::Max(FVector::Distance(Ears, Best), 100.0) / 100.0) + Spec.WallDb * Most;
  if (const FDoubleProperty *P = CastField<FDoubleProperty>(Probe.GetClass()->FindPropertyByName(Vars::Noise))) {
    P->SetPropertyValue_InContainer(&Probe, 0.0);
  }
  double Noted = -1;
  const bool bNoted = CallHear(Probe, Best, Level) && McpRecipeSteps::FVars(*Probe.GetClass(), &Probe).Scalar(Vars::Noise, Noted);
  const double Model = Listen(World, &Probe, Spec, At, Best, Level, nullptr);
  ++Checks;
  Judge(TEXT("conformance"), bNoted && FMath::Abs(Noted - Model) < 1e-6,
        FString::Printf(TEXT("a %.1f dB noise at %s through %d walls is heard as %.6f, the model %.6f"), Level, *Best.ToString(), Most, Noted, Model));
  return Most;
}

TSharedPtr<FJsonObject> RouteJson(const FRouteResult &Route) {
  const TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
  R->SetBoolField(TEXT("found"), Route.bFound);
  R->SetBoolField(TEXT("timedOut"), Route.bTimedOut);
  R->SetNumberField(TEXT("horizonSeconds"), FMath::RoundToDouble(Route.HorizonSeconds * 10.0) / 10.0);
  R->SetBoolField(TEXT("horizonCut"), Route.bHorizonCut);
  if (!Route.Note.IsEmpty()) {
    R->SetStringField(TEXT("note"), Route.Note);
  }
  R->SetNumberField(TEXT("seconds"), Route.Seconds);
  R->SetNumberField(TEXT("length"), Route.Length);
  R->SetNumberField(TEXT("peakAlertness"), Route.Peak);
  R->SetNumberField(TEXT("cell"), Route.Cell);
  R->SetNumberField(TEXT("walkableCells"), Route.Walkable);
  R->SetNumberField(TEXT("cellsSeenAtStart"), Route.SeenAtStart);
  TArray<TSharedPtr<FJsonValue>> Points;
  for (const FVector &P : Route.Points) {
    Points.Add(Vec(P));
  }
  R->SetArrayField(TEXT("points"), Points);
  if (!Route.bFound && Route.Reached > 0) {
    R->SetNumberField(TEXT("reachedCells"), Route.Reached);
    R->SetArrayField(TEXT("closest"), Vec(Route.Closest)->AsArray());
    R->SetNumberField(TEXT("closestCm"), FMath::RoundToDouble(Route.ClosestCm));
  }
  return R;
}

TSharedPtr<FJsonObject> WalkJson(const FWalkResult &Walk) {
  const TSharedPtr<FJsonObject> C = MakeShared<FJsonObject>();
  C->SetBoolField(TEXT("path"), Walk.bPath);
  C->SetBoolField(TEXT("caught"), Walk.bCaught);
  C->SetNumberField(TEXT("seconds"), Walk.Seconds);
  C->SetNumberField(TEXT("caughtAt"), Walk.CaughtAt);
  C->SetNumberField(TEXT("suspectedAt"), Walk.SuspectedAt);
  C->SetNumberField(TEXT("heardAt"), Walk.HeardAt);
  C->SetNumberField(TEXT("peakAlertness"), Walk.Peak);
  C->SetStringField(TEXT("by"), Walk.By);
  return C;
}
} // namespace McpStealth
