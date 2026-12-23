// Copyright (c) 2025 EngineWire Contributors
// compile_vertical_slice and audit_vertical_slice (manage_blueprint): a level's keys, doors, treasures and goals made
// into a game by a director Actor Blueprint, placed with its actors set, and proved by the audit on the class it
// compiled to and the level it runs in.
#include "Core/Requests/McpLateReply.h"
#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/Slice/McpSlice.h"
#include "Domains/Blueprint/Slice/McpSlicePlace.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"

#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpBlueprintHandlers {
namespace {
UBlueprint *SliceBlueprint(const FBlueprintActionContext &Context, FString &Normalized) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  const FString Path = ResolveBlueprintRequestedPath();
  FString Error;
  UBlueprint *Blueprint = Path.IsEmpty() ? nullptr : LoadBlueprintAsset(Path, Normalized, Error);
  if (!Blueprint || !FBlueprintEditorUtils::IsActorBased(Blueprint)) {
    Bridge.SendAutomationError(RequestingSocket, RequestId,
                               Blueprint ? TEXT("A slice's director is an Actor Blueprint placed in the level") : (Error.IsEmpty() ? TEXT("blueprintPath must name a Blueprint") : *Error),
                               Blueprint ? TEXT("NOT_AN_ACTOR_BLUEPRINT") : TEXT("BLUEPRINT_NOT_FOUND"));
    return nullptr;
  }
  Normalized = Normalized.IsEmpty() ? Path : Normalized;
  return Blueprint;
}

// The placed director: the actor named, else the first of its class, in a level the caller may reach.
AActor *PlacedDirector(UWorld &World, UClass *Class, const FString &Name) {
  AActor *Named = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, Name, true);
  if (Named || !Name.IsEmpty()) {
    return Named && Named->IsA(Class) ? Named : nullptr;
  }
  for (TActorIterator<AActor> It(&World, Class); It; ++It) {
    if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      return *It;
    }
  }
  return nullptr;
}

// The director written from the slice (its items placed already when place asked it), placed with its actors set, and
// proved; the reply once the proof's level check is back. False when it was refused (the reply sent).
bool WriteSlice(UEngineWireSubsystem &Bridge, const FString &RequestId, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket, const FString &Target, UBlueprint *Blueprint,
                const FString &DirectorName, const TSharedPtr<FJsonObject> &LocalPayload, const McpSlice::FSpec &Spec, const TSharedPtr<FJsonObject> &Placed) {
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World || !Blueprint) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, World ? TEXT("The director Blueprint went while the items were placed") : TEXT("No editor world"),
                               World ? TEXT("BLUEPRINT_NOT_FOUND") : TEXT("EDITOR_NOT_READY"));
    return false;
  }
  // A director not placed yet goes into the editor's current level: asked before the Blueprint is written.
  if (!PlacedDirector(*World, Blueprint->GeneratedClass, DirectorName) && !McpCapabilityPrincipal::ActiveRequestPermitsObject(World->GetCurrentLevel())) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("The level the director would be placed in is outside this caller's paths. Nothing was changed."), TEXT("PATH_NOT_PERMITTED"));
    return false;
  }
  const McpBlueprintBehaviour::FAuthorResult Result = McpBlueprintBehaviour::Author(Bridge, RequestId, RequestingSocket, Target, McpSlice::Recipe(Spec));
  if (!Result.bApplied) {
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, false, Result.Message, Result.Report, Result.ErrorCode);
    return false;
  }
  const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Place Vertical Slice")), EMcpMutationDurability::EditorStateOnly, TArray<UObject *>());
  AActor *Director = PlacedDirector(*World, Blueprint->GeneratedClass, DirectorName);
  if (!Director) {
    const FVector At = ExtractVectorField(LocalPayload, TEXT("location"), Spec.Goals[0].Actor ? Spec.Goals[0].Actor->GetActorLocation() : FVector::ZeroVector);
    Director = SpawnActorInActiveWorld<AActor>(Blueprint->GeneratedClass, At, FRotator::ZeroRotator, DirectorName.IsEmpty() ? Blueprint->GetName() : DirectorName);
  }
  if (Director) {
    Director->Modify();
    const TPair<McpSlice::EKindOf, const TArray<McpSlice::FEntity> *> Kinds[] = {
        {McpSlice::EKindOf::Key, &Spec.Keys}, {McpSlice::EKindOf::Lock, &Spec.Locks}, {McpSlice::EKindOf::Goal, &Spec.Goals}, {McpSlice::EKindOf::Treasure, &Spec.Treasures}};
    for (const TPair<McpSlice::EKindOf, const TArray<McpSlice::FEntity> *> &Kind : Kinds) {
      for (int32 I = 0; I < Kind.Value->Num(); ++I) {
        if (FObjectProperty *Slot = CastField<FObjectProperty>(Director->GetClass()->FindPropertyByName(*McpSlice::Slot(Kind.Key, I)))) {
          Slot->SetObjectPropertyValue_InContainer(Director, (*Kind.Value)[I].Actor);
        }
      }
    }
    Director->MarkPackageDirty();
  }
  const TSharedPtr<FJsonObject> Report = Result.Report;
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  Report->SetStringField(TEXT("director"), Director ? Director->GetActorLabel() : FString());
  if (Placed) {
    Report->SetObjectField(TEXT("placement"), Placed);
  }
  Transaction.DescribeInto(Report);
  McpKeepForLaterReply(RequestId, Report); // the reply waits for the proof, and says what is wrong with what was placed too
  const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
  const int32 Counts[] = {Spec.Keys.Num(), Spec.Locks.Num(), Spec.Goals.Num(), Spec.Treasures.Num()};
  McpSlice::AuditLater({RequestId, TEXT("manage_blueprint compile_vertical_slice")}, *World, *Blueprint, Director, LocalPayload, [WeakBridge, RequestingSocket, RequestId, Report, Counts](const TSharedPtr<FJsonObject> &Proof, const FString &, const FString &) {
    UEngineWireSubsystem *Owner = WeakBridge.Get();
    if (!Owner) {
      return;
    }
    const FString Verdict = Proof ? GetJsonStringField(Proof, TEXT("verdict")) : TEXT("inconclusive");
    Report->SetStringField(TEXT("verdict"), Verdict);
    if (Proof) {
      Report->SetObjectField(TEXT("proof"), Proof);
    }
    Owner->SendAutomationResponse(RequestingSocket, RequestId, true,
                                  FString::Printf(TEXT("Vertical slice written: %d key(s), %d door(s), %d goal(s), %d treasure(s); proof %s. Press Play to run it."),
                                                  Counts[0], Counts[1], Counts[2], Counts[3], *Verdict),
                                  Report, FString());
  });
  return true;
}
} // namespace

bool HandleBlueprintVerticalSlice(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  const bool bCompile = ActionMatchesPattern(TEXT("compile_vertical_slice"));
  if (!bCompile && !ActionMatchesPattern(TEXT("audit_vertical_slice"))) {
    return false;
  }
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
    return true;
  }
  FString Target, Why, Code;
  UBlueprint *Blueprint = SliceBlueprint(Context, Target);
  if (!Blueprint) {
    return true;
  }
  const FString DirectorName = GetJsonStringField(LocalPayload, TEXT("actorName"), TEXT(""));
  if (!bCompile) {
    AActor *Director = PlacedDirector(*World, Blueprint->GeneratedClass, DirectorName);
    if (!Director && !DirectorName.IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("No %s named %s in the level"), *Blueprint->GetName(), *DirectorName), TEXT("ACTOR_NOT_FOUND"));
      return true;
    }
    const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    McpSlice::AuditLater({RequestId, TEXT("manage_blueprint audit_vertical_slice")}, *World, *Blueprint, Director, LocalPayload, [WeakBridge, RequestingSocket, RequestId](const TSharedPtr<FJsonObject> &Audit, const FString &AuditWhy, const FString &AuditCode) {
      if (UEngineWireSubsystem *Owner = WeakBridge.Get()) {
        Owner->SendAutomationResponse(RequestingSocket, RequestId, Audit.IsValid(),
                                      Audit ? FString::Printf(TEXT("Vertical slice audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : AuditWhy, Audit, Audit ? FString() : AuditCode);
      }
    });
    return true;
  }
  // A name another kind of actor answers to is refused before anything is written: the director placed under it made two.
  if (const AActor *Taken = McpActorAnsweringTo(World, DirectorName); Taken && !(Blueprint->GeneratedClass && Taken->IsA(Blueprint->GeneratedClass))) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, McpActorNameTakenMessage(DirectorName, *Taken), TEXT("ACTOR_NAME_TAKEN"));
    return true;
  }
  // With place, the keys, treasures and goals named are first put where CP-SAT lays them, solved off the game thread
  // (McpSlicePlace.h).
  if (LocalPayload->HasField(TEXT("place"))) {
    const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    const TWeakObjectPtr<UBlueprint> WeakBlueprint(Blueprint);
    McpSlice::PlaceLater({RequestId, TEXT("manage_blueprint compile_vertical_slice")}, LocalPayload, [WeakBridge, WeakBlueprint, RequestingSocket, RequestId, Target, DirectorName, LocalPayload](McpSlice::FSpec &Spec, const TSharedPtr<FJsonObject> &Placed, const FString &PlaceWhy, const FString &PlaceCode) {
      UEngineWireSubsystem *Owner = WeakBridge.Get();
      if (Owner && !Placed) {
        Owner->SendAutomationError(RequestingSocket, RequestId, PlaceWhy, PlaceCode);
      }
      return Owner && Placed && WriteSlice(*Owner, RequestId, RequestingSocket, Target, WeakBlueprint.Get(), DirectorName, LocalPayload, Spec, Placed);
    });
    return true;
  }
  McpSlice::FSpec Spec;
  if (!McpSlice::ReadSpec(*World, LocalPayload, Spec, Why, Code)) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, Why, Code);
    return true;
  }
  WriteSlice(Bridge, RequestId, RequestingSocket, Target, Blueprint, DirectorName, LocalPayload, Spec, nullptr);
  return true;
}
} // namespace McpBlueprintHandlers
