// Copyright (c) 2025 EngineWire Contributors
// audit_stealth: the compiled guard judged as it stands and as placed. Rules: data (each guard's tuning: ranges, cones
// and thresholds in order, a route whose legs have length); wiring (StealthPose, StealthSee, StealthStep, the
// OnStealthStateChanged dispatcher, the senses' functions and the BeginPlay that starts the StealthTick timer);
// conformance (a probe of the class, out of the level's way, has its compiled StealthStep held to the model after
// every step over scripted and seeded sight and sound; then, as each placed guard, its StealthPose at times over two
// patrol cycles held to the model's pose, and of a probe target standing and crouched, near and far, in and out of its
// cones, behind the level's geometry and in its light and shadow, its StealthSee held to the model's lit sight, its
// StealthHearing of the target's footsteps at a seeded speed and its StealthHear of a seeded noise held to the model's
// hearing there); sneak (from start to goal a crouching player has a route out of every guard's sight and hearing, and
// replayed through the guards it leaves them all unaware); challenge (the careless walk, upright along the nav path, is
// caught: a stealth section is no section if walking straight through works); restored.
#include "Domains/AI/Stealth/McpStealthVars.h"
#include "Domains/AI/Stealth/McpStealthWorld.h"
#include "Domains/Animation/Physics/McpSurfaceType.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Components/CapsuleComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Math/RandomStream.h"
#include "UObject/Package.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpStealth {
namespace {
AActor *SpawnAt(UWorld &World, UClass *Class, const FVector &At, double Yaw) {
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags |= RF_Transient;
  return World.SpawnActor<AActor>(Class, At, FRotator(0, Yaw, 0), Params);
}
double YawGap(double A, double B) { return FMath::Abs(FRotator::NormalizeAxis(A - B)); }

void JudgeSteps(AActor &Probe, const FSpec &Spec, FMcpRuleJudge &Judge, int32 &Runs, int32 &Steps) {
  FRandomStream Random(20261123);
  for (int32 Run = 0; Run < 10; ++Run) {
    FState S;
    WriteState(Probe, S);
    ++Runs;
    bool bSame = true;
    for (int32 K = 0; K < 400 && bSame; ++K) {
      // Run 0: full sight until alerted, then none until it is forgotten; the rest seeded bursts of sight.
      // Run 1: sound alone, to its cap and away.
      const double Seen = Run == 0 ? (K < 30 ? 1.0 : 0.0) : Run == 1 ? 0.0 : (Random.FRand() < 0.35f ? Random.FRandRange(0.05f, 1.0f) : 0.0);
      const double Heard = Run == 1 ? (K < 60 ? 1.0 : 0.0) : Run == 0 ? 0.0 : (Random.FRand() < 0.3f ? Random.FRandRange(0.05f, 1.0f) : 0.0);
      // A sound stands for a step's time, or (seeded) for the walking of the footfalls it was.
      const double For = Run == 1 ? StepSeconds : Random.FRandRange(0.05f, 0.4f);
      bSame = CallStep(Probe, Seen, Heard, For);
      Step(Spec, Seen, Heard, For, S);
      ++Steps;
      FString Why = bSame ? FString() : TEXT("StealthStep did not run");
      bSame = bSame && Same(S, ReadState(Probe), Why);
      Judge(TEXT("conformance"), bSame, FString::Printf(TEXT("step run %d, step %d (seen %.4f, heard %.4f for %.4f s): %s"), Run, K + 1, Seen, Heard, For, *Why));
    }
  }
}

// A placed guard's pose and sight against the model, through a probe that holds its tuning.
void JudgeGuard(UWorld &World, AActor &Probe, ACharacter &Target, const FGuard &Guard, FMcpRuleJudge &Judge, int32 &Checks, int32 &Walls, TSet<int32> &Surfaces) {
  WriteSpec(Probe, Guard.Spec, Guard.BaseYaw);
  Probe.SetActorLocationAndRotation(Guard.Base, FRotator(0, Guard.BaseYaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
  if (const FObjectProperty *P = CastField<FObjectProperty>(Probe.GetClass()->FindPropertyByName(Vars::Target))) {
    P->SetObjectPropertyValue_InContainer(&Probe, &Target);
  }
  const TArray<FVector> &Route = Guard.Spec.Route;
  double Cycle = Route.Num() < 2 ? Guard.Spec.ScanPeriod : 0.0;
  for (int32 I = 0; Route.Num() >= 2 && I < Route.Num(); ++I) {
    Cycle += Guard.Spec.Wait + FVector::Dist(Route[I], Route[(I + 1) % Route.Num()]) / Guard.Spec.Speed;
  }
  FRandomStream Random(7);
  FGuard AsProbe = Guard;
  AsProbe.Actor = &Probe;
  CallNamed(Probe, TEXT("StealthGatherLights"));
  const auto Put = [&Probe](const TCHAR *Name, double Value) {
    if (const FDoubleProperty *P = CastField<FDoubleProperty>(Probe.GetClass()->FindPropertyByName(Name))) {
      P->SetPropertyValue_InContainer(&Probe, Value);
    }
  };
  const McpRecipeSteps::FVars Read(*Probe.GetClass(), &Probe);
  for (int32 J = 0; J < 24; ++J) {
    FState S;
    S.Time = 2.0 * Cycle * J / 24.0 + StepSeconds;
    WriteState(Probe, S);
    FVector At;
    double Yaw;
    Pose(Guard.Spec, S.Time, Guard.Base, Guard.BaseYaw, At, Yaw);
    const bool bPosed = CallPose(Probe);
    if (J == 0) {
      JudgeLight(World, Probe, AsProbe, Target, Probe.GetActorLocation() - FVector(0, 0, Guard.Spec.GroundOffset), Judge, Checks);
      Walls = FMath::Max(Walls, JudgeWalls(World, Probe, Guard.Spec, Judge, Checks));
    }
    const FVector Real = Probe.GetActorLocation();
    const double RealYaw = Probe.GetActorRotation().Yaw;
    ++Checks;
    Judge(TEXT("conformance"), bPosed && FVector::Dist(Real, At) < 0.01 && YawGap(RealYaw, Yaw) < 1e-3,
          FString::Printf(TEXT("%s at patrol time %.2f s stands at %s facing %.3f, the model at %s facing %.3f"), *Guard.Name, S.Time, *Real.ToString(), RealYaw, *At.ToString(), Yaw));
    for (int32 K = 0; K < 8; ++K) {
      // In the cones or about them, near and far; every other one crouched.
      const double Bearing = RealYaw + (K < 4 ? Random.FRandRange(-1.2f, 1.2f) * Guard.Spec.Peripheral : Random.FRandRange(-180.f, 180.f));
      const double Reach = Random.FRandRange(0.f, 1.15f) * Guard.Spec.Far;
      const bool bCrouched = K % 2 == 1;
#if MCP_HAS_CHARACTER_SET_IS_CROUCHED
      Target.SetIsCrouched(bCrouched);
#else
      Target.bIsCrouched = bCrouched;  // the setter (which also marks the replicated value dirty) came later
#endif
      const FVector Ground = Real - FVector(0, 0, Guard.Spec.GroundOffset);
      const FVector Spot = Ground + FRotator(0, Bearing, 0).Vector() * Reach + FVector(0, 0, bCrouched ? 40.0 : 88.0);
      Target.SetActorLocation(Spot, false, nullptr, ETeleportType::TeleportPhysics);
      double Seen = -1;
      const bool bSaw = CallSee(Probe, Seen);
      const double Model = SeenBy(World, AsProbe, Real, RealYaw, Target.GetActorLocation(), Target.GetCapsuleComponent()->GetScaledCapsuleHalfHeight(), bCrouched, &Target);
      ++Checks;
      Judge(TEXT("conformance"), bSaw && FMath::Abs(Seen - Model) < 1e-6,
            FString::Printf(TEXT("%s sees a %s target at %s as %.6f, the model %.6f"), *Guard.Name, bCrouched ? TEXT("crouched") : TEXT("standing"), *Spot.ToString(), Seen, Model));
      // Its footsteps at a seeded speed, and a seeded noise near it.
      Target.GetCharacterMovement()->Velocity = FRotator(0, Random.FRandRange(-180.f, 180.f), 0).Vector() * Random.FRandRange(0.f, 750.f);
      Put(Vars::Noise, 0.0);
      FState Feet;
      Feet.Walked = Random.FRandRange(0.f, static_cast<float>(Guard.Spec.Stride));
      Put(Vars::Walked, Feet.Walked);
      double Heard = -1, HeardFor = -1, Walked = -1;
      const bool bHeard = CallNamed(Probe, TEXT("StealthHearing")) && Read.Scalar(Vars::Heard, Heard) && Read.Scalar(Vars::HeardFor, HeardFor) && Read.Scalar(Vars::Walked, Walked);
      double ModelFor = 0.0;
      const double Speed = Target.GetVelocity().Size2D();
      Surfaces.Add(SurfaceTypeAt(World, &Probe, Target.GetActorLocation(), &Target));
      const double ModelHeard = Footfalls(Guard.Spec, Speed, Feet, ModelFor) > 0 ? HeardBy(World, AsProbe, Real, Target.GetActorLocation(), Speed, bCrouched, &Target) : 0.0;
      const FVector Noise = Spot + FVector(Random.FRandRange(-300.f, 300.f), Random.FRandRange(-300.f, 300.f), 0);
      const double Loudness = Random.FRandRange(30.f, 100.f);
      Put(Vars::Noise, 0.0);
      double Noted = -1;
      const bool bNoted = CallHear(Probe, Noise, Loudness) && Read.Scalar(Vars::Noise, Noted);
      const double ModelNoted = Listen(World, &Probe, Guard.Spec, Real, Noise, Loudness, nullptr);
      Checks += 2;
      Judge(TEXT("conformance"), bHeard && FMath::Abs(Heard - ModelHeard) < 1e-6 && FMath::Abs(HeardFor - ModelFor) < 1e-9 && FMath::Abs(Walked - Feet.Walked) < 1e-6,
            FString::Printf(TEXT("%s hears a %s target at %s moving %.0f cm/s as %.6f for %.4f s (%.3f cm into its stride), the model %.6f for %.4f s (%.3f cm)"), *Guard.Name,
                            bCrouched ? TEXT("crouched") : TEXT("standing"), *Spot.ToString(), Speed, Heard, HeardFor, Walked, ModelHeard, ModelFor, Feet.Walked));
      Judge(TEXT("conformance"), bNoted && FMath::Abs(Noted - ModelNoted) < 1e-6,
            FString::Printf(TEXT("%s hears a %.1f dB noise at %s as %.6f, the model %.6f"), *Guard.Name, Loudness, *Noise.ToString(), Noted, ModelNoted));
    }
  }
}

bool PointOrActor(UWorld &World, const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, FVector &Out, FString &OutWhy, FString &OutCode) {
  const TSharedPtr<FJsonValue> Value = Payload->TryGetField(Field);
  const TArray<TSharedPtr<FJsonValue>> *Array = nullptr;
  if (Value.IsValid() && Value->TryGetArray(Array) && Array->Num() == 3) {
    Out = FVector((*Array)[0]->AsNumber(), (*Array)[1]->AsNumber(), (*Array)[2]->AsNumber());
    return true;
  }
  const FString Name = Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
  for (TActorIterator<AActor> It(&World); It && !Name.IsEmpty(); ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      continue;
    }
    if (It->GetName() == Name || It->GetActorLabel() == Name) {
      Out = It->GetActorLocation();
      return true;
    }
  }
  OutWhy = Name.IsEmpty() ? FString::Printf(TEXT("%s is a point [x, y, z] or an actor's name"), Field) : FString::Printf(TEXT("No actor named %s in the level"), *Name);
  OutCode = Name.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NOT_FOUND");
  return false;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  UClass *Class = Blueprint.GeneratedClass;
  FSpec Defaults;
  if (!Class || !ReadObject(*Class, Class->GetDefaultObject(), Defaults)) {
    OutWhy = FString::Printf(TEXT("%s holds no stealth guard: compile_stealth writes it"), *Blueprint.GetName());
    OutCode = TEXT("NOT_COMPILED");
    return nullptr;
  }
  const bool bScenario = Payload->HasField(TEXT("start")) || Payload->HasField(TEXT("goal"));
  FVector Start, Goal;
  if (bScenario && (!PointOrActor(World, Payload, TEXT("start"), Start, OutWhy, OutCode) || !PointOrActor(World, Payload, TEXT("goal"), Goal, OutWhy, OutCode))) {
    return nullptr;
  }
  // The player's numbers, each finite and within the record's range (a speed of 0 would make the route's time step
  // endless).
  FPlayer Player;
  struct FField {
    const TCHAR *Name;
    double *Value, Lo, Hi;
  };
  for (const FField &Each : {FField{TEXT("sneakSpeed"), &Player.SneakSpeed, 10, 5000}, FField{TEXT("walkSpeed"), &Player.WalkSpeed, 10, 5000}, FField{TEXT("standHeight"), &Player.StandHeight, 0, 500},
                             FField{TEXT("crouchHeight"), &Player.CrouchHeight, 0, 500}, FField{TEXT("cell"), &Player.Cell, 10, 1000}, FField{TEXT("horizon"), &Player.Horizon, 1, 600},
                             FField{TEXT("budgetSeconds"), &Player.BudgetSeconds, 0.1, 120}}) {
    *Each.Value = GetJsonNumberField(Payload, Each.Name, *Each.Value);
    if (!FMath::IsFinite(*Each.Value) || *Each.Value < Each.Lo || *Each.Value > Each.Hi) {
      OutWhy = FString::Printf(TEXT("%s must be a number from %g to %g"), Each.Name, Each.Lo, Each.Hi);
      OutCode = TEXT("INVALID_ARGUMENT");
      return nullptr;
    }
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  FMcpRuleJudge Judge;
  // The class's defaults and each placed guard's own values, each held to the guard's ranges: a guard whose values the
  // model cannot take fails data and is not driven (the verdict fails on it either way).
  FString Why;
  const bool bDefaults = CheckSpec(Defaults, Why);
  Judge(TEXT("data"), bDefaults, FString::Printf(TEXT("the class's defaults: %s"), *Why));
  TArray<FGuard> Guards;
  bool bSound = true;
  int32 Placed = 0;
  const TArray<ULightComponent *> Lights = GatherLights(World);
  for (TActorIterator<AActor> It(&World, Class); It; ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) continue; // a path-restricted caller's levels only
    FGuard G;
    ++Placed;
    G.Name = It->GetActorLabel();
    G.Actor = *It;
    G.Base = It->GetActorLocation();
    G.BaseYaw = It->GetActorRotation().Yaw;
    G.Lights = Lights;
    const bool bRead = ReadObject(*Class, *It, G.Spec);
    Judge(TEXT("data"), bRead, FString::Printf(TEXT("%s does not hold the guard's variables"), *G.Name));
    const bool bChecked = bRead && CheckSpec(G.Spec, Why);
    if (bRead) Judge(TEXT("data"), bChecked, FString::Printf(TEXT("%s: %s"), *G.Name, *Why));
    bSound = bSound && bChecked;
    if (bChecked) Guards.Add(MoveTemp(G));
  }
  for (const TCHAR *Fn : {TEXT("StealthPose"), TEXT("StealthSee"), TEXT("StealthStep"), TEXT("StealthGatherLights"), TEXT("StealthLight"), TEXT("StealthBodyLight"), TEXT("StealthRectLight"), TEXT("StealthListen"),
                          TEXT("StealthHearing"), TEXT("StealthHear")}) {
    Judge(TEXT("wiring"), Class->FindFunctionByName(Fn) != nullptr, FString::Printf(TEXT("the class has no %s"), Fn));
  }
  Judge(TEXT("wiring"), Class->FindPropertyByName(TEXT("OnStealthStateChanged")) != nullptr, TEXT("the class has no OnStealthStateChanged dispatcher"));
  Judge(TEXT("wiring"), McpBlueprintBehaviour::FindOwned(&Blueprint, TEXT("StealthGuard")).Num() > 0, TEXT("the guard's BeginPlay does not start its StealthTick timer"));

  UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
  const bool bWasDirty = Package && Package->IsDirty();
  const FVector Site(0, 0, 200000.0);
  AActor *Probe = SpawnAt(World, Class, Site, 0);
  ACharacter *Target = Cast<ACharacter>(SpawnAt(World, ACharacter::StaticClass(), Site + FVector(500, 0, 0), 0));
  int32 Runs = 0, Steps = 0, Checks = 0, Walls = 0;
  TSet<int32> Surfaces;
  if (Probe && Target && bDefaults) {
    JudgeSteps(*Probe, Defaults, Judge, Runs, Steps);
    FGuard Standing;
    Standing.Name = TEXT("a probe of the class");
    Standing.Spec = Defaults;
    Standing.Base = Site + FVector(0, 0, Defaults.GroundOffset);
    Standing.Lights = Lights;
    for (const FGuard &G : Guards.Num() > 0 ? Guards : TArray<FGuard>{Standing}) {
      JudgeGuard(World, *Probe, *Target, G, Judge, Checks, Walls, Surfaces);
    }
  }
  bool bRouteUnknown = false;
  if (bScenario && bSound && Guards.Num() > 0) {
    const FRouteResult Route = HiddenRoute(World, Guards, Start, Goal, Player);
    const double Bar = Guards[0].Spec.SuspiciousAt;
    // No route proves nothing when the search stopped short: out of time, or within a horizon the area's cells cut.
    bRouteUnknown = !Route.bFound && !Route.bStartSeen && (Route.bTimedOut || Route.bHorizonCut);
    Judge(TEXT("sneak"), Route.bFound || bRouteUnknown, FString::Printf(TEXT("no route from start to goal stays out of the guards' sight: %s"), *Route.Note));
    if (Route.bFound) {
      Judge(TEXT("sneak"), Route.Peak < Bar, FString::Printf(TEXT("the hidden route, replayed at 10 Hz, raises a guard's alertness to %.1f (suspicious at %.1f): cut the cell"), Route.Peak, Bar));
    }
    const FWalkResult Walk = CarelessWalk(World, Guards, Start, Goal, Player);
    Judge(TEXT("challenge"), !Walk.bPath || Walk.bCaught || !GetJsonBoolField(Payload, TEXT("requireChallenge"), true),
          FString::Printf(TEXT("walking straight to the goal upright is never caught (highest alertness %.1f): the guards do not guard it"), Walk.Peak));
    Out->SetObjectField(TEXT("hiddenRoute"), RouteJson(Route));
    Out->SetObjectField(TEXT("carelessWalk"), WalkJson(Walk));
  }
  bool bGone = true;
  for (AActor *Each : TArray<AActor *>{Probe, Target}) {
    if (Each) {
      World.DestroyActor(Each);
      bGone = bGone && !IsValid(Each);
    }
  }
  Judge(TEXT("restored"), bGone, TEXT("a probe was left in the level"));
  if (Package) {
    Package->SetDirtyFlag(bWasDirty);
  }
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : Runs == 0 || bRouteUnknown ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetNumberField(TEXT("guards"), Placed);
  Out->SetNumberField(TEXT("lights"), Lights.Num());
  Out->SetArrayField(TEXT("unreadLights"), UnreadLights(Lights));
  Out->SetNumberField(TEXT("runs"), Runs);
  Out->SetNumberField(TEXT("steps"), Steps);
  Out->SetNumberField(TEXT("checks"), Checks);
  Out->SetNumberField(TEXT("wallsHeardThrough"), Walls);
  // The floors the judged footsteps stood on, by their surface type's name.
  TArray<TSharedPtr<FJsonValue>> Floors;
  for (const int32 Type : Surfaces) {
    Floors.Add(MakeShared<FJsonValueString>(Type == INDEX_NONE ? FString(TEXT("none")) : McpSurfaceTypes::Name(Type)));
  }
  Out->SetArrayField(TEXT("footstepSurfaces"), Floors);
  Judge.WriteInto(Out, {TEXT("data"), TEXT("wiring"), TEXT("conformance"), TEXT("sneak"), TEXT("challenge"), TEXT("restored")});
  return Out;
}
} // namespace McpStealth
