// Copyright (c) 2025 EngineWire Contributors
// audit_weapon_handling: a compiled weapon judged as it stands, from the class's variables. Rules: the data rules
// (McpWeaponRules.cpp); wiring (WeaponStep, WeaponFire, WeaponShoot, the WeaponTick timer and both keys' bindings);
// conformance (a probe of the class, placed out of the level's way and dry, has its compiled WeaponStep held to
// McpWeapon::Step after every frame: two magazines held through a reload, a tap at every frame of the cooldown and past
// it, reloads mid-magazine and during a reload, and seeded random play); engine (the engine flies the round as the
// model does: a projectile's own Projectile Movement ticked at 60 Hz stays within a centimetre of the model's flight,
// or the compiled trace, shot level at a wall at the zero range, strikes it within a centimetre of the model's
// height); restored (the probe, the wall and any round gone; the level's dirty flag as it was).
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Combat/Weapon/McpWeaponRules.h"
#include "Domains/Combat/Weapon/McpWeaponVars.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/LevelBounds.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Math/RandomStream.h"
#include "UObject/Package.h"
#include "UObject/Script.h"

namespace McpWeapon {
namespace {
AActor *SpawnAt(UWorld &World, UClass *Class, const FVector &At, const FRotator &Turn = FRotator::ZeroRotator) {
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags |= RF_Transient;
  return World.SpawnActor<AActor>(Class, At, Turn, Params);
}

struct FHarness {
  const FSpec &Spec;
  AActor &Probe;
  FMcpRuleJudge &Judge;
  int32 Runs = 0, Frames = 0;

  bool Run(const FString &Label, int32 Count, TFunctionRef<FInput(int32, const FState &)> Policy) {
    FState S = Initial(Spec);
    WriteState(Probe, S);
    ++Runs;
    for (int32 F = 0; F < Count; ++F) {
      const FInput In = Policy(F, S);
      const bool bDriven = Drive(Probe, In);
      Step(Spec, In, S);
      ++Frames;
      FString Why = bDriven ? FString() : TEXT("WeaponStep did not run");
      if (!bDriven || !Same(S, ReadState(Probe), Why)) {
        Judge(TEXT("conformance"), false, FString::Printf(TEXT("%s, frame %d (fire %d, reload %d): %s"), *Label, F + 1, In.bFire, In.bReload, *Why));
        return false;
      }
    }
    Judge(TEXT("conformance"), true, FString());
    return true;
  }
};

// The engine's flight of the round against the model's: a projectile ticked, or the compiled trace shot at a wall.
void JudgeEngine(UWorld &World, const FSpec &Spec, AActor &Probe, const FVector &Site, TArray<AActor *> &Spawned, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Out) {
  UClass *Projectile = Spec.Projectile.IsEmpty() ? nullptr : LoadObject<UClass>(nullptr, *Spec.Projectile);
  double Worst = 0;
  if (Projectile) {
    AActor *Round = SpawnAt(World, Projectile, Site + FVector(0, 0, 3000), FRotator(Spec.Zero, 0, 0));
    UProjectileMovementComponent *Move = Round ? Round->FindComponentByClass<UProjectileMovementComponent>() : nullptr;
    if (Round) {
      Spawned.Add(Round);
    }
    // An editor world never initializes the component, so it is pointed at the root it moves, as play would.
    if (Move && !Move->UpdatedComponent) {
      Move->SetUpdatedComponent(Round->GetRootComponent());
    }
    if (!Move || !Move->UpdatedComponent) {
      Judge(TEXT("engine"), false, FString::Printf(TEXT("%s spawned without a Projectile Movement moving it"), *Spec.Projectile));
      return;
    }
    const FVector Start = Move->UpdatedComponent->GetComponentLocation();
    Move->Velocity = FRotator(Spec.Zero, 0, 0).Vector() * Spec.Speed;
    const int32 Steps = FMath::Min(240, FMath::CeilToInt(Spec.Range / Spec.Speed / StepSeconds) + 1);
    const TArray<FVector2D> Model = Flight(Spec, Spec.Zero, StepSeconds, Steps);
    for (int32 I = 0; I < Steps && IsValid(Round); ++I) {
      Move->TickComponent(static_cast<float>(StepSeconds), LEVELTICK_All, nullptr);
      const FVector Off = Move->UpdatedComponent->GetComponentLocation() - Start;
      Worst = FMath::Max(Worst, FVector2D(Off.X - Model[I].X, Off.Z - Model[I].Y).Size() + FMath::Abs(Off.Y));
    }
    Judge(TEXT("engine"), Worst <= 1.0, FString::Printf(TEXT("the engine flies %s up to %.2f cm off the model"), *Projectile->GetName(), Worst));
    Out->SetNumberField(TEXT("engineCm"), Worst);
    return;
  }
  // The trace, shot level from the probe at a wall standing at the zero range.
  UFunction *Shoot = Probe.FindFunction(TEXT("WeaponShoot"));
  UStaticMesh *Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
  FVector Eyes;
  FRotator Look;
  Probe.GetActorEyesViewPoint(Eyes, Look);
  AStaticMeshActor *Wall = Cube ? Cast<AStaticMeshActor>(SpawnAt(World, AStaticMeshActor::StaticClass(), Eyes + FVector(Spec.ZeroRange + 10.0, 0, 0))) : nullptr;
  if (!Shoot || !Wall) {
    Judge(TEXT("engine"), false, TEXT("WeaponShoot or the test wall is missing"));
    return;
  }
  Spawned.Add(Wall);
  Wall->GetStaticMeshComponent()->SetStaticMesh(Cube);
  Wall->SetActorScale3D(FVector(0.2, 40.0, 40.0));
  Wall->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));
  FState S = Initial(Spec);
  S.Spread = 0;
  WriteState(Probe, S);
  FMcpScopedParamBlock Params(Shoot);
  {
    FEditorScriptExecutionGuard Guard;
    Probe.ProcessEvent(Shoot, Params.Data());
  }
  FVector Hit = FVector::ZeroVector, From = FVector::ZeroVector;
  if (const FStructProperty *P = CastField<FStructProperty>(Probe.GetClass()->FindPropertyByName(Vars::LastHit))) {
    Hit = *P->ContainerPtrToValuePtr<FVector>(&Probe);
  }
  if (const FStructProperty *P = CastField<FStructProperty>(Probe.GetClass()->FindPropertyByName(Vars::Origin))) {
    From = *P->ContainerPtrToValuePtr<FVector>(&Probe);
  }
  FSpec Trace = Spec;
  Trace.MaxSpeed = 0;
  double Height = 0;
  const bool bModel = HeightAt(Trace, Spec.Zero, Hit.X - From.X, Height);
  Worst = bModel ? FMath::Abs((Hit.Z - From.Z) - Height) : TNumericLimits<double>::Max();
  Judge(TEXT("engine"), bModel && Hit.X > From.X + 1.0 && Worst <= 1.0,
        FString::Printf(TEXT("the trace struck %.1f cm ahead at height %.2f, the model says %.2f"), Hit.X - From.X, Hit.Z - From.Z, Height));
  Out->SetNumberField(TEXT("engineCm"), Worst);
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  UClass *Class = Blueprint.GeneratedClass;
  FSpec Spec;
  if (!Class || !ReadClass(*Class, Spec)) {
    OutCode = TEXT("NOT_A_WEAPON");
    OutWhy = FString::Printf(TEXT("%s holds no weapon handling: compile_weapon_handling writes it"), *Blueprint.GetName());
    return nullptr;
  }
  FMcpRuleJudge Judge;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  JudgeData(Spec, BarsOf(Payload), Judge, Out);
  for (const TCHAR *Fn : {TEXT("WeaponStep"), TEXT("WeaponFire"), TEXT("WeaponShoot"), TEXT("WeaponTick")}) {
    Judge(TEXT("wiring"), Class->FindFunctionByName(Fn) != nullptr, FString::Printf(TEXT("%s is not compiled"), Fn));
  }
  for (const TCHAR *Tag : {TEXT("WeaponFireKey"), TEXT("WeaponReloadKey")}) {
    Judge(TEXT("wiring"), McpBlueprintBehaviour::FindOwned(&Blueprint, Tag).Num() > 0, FString::Printf(TEXT("%s has no binding"), Tag));
  }
  int32 Runs = 0, Frames = 0;
  UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
  const bool bWasDirty = Package && Package->IsDirty();
  const FBox Bounds = World.PersistentLevel ? ALevelBounds::CalculateLevelBounds(World.PersistentLevel) : FBox(ForceInit);
  const FVector Site = Bounds.IsValid ? FVector(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Max.Z + 20000.0) : FVector(0, 0, 20000.0);
  AActor *Probe = SpawnAt(World, Class, Site);
  TArray<AActor *> Spawned;
  if (Probe) {
    if (const FBoolProperty *Dry = CastField<FBoolProperty>(Class->FindPropertyByName(Vars::Dry))) {
      Dry->SetPropertyValue_InContainer(Probe, true);
    }
    FHarness H{Spec, *Probe, Judge};
    const int32 Cycle = FMath::CeilToInt(Spec.FramesPerShot());
    H.Run(TEXT("two magazines held"), (2 * Spec.Magazine + 2) * Cycle + 2 * Spec.ReloadFrames + 120, [](int32, const FState &) { return FInput{true, false}; });
    for (int32 Gap = 1; Gap <= Cycle + 3; ++Gap) {
      H.Run(FString::Printf(TEXT("a tap %d frames after the first"), Gap), Cycle * 3 + Gap, [Gap](int32 F, const FState &) { return FInput{F == 0 || F == Gap, false}; });
    }
    const int32 Some = FMath::Max(1, Spec.Magazine / 3) * Cycle;
    H.Run(TEXT("a reload mid-magazine and during it"), Some + Spec.ReloadFrames + 60, [Some](int32 F, const FState &) {
      return FInput{F < Some || F > Some + 20, F == Some + 2 || F == Some + 10};
    });
    FRandomStream Random(20261123);
    for (int32 R = 0; R < 16; ++R) {
      bool bDown = false;
      H.Run(FString::Printf(TEXT("random play %d"), R + 1), 600, [&](int32, const FState &) {
        bDown = Random.FRand() < 0.1f ? !bDown : bDown;
        return FInput{bDown, Random.FRand() < 0.01f};
      });
    }
    Runs = H.Runs;
    Frames = H.Frames;
    if (const FBoolProperty *Dry = CastField<FBoolProperty>(Class->FindPropertyByName(Vars::Dry))) {
      Dry->SetPropertyValue_InContainer(Probe, false);
    }
    JudgeEngine(World, Spec, *Probe, Site, Spawned, Judge, Out);
    Spawned.Add(Probe);
  }
  bool bGone = true;
  for (AActor *Each : Spawned) {
    World.DestroyActor(Each);
    bGone = bGone && !IsValid(Each);
  }
  Judge(TEXT("restored"), bGone, TEXT("a probe, the wall or a round was left in the level"));
  if (Package) {
    Package->SetDirtyFlag(bWasDirty);
  }
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : Runs == 0 ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetStringField(TEXT("mode"), Spec.Mode == EMode::Auto ? TEXT("auto") : Spec.Mode == EMode::Semi ? TEXT("semi") : TEXT("burst"));
  Out->SetNumberField(TEXT("rpm"), Spec.Rpm);
  Out->SetNumberField(TEXT("magazine"), Spec.Magazine);
  Out->SetStringField(TEXT("flight"), Spec.Projectile.IsEmpty() ? TEXT("trace") : Spec.Projectile);
  Out->SetNumberField(TEXT("runs"), Runs);
  Out->SetNumberField(TEXT("frames"), Frames);
  Judge.WriteInto(Out, {TEXT("rate"), TEXT("burst"), TEXT("recoil"), TEXT("recovery"), TEXT("spread"), TEXT("falloff"), TEXT("kill"), TEXT("zero"), TEXT("reach"), TEXT("wiring"),
                        TEXT("conformance"), TEXT("engine"), TEXT("restored")});
  return Out;
}
} // namespace McpWeapon
