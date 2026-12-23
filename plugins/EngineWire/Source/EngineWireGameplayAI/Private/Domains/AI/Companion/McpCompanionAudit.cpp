// Copyright (c) 2025 EngineWire Contributors
// audit_companion: the compiled companion judged as it stands and as placed. Rules: data (each companion's tuning:
// distances and speeds in order, a slot outside the arrive distance); wiring (CompanionSlot, CompanionSeen,
// CompanionDecide, the dispatchers, the BeginPlay that starts the CompanionThink timer; a mount's CompanionMount,
// CompanionDismount and the Tick that polls its key); conformance (a probe of the class, out of the level's way, has its compiled
// CompanionDecide held to the model after every step over scripted and seeded leaders, its CompanionSlot to the
// model's slot, and its CompanionSeen of points about each placed companion to the camera's cone and the level's
// geometry); follow (a leader walked over the nav mesh to seeded stops, the companion played behind it: it settles at
// every stop within settleSeconds and keeps up); block (it never stands in the walking leader's way longer than a
// second); teleport (each unseen teleport lands on the nav mesh); mount (with no rider in reach, mounting and
// dismounting change nothing); restored.
#include "Domains/AI/Companion/McpCompanionVars.h"
#include "Domains/AI/Companion/McpCompanionWorld.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Math/RandomStream.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpCompanion {
bool JudgeConformance(UWorld &World, AActor &Probe, const FSpec &Spec, const TArray<FVector> &Sites, FMcpRuleJudge &Judge, int32 &Runs, int32 &Steps, int32 &Checks);

namespace {
AActor *SpawnAt(UWorld &World, UClass *Class, const FVector &At) {
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags |= RF_Transient;
  return World.SpawnActor<AActor>(Class, At, FRotator::ZeroRotator, Params);
}

bool StartOf(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FVector &Out, FString &OutWhy, FString &OutCode) {
  const TSharedPtr<FJsonValue> Value = Payload->TryGetField(TEXT("start"));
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
  OutWhy = Name.IsEmpty() ? TEXT("start is a point [x, y, z] or an actor's name") : FString::Printf(TEXT("No actor named %s in the level"), *Name);
  OutCode = Name.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NOT_FOUND");
  return false;
}

TSharedPtr<FJsonObject> FollowJson(const FFollowResult &F) {
  const TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
  R->SetBoolField(TEXT("ran"), F.bRan);
  if (!F.Note.IsEmpty()) {
    R->SetStringField(TEXT("note"), F.Note);
  }
  for (const TPair<const TCHAR *, double> &Each : TArray<TPair<const TCHAR *, double>>{
           {TEXT("seconds"), F.Seconds}, {TEXT("stops"), F.Stops}, {TEXT("settledStops"), F.Settled}, {TEXT("worstSettleSeconds"), F.WorstSettle},
           {TEXT("maxLag"), F.MaxLag}, {TEXT("teleports"), F.Teleports}, {TEXT("yields"), F.Yields}, {TEXT("wanders"), F.Wanders},
           {TEXT("longestBlockSeconds"), F.LongestBlock * StepSeconds}}) {
    R->SetNumberField(Each.Key, FMath::RoundToDouble(Each.Value * 1000.0) / 1000.0);
  }
  return R;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  UClass *Class = Blueprint.GeneratedClass;
  FSpec Defaults;
  if (!Class || !ReadObject(*Class, Class->GetDefaultObject(), Defaults)) {
    OutWhy = FString::Printf(TEXT("%s holds no companion: compile_companion writes it"), *Blueprint.GetName());
    OutCode = TEXT("NOT_COMPILED");
    return nullptr;
  }
  FLeader Leader;
  for (const TPair<const TCHAR *, double *> &Each : TArray<TPair<const TCHAR *, double *>>{{TEXT("leaderSpeed"), &Leader.Speed}, {TEXT("leaderHalfHeight"), &Leader.HalfHeight},
                                                                                       {TEXT("routeRadius"), &Leader.Radius}, {TEXT("settleSeconds"), &Leader.SettleSeconds}}) {
    *Each.Value = GetJsonNumberField(Payload, Each.Key, *Each.Value);
  }
  Leader.Stops = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("stops"), Leader.Stops)), 1, 20);
  Leader.Seed = static_cast<int32>(GetJsonNumberField(Payload, TEXT("seed"), Leader.Seed));
  FVector Start = FVector::ZeroVector;
  bool bStart = Payload->HasField(TEXT("start"));
  if (bStart && !StartOf(World, Payload, Start, OutWhy, OutCode)) {
    return nullptr;
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  FMcpRuleJudge Judge;
  TArray<TPair<FString, FSpec>> Placed;
  TArray<FVector> Sites;
  for (TActorIterator<AActor> It(&World, Class); It; ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      continue; // one another team placed in its level is neither judged nor named for a caller held to paths
    }
    FSpec Spec;
    Judge(TEXT("data"), ReadObject(*Class, *It, Spec), FString::Printf(TEXT("%s does not hold the companion's variables"), *It->GetActorLabel()));
    FString Why;
    Judge(TEXT("data"), CheckSpec(Spec, Why), FString::Printf(TEXT("%s: %s"), *It->GetActorLabel(), *Why));
    Placed.Add({It->GetActorLabel(), Spec});
    Sites.Add(It->GetActorLocation());
    Start = bStart ? Start : It->GetActorLocation();
    bStart = true;
  }
  for (const TCHAR *Fn : {TEXT("CompanionSlot"), TEXT("CompanionSeen"), TEXT("CompanionDecide")}) {
    Judge(TEXT("wiring"), Class->FindFunctionByName(Fn) != nullptr, FString::Printf(TEXT("the class has no %s"), Fn));
  }
  for (const TCHAR *Dispatcher : {TEXT("OnCompanionModeChanged"), TEXT("OnCompanionTeleported")}) {
    Judge(TEXT("wiring"), Class->FindPropertyByName(Dispatcher) != nullptr, FString::Printf(TEXT("the class has no %s dispatcher"), Dispatcher));
  }
  Judge(TEXT("wiring"), McpBlueprintBehaviour::FindOwned(&Blueprint, TEXT("Companion")).Num() > 0, TEXT("the companion's BeginPlay does not start its CompanionThink timer"));
  if (Defaults.bMount) {
    for (const TCHAR *Name : {TEXT("CompanionDismount"), TEXT("OnCompanionMounted"), TEXT("OnCompanionDismounted")}) {
      Judge(TEXT("wiring"), Class->FindFunctionByName(Name) || Class->FindPropertyByName(Name), FString::Printf(TEXT("the mount has no %s"), Name));
    }
    Judge(TEXT("wiring"), McpBlueprintBehaviour::FindOwned(&Blueprint, TEXT("CompanionMount")).Num() > 0, TEXT("the mount's Tick does not poll its key"));
  }

  UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
  const bool bWasDirty = Package && Package->IsDirty();
  const FVector Site(0, 0, 200000.0);
  AActor *Probe = SpawnAt(World, Class, Site);
  int32 Runs = 0, Steps = 0, Checks = 0;
  if (Probe) {
    JudgeConformance(World, *Probe, Defaults, Sites.Num() > 0 ? Sites : TArray<FVector>{bStart ? Start : Site}, Judge, Runs, Steps, Checks);
    for (const TPair<FString, FSpec> &Each : Placed) {
      WriteSpec(*Probe, Each.Value);
      int32 Ignored = 0;
      JudgeConformance(World, *Probe, Each.Value, {}, Judge, Ignored, Steps, Checks);
    }
    if (Defaults.bMount) {
      const McpRecipeSteps::FVars V(*Class, Probe);
      bool bMounted = true;
      FEditorScriptExecutionGuard Guarded;
      for (const TCHAR *Fn : {TEXT("CompanionMount"), TEXT("CompanionDismount")}) {
        if (UFunction *F = Probe->FindFunction(Fn)) {
          Probe->ProcessEvent(F, nullptr);
        }
      }
      Judge(TEXT("mount"), V.Scalar(Vars::Mounted, bMounted) && !bMounted, TEXT("with no rider in reach the companion counts itself mounted"));
      ++Checks;
    }
  }
  const FSpec &Spec = Placed.Num() > 0 ? Placed[0].Value : Defaults;
  FFollowResult Follow;
  Follow.Note = TEXT("no start given and no companion placed in the level");
  if (bStart) {
    Follow = McpCompanion::Follow(World, Spec, Start, Leader);
    Judge(TEXT("follow"), Follow.bRan, Follow.Note);
    Judge(TEXT("follow"), Spec.Run > Leader.Speed, FString::Printf(TEXT("runSpeed %g does not outrun the leader's %g: it can never catch up"), Spec.Run, Leader.Speed));
    Judge(TEXT("follow"), !Follow.bRan || Follow.Settled == Follow.Stops,
          FString::Printf(TEXT("it settled at %d of %d stops within %g s (the worst took %.1f s)"), Follow.Settled, Follow.Stops, Leader.SettleSeconds, Follow.WorstSettle));
    Judge(TEXT("block"), Follow.LongestBlock <= 10, FString::Printf(TEXT("it stood in the walking leader's way for %.1f s"), Follow.LongestBlock * StepSeconds));
    Judge(TEXT("teleport"), Follow.OffNav == 0, FString::Printf(TEXT("%d of %d teleports found no nav mesh at the slot"), Follow.OffNav, Follow.Teleports));
  }
  Out->SetObjectField(TEXT("follow"), FollowJson(Follow));
  bool bGone = true;
  if (Probe) {
    World.DestroyActor(Probe);
    bGone = !IsValid(Probe);
  }
  Judge(TEXT("restored"), bGone, TEXT("the probe was left in the level"));
  if (Package) {
    Package->SetDirtyFlag(bWasDirty);
  }
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : Runs == 0 ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetNumberField(TEXT("companions"), Placed.Num());
  Out->SetBoolField(TEXT("mount"), Defaults.bMount);
  Out->SetNumberField(TEXT("runs"), Runs);
  Out->SetNumberField(TEXT("steps"), Steps);
  Out->SetNumberField(TEXT("checks"), Checks);
  Judge.WriteInto(Out, {TEXT("data"), TEXT("wiring"), TEXT("conformance"), TEXT("follow"), TEXT("block"), TEXT("teleport"), TEXT("mount"), TEXT("restored")});
  return Out;
}
} // namespace McpCompanion
