// Copyright (c) 2025 EngineWire Contributors
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"

namespace McpSaveSystem {
// The schema recipe first removes the previous MigrateSave, then adds its variables, then writes MigrateSave again.
// Each variable it adds compiles the SaveGame Blueprint, and with it every Blueprint that uses its class: the
// owner's LoadGameState was compiled against a class with no MigrateSave, which logged its call's pins as gone and
// the function as missing (and failed the reply's engine-error check) though the owner compiled cleanly at the end.
// Every field the new version adds is made here instead, while MigrateSave is still whole; Author compiles it once
// before the recipe, and its add_variable steps then find each field and compile nothing. A field whose name is
// taken, or whose default does not read as its type, is left to its add_variable step, which refuses it as before.
void AddNewFields(UBlueprint &SaveGame, const TArray<FVersion> &History) {
  const FVersion &Now = History.Last();
  TArray<TPair<FString, FString>> Wanted = Now.Fields;
  for (const TPair<FString, FString> &Old : MigrationFields(History)) {
    Wanted.Add(Old);
  }
  FKismetNameValidator Names(&SaveGame);
  for (const TPair<FString, FString> &Field : Wanted) {
    const FName Name(*Field.Key);
    if (FBlueprintEditorUtils::FindNewVariableIndex(&SaveGame, Name) != INDEX_NONE || Names.IsValid(Name) != EValidatorResult::Ok) {
      continue;
    }
    const FString *NowDefault = Now.Defaults.Find(Field.Key);
    const FString Default = Now.TypeOf(Field.Key) ? (NowDefault ? *NowDefault : FString()) : OldDefault(History, Field.Key);
    if (!FBlueprintEditorUtils::AddMemberVariable(&SaveGame, Name, McpBlueprintUtils::ResolvePinType(Field.Value).PinType, Default)) {
      continue;
    }
    // AddMemberVariable regenerated the skeleton class, which holds the new property to read the default into.
    const FProperty *Property = SaveGame.SkeletonGeneratedClass ? SaveGame.SkeletonGeneratedClass->FindPropertyByName(Name) : nullptr;
    bool bReads = Property && Default.IsEmpty();
    if (Property && !Default.IsEmpty()) {
      void *Value = FMemory::Malloc(Property->GetSize(), Property->GetMinAlignment());
      Property->InitializeValue(Value);
      bReads = FBlueprintEditorUtils::PropertyValueFromString_Direct(Property, Default, static_cast<uint8 *>(Value));
      Property->DestroyValue(Value);
      FMemory::Free(Value);
    }
    if (!bReads) {
      FBlueprintEditorUtils::RemoveMemberVariable(&SaveGame, Name);
    }
  }
}
} // namespace McpSaveSystem
