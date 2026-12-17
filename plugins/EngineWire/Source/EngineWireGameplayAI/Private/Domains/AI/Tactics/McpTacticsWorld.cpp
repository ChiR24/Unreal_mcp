// Copyright (c) 2025 EngineWire Contributors
// The audit's scene. The raw values follow the engine's tests exactly: a trace test runs a line from the threat's
// location raised by the context height to the point raised by the item height on its channel, ignoring the threat
// (EnvQueryTest_Trace, RunLineTraceTo); a distance test takes the 3D distance in float; the flank test the 2D cosine of
// the threat's facing and the line from the threat to the point (EnvQueryTest_Dot, Dot2D).
#include "Domains/AI/Tactics/McpTacticsWorld.h"
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "BehaviorTree/BlackboardComponent.h"
#include "BehaviorTree/BlackboardData.h"
#include "Components/CapsuleComponent.h"
#include "EngineUtils.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "GameFramework/Character.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "UObject/Package.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpTactics {
namespace {
bool PointOf(const TSharedPtr<FJsonValue> &Value, FVector &Out) {
  const TArray<TSharedPtr<FJsonValue>> *Array = nullptr;
  const TSharedPtr<FJsonObject> *Object = nullptr;
  if (Value.IsValid() && Value->TryGetArray(Array) && Array->Num() == 3) {
    Out = FVector((*Array)[0]->AsNumber(), (*Array)[1]->AsNumber(), (*Array)[2]->AsNumber());
    return true;
  }
  if (Value.IsValid() && Value->TryGetObject(Object) && (*Object)->HasField(TEXT("x")) && (*Object)->HasField(TEXT("y")) && (*Object)->HasField(TEXT("z"))) {
    Out = FVector((*Object)->GetNumberField(TEXT("x")), (*Object)->GetNumberField(TEXT("y")), (*Object)->GetNumberField(TEXT("z")));
    return true;
  }
  return false;
}

AActor *SpawnAt(UWorld &World, UClass *Class, const FVector &At, const FRotator &Turn) {
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags |= RF_Transient;
  return World.SpawnActor<AActor>(Class, At, Turn, Params);
}

double HalfHeightOf(const UClass &Class) {
  const ACharacter *Character = Cast<ACharacter>(Class.GetDefaultObject());
  return Character && Character->GetCapsuleComponent() ? Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 88.0;
}
} // namespace

bool Stage(FScene &Scene, UClass &Soldier, UBlackboardData &Blackboard, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  OutCode = TEXT("INVALID_ARGUMENT");
  const TArray<TSharedPtr<FJsonValue>> *Squad = nullptr;
  if (!Payload->TryGetArrayField(TEXT("squad"), Squad) || Squad->Num() < 1 || Squad->Num() > 12) {
    OutWhy = TEXT("squad lists where each soldier stands, 1 to 12 points ([x, y, z] or {x, y, z})");
    return false;
  }
  const TSharedPtr<FJsonValue> ThreatField = Payload->TryGetField(TEXT("threat"));
  FVector ThreatAt;
  const FString ThreatName = ThreatField.IsValid() && ThreatField->Type == EJson::String ? ThreatField->AsString() : FString();
  if (ThreatName.IsEmpty() && !PointOf(ThreatField, ThreatAt)) {
    OutWhy = TEXT("threat is the actor the squad hides from (its name or label) or where it stands ([x, y, z] or {x, y, z})");
    return false;
  }
  for (TActorIterator<AActor> It(&Scene.World); It && !ThreatName.IsEmpty() && !Scene.Threat; ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      continue;
    }
    Scene.Threat = It->GetName() == ThreatName || It->GetActorLabel() == ThreatName ? *It : nullptr;
  }
  if (!ThreatName.IsEmpty() && !Scene.Threat) {
    OutWhy = FString::Printf(TEXT("No actor named %s in the level"), *ThreatName);
    OutCode = TEXT("ACTOR_NOT_FOUND");
    return false;
  }
  if (!Scene.Threat) {
    const FRotator Facing(0, GetJsonNumberField(Payload, TEXT("threatYaw"), 0.0), 0);
    Scene.Threat = SpawnAt(Scene.World, ACharacter::StaticClass(), ThreatAt + FVector(0, 0, HalfHeightOf(*ACharacter::StaticClass()) + 2), Facing);
    Scene.Spawned.Add(Scene.Threat);
  }
  const double Half = HalfHeightOf(Soldier);
  for (const TSharedPtr<FJsonValue> &Each : *Squad) {
    FVector Feet;
    if (!PointOf(Each, Feet)) {
      OutWhy = TEXT("each squad point is [x, y, z] or {x, y, z}");
      return false;
    }
    APawn *Probe = Cast<APawn>(SpawnAt(Scene.World, &Soldier, Feet + FVector(0, 0, Half + 2), FRotator::ZeroRotator));
    if (!Probe) {
      OutWhy = FString::Printf(TEXT("%s could not be placed at %s"), *Soldier.GetName(), *Feet.ToString());
      OutCode = TEXT("SPAWN_FAILED");
      return false;
    }
    Scene.Spawned.Add(Probe);
    Scene.Members.Add(Probe);
    // Its squad's tag, as BeginPlay gives a soldier in play: the squad's graphs list their squadmates by it.
    if (const FNameProperty *SquadName = CastField<FNameProperty>(Soldier.FindPropertyByName(Vars::SquadName))) {
      Probe->Tags.AddUnique(SquadName->GetPropertyValue_InContainer(Probe));
    }
    UBlackboardComponent *Board = NewObject<UBlackboardComponent>(Probe, NAME_None, RF_Transient);
    Board->RegisterComponent();
    Board->InitializeBlackboard(Blackboard);
    Board->SetValueAsObject(ThreatKey, Scene.Threat);
  }
  Scene.Bare = DuplicateObject<UEnvQuery>(&Scene.Query, GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UEnvQuery::StaticClass(), TEXT("TacticsGrid")));
  for (UEnvQueryOption *Option : Scene.Bare->GetOptionsMutable()) {
    Option->Tests.Reset();
  }
#if USE_EQS_DEBUGGER
  UEnvQueryManager::NotifyAssetUpdate(&Scene.Query);
  if (Scene.Advance) {
    UEnvQueryManager::NotifyAssetUpdate(Scene.Advance);
  }
#endif
  return true;
}

bool Unstage(FScene &Scene) {
  bool bGone = true;
  for (AActor *Each : Scene.Spawned) {
    Scene.World.DestroyActor(Each);
    bGone = bGone && !IsValid(Each);
  }
#if USE_EQS_DEBUGGER
  UEnvQueryManager::NotifyAssetUpdate(&Scene.Query); // drops the bare grid's cached instance
  if (Scene.Advance) {
    UEnvQueryManager::NotifyAssetUpdate(Scene.Advance);
  }
#endif
  return bGone;
}

TArray<FRaw> Raws(const FScene &Scene, int32 Member, const TArray<FVector> &Points, const TArray<FVector> &Claims) {
  const FVector Threat = Scene.Threat->GetActorLocation();
  const FVector Eye = Threat + FVector(0, 0, float(Scene.Spec.ThreatEye));
  const FVector Facing = Scene.Threat->GetActorRotation().Vector();
  const FVector Querier = Scene.Members[Member]->GetActorLocation();
  FCollisionQueryParams Params(SCENE_QUERY_STAT(EnvQueryTrace), false);
  Params.AddIgnoredActor(Scene.Threat);
  TArray<FRaw> Out;
  for (const FVector &P : Points) {
    FRaw &R = Out.AddDefaulted_GetRef();
    R.At = P;
    R.bCovered = Scene.World.LineTraceTestByChannel(Eye, P + FVector(0, 0, float(Scene.Spec.CrouchHeight)), ECC_Visibility, Params);
    R.bPeek = !Scene.World.LineTraceTestByChannel(Eye, P + FVector(0, 0, float(Scene.Spec.PeekHeight)), ECC_Visibility, Params);
    R.Move = float(FVector::Distance(P, Querier));
    R.Threat = float(FVector::Distance(P, Threat));
    R.Dot = float(Facing.CosineAngle2D((P - Threat).GetSafeNormal()));
    R.Forward = float((P - Querier).GetSafeNormal().CosineAngle2D((Threat - Querier).GetSafeNormal()));
    for (const FVector &C : Claims) {
      R.Claims.Add(float(FVector::Distance(P, C)));
    }
  }
  return Out;
}

TArray<FFound> Run(FScene &Scene, int32 Member, EMode Mode, bool bBare, bool bAdvance) {
  TArray<FFound> Out;
  UEnvQueryManager *Manager = UEnvQueryManager::GetCurrent(&Scene.World);
  if (!Manager) {
    return Out;
  }
  UEnvQuery *Query = bBare ? Scene.Bare : bAdvance ? Scene.Advance : &Scene.Query;
  if (!Query) {
    return Out;
  }
  const FEnvQueryRequest Request(Query, Scene.Members[Member]);
  const TSharedPtr<FEnvQueryResult> Result =
      Manager->RunInstantQuery(Request, Mode == EMode::All ? EEnvQueryRunMode::AllMatching : EEnvQueryRunMode::SingleResult);
  // A SingleResult run that keeps EQS debug data swaps its pick to item 0 and leaves the rest in place.
  const int32 Count = !Result.IsValid() || !Result->IsSuccessful() ? 0 : Mode == EMode::Single ? FMath::Min(1, Result->Items.Num()) : Result->Items.Num();
  for (int32 I = 0; I < Count; ++I) {
    Out.Add({Result->GetItemAsLocation(I), Result->GetItemScore(I)});
  }
  return Out;
}

void Claim(FScene &Scene, int32 Member, const FVector *At) {
  UBlackboardComponent *Board = Scene.Members[Member]->FindComponentByClass<UBlackboardComponent>();
  if (Board && At) {
    Board->SetValueAsVector(CoverKey, *At);
  } else if (Board) {
    Board->ClearValue(CoverKey);
  }
}

double PathLength(const FScene &Scene, int32 Member, const FVector &To) {
  const UNavigationPath *Path = UNavigationSystemV1::FindPathToLocationSynchronously(&Scene.World, Scene.Members[Member]->GetActorLocation(), To, Scene.Members[Member]);
  return Path && Path->IsValid() && !Path->IsPartial() ? Path->GetPathLength() : -1.0;
}
} // namespace McpTactics
