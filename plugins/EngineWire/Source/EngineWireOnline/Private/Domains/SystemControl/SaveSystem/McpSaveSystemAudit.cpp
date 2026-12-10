// Copyright (c) 2025 EngineWire Contributors
// audit_save_system: a SaveGame Blueprint's schema as it stands. Rules: schema (the history reads, every field and
// every name old saves load into is on the class with its type, MigrateSave is there); portable (no field holds a
// hard object reference, which no later session can resolve); roundtrip (every field, set, survives a save to bytes
// and back); migration (every golden save of an earlier version, loaded into the class as it is now and migrated by
// its own MigrateSave, holds what the history says, at the current version, with the old names cleared; the current
// version's golden save reads back as written); guarded (a save from a newer schema is refused, not misread); owner
// (its SaveGameState writes every field and LoadGameState reads every field back); slot (no other Blueprint saves another
// SaveGame class through the owner's slot); slots (every save on disk of this class migrates, in memory: nothing is
// written).
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "GameFramework/SaveGame.h"
#include "HAL/FileManager.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

namespace McpSaveSystem {
namespace {
TSharedPtr<FJsonValue> Str(const FString &S) { return MakeShared<FJsonValueString>(S); }

const UClass *OwnerClassOf(const UBlueprint *Owner) { return Owner ? Owner->GeneratedClass.Get() : nullptr; }

// The names Owner's function Fn reads (bSet false) or writes on SaveClass.
TSet<FString> Touched(const UBlueprint &Owner, const TCHAR *Fn, const UClass &SaveClass, bool bSet) {
  TSet<FString> Out;
  for (const UEdGraph *Graph : Owner.FunctionGraphs) {
    for (const UEdGraphNode *Node : Graph && Graph->GetFName() == Fn ? Graph->Nodes : TArray<UEdGraphNode *>()) {
      const UK2Node_Variable *Var = bSet ? static_cast<const UK2Node_Variable *>(Cast<UK2Node_VariableSet>(Node)) : Cast<UK2Node_VariableGet>(Node);
      const UClass *Parent = Var ? Var->VariableReference.GetMemberParentClass(Var->GetBlueprintClassFromNode()) : nullptr;
      if (Parent && SaveClass.IsChildOf(Parent)) {
        Out.Add(Var->GetVarNameString());
      }
    }
  }
  return Out;
}

// Whether Text, read as Property's value, is the value Save holds.
bool Holds(const FProperty &Property, const USaveGame &Save, const FString &Text) {
  void *Value = FMemory::Malloc(FMath::Max(Property.GetSize(), 1), Property.GetMinAlignment());
  Property.InitializeValue(Value);
  const bool bRead = MCP_PROPERTY_IMPORT_TEXT(&Property, *Text, Value, nullptr, PPF_None) != nullptr;
  const bool bSame = bRead && Property.Identical(Property.ContainerPtrToValuePtr<void>(&Save), Value, PPF_None);
  Property.DestroyValue(Value);
  FMemory::Free(Value);
  return bSame;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UBlueprint &SaveGame, UBlueprint *Owner, const FString &Dir, FString &OutWhy, FString &OutCode) {
  UClass *Class = SaveGame.GeneratedClass;
  TArray<FVersion> History;
  if (!Class || !ClassHistory(*Class, History)) {
    OutWhy = FString::Printf(TEXT("%s has no save schema: compile_save_system writes it"), *SaveGame.GetName());
    OutCode = TEXT("NOT_COMPILED");
    return nullptr;
  }
  const FVersion &Now = History.Last();
  const UObject *Defaults = Class->GetDefaultObject();
  const FIntProperty *Stamp = CastField<FIntProperty>(Class->FindPropertyByName(VersionVar));
  const TMap<FString, FString> Kept = MigrationFields(History);
  FMcpRuleJudge Judge;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();

  Judge(TEXT("schema"), Stamp != nullptr, FString::Printf(TEXT("%s has no Int %s"), *SaveGame.GetName(), VersionVar));
  Judge(TEXT("schema"), Class->FindFunctionByName(MigrateFn) != nullptr && McpBlueprintBehaviour::FindOwned(&SaveGame, SchemaTag).Num() > 0,
        FString::Printf(TEXT("%s's %s is missing"), *SaveGame.GetName(), MigrateFn));
  TArray<TSharedPtr<FJsonValue>> Fields;
  for (const TPair<FString, FString> &F : Now.Fields) {
    const FProperty *P = Class->FindPropertyByName(*F.Key);
    Judge(TEXT("schema"), P && PropertyType(*P) == F.Value && !P->HasAnyPropertyFlags(CPF_Transient),
          FString::Printf(TEXT("field %s is %s on the class, %s in the schema"), *F.Key, P ? *PropertyType(*P) : TEXT("missing"), *F.Value));
    Judge(TEXT("portable"), !P || Portable(*P),
          FString::Printf(TEXT("%s (%s) holds a hard object reference: a save stores its path, and a spawned actor's path is gone next session. Save a soft reference, "
                               "a name or an id"),
                          *F.Key, *F.Value));
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("name"), F.Key);
    Row->SetStringField(TEXT("type"), F.Value);
    if (const FString *From = Now.Renames.Find(F.Key)) {
      Row->SetStringField(TEXT("renamedFrom"), *From);
    }
    Fields.Add(MakeShared<FJsonValueObject>(Row));
  }
  for (const TPair<FString, FString> &Old : Kept) {
    const FProperty *P = Class->FindPropertyByName(*Old.Key);
    Judge(TEXT("schema"), P && PropertyType(*P) == Old.Value,
          FString::Printf(TEXT("%s, which saves before its rename carry, is %s on the class: they would lose it"), *Old.Key, P ? *PropertyType(*P) : TEXT("missing")));
  }

  // Round trip: every field set, saved to bytes, loaded back.
  USaveGame *Sampled = NewObject<USaveGame>(GetTransientPackage(), Class);
  Sample(*Sampled, Now.Fields, 977);
  TArray<uint8> Bytes;
  USaveGame *Back = UGameplayStatics::SaveGameToMemory(Sampled, Bytes) ? UGameplayStatics::LoadGameFromMemory(Bytes) : nullptr;
  Judge(TEXT("roundtrip"), Back && Back->IsA(Class), TEXT("the save does not read back as its own class"));
  for (const TPair<FString, FString> &F : Back && Back->IsA(Class) ? Now.Fields : TArray<TPair<FString, FString>>()) {
    const FProperty *P = Class->FindPropertyByName(*F.Key);
    Judge(TEXT("roundtrip"), P && P->Identical_InContainer(Sampled, Back),
          FString::Printf(TEXT("%s was saved as %s and read back as %s"), *F.Key, P ? *Export(*P, Sampled) : TEXT("?"), P ? *Export(*P, Back) : TEXT("?")));
  }

  // Golden saves of every version.
  TArray<TSharedPtr<FJsonValue>> Golden, Missing;
  for (const FVersion &V : History) {
    TArray<uint8> Fixture;
    TMap<FString, FString> Values;
    if (!ReadFixture(Dir, V.Version, Fixture, Values)) {
      Missing.Add(MakeShared<FJsonValueNumber>(V.Version));
      continue;
    }
    USaveGame *Old = UGameplayStatics::LoadGameFromMemory(Fixture);
    bool bRefused = false;
    const bool bRan = Old && Old->IsA(Class) && RunMigrate(*Old, bRefused);
    Judge(TEXT("migration"), bRan && !bRefused, FString::Printf(TEXT("the golden save of version %d %s"), V.Version, !Old ? TEXT("does not load") : !bRan ? TEXT("cannot be migrated") : TEXT("is refused by MigrateSave")));
    int32 Wrong = 0;
    for (const TPair<FString, FString> &F : bRan && !bRefused ? Now.Fields : TArray<TPair<FString, FString>>()) {
      const FProperty *P = Class->FindPropertyByName(*F.Key);
      FString Want;
      bool bDefault = false;
      const bool bKnown = P && Expected(History, V.Version, Values, F.Key, *Class, Want, bDefault);
      const bool bHolds = bKnown && (bDefault ? P->Identical_InContainer(Old, Defaults) : Holds(*P, *Old, Want));
      Wrong += bHolds ? 0 : 1;
      Judge(TEXT("migration"), bHolds,
            FString::Printf(TEXT("from version %d, %s holds %s but should hold %s"), V.Version, *F.Key, P ? *Export(*P, Old) : TEXT("nothing"),
                            !bKnown ? TEXT("a value no conversion reaches") : bDefault ? TEXT("its default (it is newer than that save)") : *Want));
    }
    for (const TPair<FString, FString> &K : bRan && !bRefused ? Kept : TMap<FString, FString>()) {
      const FProperty *P = Class->FindPropertyByName(*K.Key);
      FString Literal;
      Judge(TEXT("migration"), !P || !Clearable(K.Value, OldDefault(History, K.Key), Literal) || P->Identical_InContainer(Old, Defaults), FString::Printf(TEXT("from version %d, the old name %s still holds a value after migrating"), V.Version, *K.Key));
    }
    Judge(TEXT("migration"), !bRan || bRefused || (Stamp && Stamp->GetPropertyValue_InContainer(Old) == Now.Version),
          FString::Printf(TEXT("from version %d, the migrated save is not stamped %d"), V.Version, Now.Version));
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("version"), V.Version);
    Row->SetNumberField(TEXT("fields"), Values.Num());
    Row->SetBoolField(TEXT("migrated"), bRan && !bRefused);
    Row->SetNumberField(TEXT("mismatches"), Wrong);
    Golden.Add(MakeShared<FJsonValueObject>(Row));
  }

  // A save a newer build wrote.
  USaveGame *Newer = NewObject<USaveGame>(GetTransientPackage(), Class);
  if (Stamp) {
    Stamp->SetPropertyValue_InContainer(Newer, Now.Version + 1);
  }
  bool bNewerRefused = false;
  Judge(TEXT("guarded"), Stamp && RunMigrate(*Newer, bNewerRefused) && bNewerRefused,
        FString::Printf(TEXT("a save stamped %d (a newer build's) is not refused: it would be read as version %d"), Now.Version + 1, Now.Version));

  // The owner's functions write and read every field.
  if (Owner) {
    const UClass *OwnerClass = Owner->GeneratedClass;
    Judge(TEXT("owner"), OwnerClass && OwnerClass->FindFunctionByName(SaveFn) && OwnerClass->FindFunctionByName(LoadFn) && McpBlueprintBehaviour::FindOwned(Owner, OwnerTag).Num() > 0,
          FString::Printf(TEXT("%s has no %s and %s: compile_save_system with ownerPath writes them"), *Owner->GetName(), SaveFn, LoadFn));
    const TSet<FString> Written = Touched(*Owner, SaveFn, *Class, true), Read = Touched(*Owner, LoadFn, *Class, false);
    for (const TPair<FString, FString> &F : Now.Fields) {
      Judge(TEXT("owner"), Written.Contains(F.Key) && Read.Contains(F.Key),
            FString::Printf(TEXT("%s's %s %s field %s: recompile with it in fields"), *Owner->GetName(), Written.Contains(F.Key) ? LoadFn : SaveFn,
                            Written.Contains(F.Key) ? TEXT("never reads back") : TEXT("never writes"), *F.Key));
    }
    Out->SetStringField(TEXT("owner"), Owner->GetPathName());
  }

  // No other Blueprint saves another SaveGame class through the owner's slot (each would write over the other's saves).
  const FStrProperty *SlotProp = OwnerClassOf(Owner) ? CastField<FStrProperty>(OwnerClassOf(Owner)->FindPropertyByName(SlotVar)) : nullptr;
  const FIntProperty *UserProp = SlotProp ? CastField<FIntProperty>(OwnerClassOf(Owner)->FindPropertyByName(UserVar)) : nullptr;
  if (SlotProp && UserProp) {
    const UObject *OwnerDefaults = OwnerClassOf(Owner)->GetDefaultObject();
    const FString Slot = SlotProp->GetPropertyValue_InContainer(OwnerDefaults);
    const int32 User = UserProp->GetPropertyValue_InContainer(OwnerDefaults);
    TArray<TSharedPtr<FJsonValue>> Users;
    for (const FSlotUse &Use : SlotUses(Slot, User, Owner)) {
      Users.Add(Str(DescribeUse(Use)));
      Judge(TEXT("slot"), !Use.SaveClass || Use.SaveClass == Class,
            FString::Printf(TEXT("%s: another SaveGame class in slot %s (user %d) writes over this one's saves"), *DescribeUse(Use), *Slot, User));
    }
    if (Users.Num() == 0) {
      Judge(TEXT("slot"), true, FString()); // checked: the slot is the owner's alone
    }
    Out->SetArrayField(TEXT("slotUsers"), Users);
  }

  // Saves on disk of this class, migrated in memory.
  TArray<FString> Files;
  IFileManager::Get().FindFiles(Files, *(FPaths::ProjectSavedDir() / TEXT("SaveGames") / TEXT("*.sav")), true, false);
  TArray<TSharedPtr<FJsonValue>> Slots;
  for (const FString &File : Files) {
    const FString Slot = FPaths::GetBaseFilename(File);
    USaveGame *Loaded = UGameplayStatics::LoadGameFromSlot(Slot, 0);
    if (!Loaded || !Loaded->IsA(Class)) {
      continue;
    }
    const int32 Was = Stamp ? Stamp->GetPropertyValue_InContainer(Loaded) : 0;
    bool bRefused = false;
    const bool bRan = RunMigrate(*Loaded, bRefused);
    Judge(TEXT("slots"), bRan && !bRefused, FString::Printf(TEXT("slot %s (version %d) %s"), *Slot, Was, bRan ? TEXT("is from a newer schema") : TEXT("cannot be migrated")));
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("slot"), Slot);
    Row->SetNumberField(TEXT("version"), FMath::Max(Was, 1));
    Row->SetBoolField(TEXT("migrates"), bRan && !bRefused);
    Slots.Add(MakeShared<FJsonValueObject>(Row));
  }

  TArray<TSharedPtr<FJsonValue>> Versions;
  for (const FVersion &V : History) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("version"), V.Version);
    Row->SetNumberField(TEXT("fields"), V.Fields.Num());
    TArray<TSharedPtr<FJsonValue>> Renames;
    for (const TPair<FString, FString> &R : V.Renames) {
      Renames.Add(Str(R.Value + TEXT(" -> ") + R.Key));
    }
    Row->SetArrayField(TEXT("renames"), Renames);
    Versions.Add(MakeShared<FJsonValueObject>(Row));
  }
  const bool bFailed = Judge.Failed() > 0;
  Out->SetStringField(TEXT("verdict"), bFailed ? TEXT("fail") : Missing.Num() > 0 ? TEXT("unproven") : TEXT("pass"));
  Out->SetStringField(TEXT("saveGamePath"), SaveGame.GetPathName());
  Out->SetNumberField(TEXT("version"), Now.Version);
  Out->SetArrayField(TEXT("fields"), Fields);
  TArray<TSharedPtr<FJsonValue>> KeptNames;
  for (const TPair<FString, FString> &K : Kept) {
    KeptNames.Add(Str(K.Key));
  }
  Out->SetArrayField(TEXT("migrationFields"), KeptNames);
  Out->SetArrayField(TEXT("history"), Versions);
  Out->SetArrayField(TEXT("goldenSaves"), Golden);
  Out->SetArrayField(TEXT("missingGoldenSaves"), Missing);
  Out->SetStringField(TEXT("goldenSaveDir"), Dir);
  Out->SetArrayField(TEXT("slots"), Slots);
  Judge.WriteInto(Out, {TEXT("schema"), TEXT("portable"), TEXT("roundtrip"), TEXT("migration"), TEXT("guarded"), TEXT("owner"), TEXT("slot"), TEXT("slots")});
  return Out;
}
} // namespace McpSaveSystem
