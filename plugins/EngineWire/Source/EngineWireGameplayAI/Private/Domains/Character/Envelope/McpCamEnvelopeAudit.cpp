// Copyright (c) 2025 EngineWire Contributors
// audit_camera_envelope: a Character's spring-arm camera judged over an area as the class holds it now; the level is
// left as it was. Rules: collision (the arm sweeps its probe), crush (at least coverage of the views keep
// minArmFraction of the arm), sight (no view hides the pawn's head), clip (no camera inside something), pops (at most
// one neighbouring-yaw pair in twenty jumps by popCm), and engine: the class, spawned at stand points and its real
// spring arm ticked at views, puts its camera where the model does (within a centimetre).
#include "Domains/Character/Envelope/McpCamEnvelope.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/SpringArmComponent.h"
#include "UObject/Package.h"

namespace McpCamEnvelope {
namespace {
void Row(const TSharedPtr<FJsonObject> &Rules, const TCHAR *Name, int32 Checked, int32 Failed) {
  const TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
  R->SetNumberField(TEXT("checked"), Checked);
  R->SetNumberField(TEXT("failed"), Failed);
  Rules->SetObjectField(Name, R);
}

// The class's own spring arm, spawned at Points (a spread of them) and ticked at views: views compared, and where the
// engine's camera and the model's parted.
int32 Engine(UWorld &World, UBlueprint &Blueprint, const FRig &Rig, const TArray<FVector> &Points, const FOptions &O, int32 &OutChecked, TArray<FString> &OutWhere) {
  int32 Failed = 0;
  OutChecked = 0;
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags |= RF_Transient;
  const int32 Stride = FMath::Max(1, Points.Num() / 8);
  for (int32 P = 0; P < Points.Num(); P += Stride) {
    AActor *Probe = World.SpawnActor<AActor>(Blueprint.GeneratedClass, Points[P], FRotator::ZeroRotator, Params);
    USpringArmComponent *Arm = Probe ? Probe->FindComponentByClass<USpringArmComponent>() : nullptr;
    for (int32 V = 0; Arm && V < 4; ++V) {
      const FRotator View(O.Pitches[V % O.Pitches.Num()], 90.0 * V + 17.0, 0);
      Arm->bUsePawnControlRotation = false;
      Arm->bEnableCameraLag = false;
      Arm->bEnableCameraRotationLag = false;
      Arm->SetWorldRotation(View);
      Arm->TickComponent(0.0f, LEVELTICK_All, nullptr);
      double Length = 0;
      const FVector Model = EndOf(World, Rig, Probe->GetActorLocation(), View, Probe, Length);
      const FVector Real = Arm->GetSocketLocation(USpringArmComponent::SocketName);
      ++OutChecked;
      if (FVector::Dist(Model, Real) > 1.0) {
        ++Failed;
        OutWhere.Add(FString::Printf(TEXT("at (%.0f, %.0f, %.0f) looking %.0f, pitch %.0f the engine puts the camera %.1f cm from the model"), Points[P].X,
                                     Points[P].Y, Points[P].Z, View.Yaw, View.Pitch, FVector::Dist(Model, Real)));
      }
    }
    if (Probe) {
      World.DestroyActor(Probe);
    }
  }
  return Failed;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  USpringArmComponent *Arm = ArmOf(Blueprint, OutWhy);
  if (!Arm) {
    OutCode = TEXT("NO_SPRING_ARM");
    return nullptr;
  }
  TArray<FVector> Points;
  FBox Area(ForceInit);
  FStandNote Note;
  if (!StandPoints(World, Blueprint, Payload, Points, Area, OutWhy, OutCode, &Note)) {
    return nullptr;
  }
  const FRig Rig = RigOf(Blueprint, *Arm);
  const FOptions O = OptionsOf(Payload);
  const FTally T = Evaluate(World, Rig, Points, O, nullptr);
  UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
  const bool bWasDirty = Package && Package->IsDirty();
  int32 EngineChecked = 0;
  TArray<FString> EngineWhere;
  const int32 EngineFailed = Engine(World, Blueprint, Rig, Points, O, EngineChecked, EngineWhere);
  if (Package) {
    Package->SetDirtyFlag(bWasDirty);
  }
  const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
  Row(Rules, TEXT("collision"), 1, Rig.bCollision ? 0 : 1);
  Row(Rules, TEXT("crush"), 1, T.Kept() >= O.Coverage ? 0 : 1);
  Row(Rules, TEXT("sight"), T.Views, T.Occluded);
  Row(Rules, TEXT("clip"), T.Views, T.Clipping);
  Row(Rules, TEXT("pops"), 1, T.Pops <= O.PopShare * T.PopPairs ? 0 : 1);
  Row(Rules, TEXT("engine"), EngineChecked, EngineFailed);
  const bool bPass = Rig.bCollision && T.Holds(O) && EngineFailed == 0 && EngineChecked > 0;
  TArray<TSharedPtr<FJsonValue>> Violations;
  for (const TPair<FString, FString> &F : T.Faults) {
    const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
    V->SetStringField(TEXT("rule"), F.Key);
    V->SetStringField(TEXT("where"), F.Value);
    Violations.Add(MakeShared<FJsonValueObject>(V));
  }
  if (EngineChecked == 0) {
    // The pass needs the engine's own camera at one stand point at least: with none checked there is no evidence.
    const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
    V->SetStringField(TEXT("rule"), TEXT("engine"));
    V->SetStringField(TEXT("where"), FString::Printf(TEXT("no view was checked with the engine's camera (%d stand point(s), %d view(s))"), T.Points, T.Views));
    Violations.Add(MakeShared<FJsonValueObject>(V));
  }
  for (const FString &Where : EngineWhere) {
    const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
    V->SetStringField(TEXT("rule"), TEXT("engine"));
    V->SetStringField(TEXT("where"), Where);
    Violations.Add(MakeShared<FJsonValueObject>(V));
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("verdict"), bPass ? TEXT("pass") : TEXT("fail"));
  Out->SetStringField(TEXT("arm"), Arm->GetName().Replace(TEXT("_GEN_VARIABLE"), TEXT("")));
  Out->SetNumberField(TEXT("armLength"), Rig.ArmLength);
  Out->SetNumberField(TEXT("probeSize"), Rig.Probe);
  Out->SetNumberField(TEXT("points"), T.Points);
  TArray<TSharedPtr<FJsonValue>> From;
  for (const FString &Name : Note.From) {
    From.Add(MakeShared<FJsonValueString>(Name));
  }
  Out->SetArrayField(TEXT("from"), From);
  Out->SetNumberField(TEXT("unreached"), Note.Unreached);
  if (Note.bBudget) {
    Out->SetBoolField(TEXT("budgetExhausted"), true);
  }
  Out->SetNumberField(TEXT("views"), T.Views);
  Out->SetNumberField(TEXT("kept"), FMath::RoundToDouble(T.Kept() * 1000.0) / 1000.0);
  Out->SetNumberField(TEXT("meanArm"), FMath::RoundToDouble(T.MeanLength));
  Out->SetNumberField(TEXT("occluded"), T.Occluded);
  Out->SetNumberField(TEXT("clipping"), T.Clipping);
  Out->SetNumberField(TEXT("pops"), T.Pops);
  Out->SetObjectField(TEXT("rules"), Rules);
  Out->SetArrayField(TEXT("violations"), Violations);
  return Out;
}
} // namespace McpCamEnvelope
