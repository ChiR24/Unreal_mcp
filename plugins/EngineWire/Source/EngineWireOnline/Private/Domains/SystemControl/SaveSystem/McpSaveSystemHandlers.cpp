// Copyright (c) 2025 EngineWire Contributors
// compile_save_system and audit_save_system (system_control). Compile plans the next schema version from the fields
// asked for against the history the SaveGame Blueprint keeps, writes the schema and MigrateSave onto it, writes
// SaveGameState and LoadGameState onto the owner, writes this version's golden save, and proves the result with the
// audit.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Engine/Blueprint.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Actor.h"

namespace McpSaveSystem {
namespace {
TSharedPtr<FJsonObject> Trimmed(const TSharedPtr<FJsonObject> &Report) {
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  return Report;
}
} // namespace

bool Handle(UEngineWireSubsystem &Bridge, const FString &RequestId, const FString &SubAction, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  const bool bCompile = SubAction == TEXT("compile_save_system");
  if (!bCompile && SubAction != TEXT("audit_save_system")) {
    return false;
  }
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  FString Why, Code, Normalized;
  const FString OwnerPath = GetJsonStringField(Payload, TEXT("ownerPath"));
  UBlueprint *Owner = OwnerPath.IsEmpty() ? nullptr : LoadBlueprintAsset(OwnerPath, Normalized, Why);
  if (!OwnerPath.IsEmpty() && !Owner) {
    return Fail(Why.IsEmpty() ? FString::Printf(TEXT("ownerPath %s is not a Blueprint"), *OwnerPath) : Why, TEXT("BLUEPRINT_NOT_FOUND"));
  }
  if (!bCompile) {
    UBlueprint *SaveGame = SaveGameAsset(GetJsonStringField(Payload, TEXT("saveGamePath")), false, Why);
    if (!SaveGame) {
      return Fail(Why, TEXT("NOT_FOUND"));
    }
    const TSharedPtr<FJsonObject> Audit = McpSaveSystem::Audit(*SaveGame, Owner, ReadFixtureDir(*SaveGame), Why, Code);
    if (Audit) {
      McpHandlerUtils::MarkNoAssetsChanged(Audit);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, Audit.IsValid(), Audit ? FString::Printf(TEXT("Save system audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why,
                                  Audit, Audit ? FString() : Code);
    return true;
  }

  FSpec Spec;
  if (!ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  if (Owner && !CheckOwner(*Owner, Spec.Fields, Why)) {
    return Fail(Why, TEXT("OWNER_MISMATCH"));
  }
  const bool bHookable = Owner && Owner->ParentClass && (Owner->ParentClass->IsChildOf(AActor::StaticClass()) || Owner->ParentClass->IsChildOf(UGameInstance::StaticClass()));
  if ((Spec.bAutoLoad || Spec.bAutoSave) && !bHookable) {
    return Fail(TEXT("autoLoad and autoSave hook an Actor's BeginPlay and EndPlay or a Game Instance's Init and Shutdown: the owner is neither"), TEXT("INVALID_ARGUMENT"));
  }
  // The schema is planned before a missing SaveGame Blueprint is made: a plan refused (SCHEMA_CONFLICT) left a new,
  // empty one behind.
  FString NotFound;
  UBlueprint *Existing = SaveGameAsset(Spec.SaveGamePath, false, NotFound);
  if (Existing && Existing == Owner) {
    return Fail(TEXT("ownerPath is the Blueprint whose state is saved, not the SaveGame"), TEXT("INVALID_ARGUMENT"));
  }
  // Another Blueprint on the owner's slot: with another SaveGame class the two write over each other's saves and each
  // one's load of the other's fails its cast, so nothing is written; with this SaveGame the last to save wins (a warning).
  const UClass *Ours = Existing ? Existing->GeneratedClass.Get() : nullptr;
  TArray<FString> Others, Sharing;
  for (const FSlotUse &Use : Owner ? SlotUses(Spec.SlotName, Spec.UserIndex, Owner) : TArray<FSlotUse>()) {
    (Use.SaveClass && Use.SaveClass != Ours ? Others : Sharing).Add(DescribeUse(Use));
  }
  if (Others.Num() > 0) {
    return Fail(FString::Printf(TEXT("Slot %s (user %d) is another save system's: %s. Two SaveGame classes in one slot write over each other's saves, and each one's load ")
                                TEXT("of the other's fails its cast. Nothing was written: give slotName a slot of its own, or compile the save system that slot has."),
                                *Spec.SlotName, Spec.UserIndex, *FString::Join(Others, TEXT("; "))),
                TEXT("SLOT_IN_USE"));
  }
  TArray<FVersion> History, Planned;
  const bool bHasSchema = Existing && Existing->GeneratedClass && Existing->GeneratedClass->FindPropertyByName(HistoryVar);
  if (bHasSchema && !ClassHistory(*Existing->GeneratedClass.Get(), History)) {
    return Fail(FString::Printf(TEXT("%s's %s does not read as a schema history: it was edited by hand"), *Existing->GetName(), HistoryVar), TEXT("SCHEMA_UNREADABLE"));
  }
  TArray<FString> Notes;
  if (!Plan(History, Spec.Fields, Planned, Why, Notes)) {
    return Fail(Why, TEXT("SCHEMA_CONFLICT"));
  }
  UBlueprint *SaveGame = Existing ? Existing : SaveGameAsset(Spec.SaveGamePath, true, Why);
  if (!SaveGame) {
    return Fail(Why, TEXT("NOT_A_SAVEGAME"));
  }

  const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(SaveGame);
  PrepareVariables(*SaveGame, Planned);
  McpBlueprintBehaviour::FAuthorResult Schema = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, SaveGame->GetPathName(), SchemaRecipe(Planned, Spec.Fields), &Before);
  if (!Schema.bApplied) {
    Bridge.SendAutomationResponse(Socket, RequestId, false, Schema.Message, Schema.Report, Schema.ErrorCode);
    return true;
  }
  UClass *SaveClass = SaveGame->GeneratedClass;
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Report->SetObjectField(TEXT("schema"), Trimmed(Schema.Report));
  if (Owner) {
    const TSharedPtr<FJsonObject> Recipe = OwnerRecipe(Spec, *SaveClass, *Owner, Why);
    McpBlueprintBehaviour::FAuthorResult Written =
        Recipe ? McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Owner->GetPathName(), Recipe) : McpBlueprintBehaviour::FAuthorResult{false, Why, TEXT("INVALID_ARGUMENT"), MakeShared<FJsonObject>()};
    if (!Written.bApplied) {
      Written.Report->SetObjectField(TEXT("schema"), Report->GetObjectField(TEXT("schema")));
      Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The schema was written, but the owner was not: %s"), *Written.Message), Written.Report, Written.ErrorCode);
      return true;
    }
    Report->SetObjectField(TEXT("ownerReport"), Trimmed(Written.Report));
  }
  const FString Dir = FixtureDir(*SaveGame);
  FString MoveWhy;
  const TArray<FString> Moved = AdoptOldFixtures(*SaveGame, MoveWhy);
  if (!WriteFixture(*SaveClass, Dir, Planned.Last(), Why)) {
    return Fail(FString::Printf(TEXT("The save system was written, but %s"), *Why), TEXT("GOLDEN_SAVE_FAILED"));
  }
  const TSharedPtr<FJsonObject> Proof = McpSaveSystem::Audit(*SaveGame, Owner, Dir, Why, Code);
  if (!Proof) {
    return Fail(FString::Printf(TEXT("The save system was written, but the proof could not run: %s"), *Why), Code);
  }
  TArray<TSharedPtr<FJsonValue>> Changes;
  for (const FString &Note : Notes) {
    Changes.Add(MakeShared<FJsonValueString>(Note));
  }
  const int32 Version = Planned.Last().Version;
  const FString Verdict = GetJsonStringField(Proof, TEXT("verdict"));
  Report->SetStringField(TEXT("saveGamePath"), SaveGame->GetPathName());
  Report->SetNumberField(TEXT("version"), Version);
  Report->SetBoolField(TEXT("versionChanged"), Planned.Num() != History.Num());
  Report->SetArrayField(TEXT("changes"), Changes);
  Report->SetField(TEXT("fields"), Proof->TryGetField(TEXT("fields")));
  Report->SetField(TEXT("migrationFields"), Proof->TryGetField(TEXT("migrationFields")));
  Report->SetStringField(TEXT("goldenSave"), Dir / FString::Printf(TEXT("v%d.sav"), Version));
  Report->SetStringField(TEXT("slotName"), Spec.SlotName);
  if (Owner) {
    Report->SetStringField(TEXT("ownerPath"), Owner->GetPathName());
  }
  Report->SetStringField(TEXT("verdict"), Verdict);
  Report->SetObjectField(TEXT("proof"), Proof);
  if (Moved.Num() > 0 || !MoveWhy.IsEmpty()) {
    McpHandlerUtils::AppendWarning(Report, MoveWhy.IsEmpty() ? FString::Printf(TEXT("The golden saves %s moved to %s, a folder of this SaveGame's own: keep it under source control."),
                                                                             *FString::Join(Moved, TEXT(", ")), *Dir)
                                                             : FString::Printf(TEXT("The earlier golden saves stay where they were: %s."), *MoveWhy));
  }
  if (Sharing.Num() > 0) {
    McpHandlerUtils::AppendWarning(Report, FString::Printf(TEXT("Slot %s (user %d) is also used by %s: each save writes every field, so the last to save wins."),
                                                           *Spec.SlotName, Spec.UserIndex, *FString::Join(Sharing, TEXT("; "))));
  }
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("system_control.compile_save_system"), World && Owner && Owner->GeneratedClass ? PlayFacts(*World, *Owner->GeneratedClass.Get(), Spec) : TArray<FString>(), 2.0);
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("Save schema %s at version %d (%d fields%s)%s; proof %s."), *SaveGame->GetName(), Version, Spec.Fields.Num(),
                                                Planned.Num() != History.Num() && History.Num() > 0 ? *FString::Printf(TEXT(", migrating from %d"), History.Num()) : TEXT(""),
                                                Owner ? *FString::Printf(TEXT(", saved and loaded by %s through slot %s"), *Owner->GetName(), *Spec.SlotName) : TEXT(""), *Verdict),
                                Report);
  return true;
}
} // namespace McpSaveSystem
