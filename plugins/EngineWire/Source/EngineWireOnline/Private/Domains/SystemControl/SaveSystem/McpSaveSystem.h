// Copyright (c) 2025 EngineWire Contributors
// SaveGame persistence with schema migration (system_control compile_save_system, audit_save_system). A SaveGame
// Blueprint holds the saved fields and its schema's history: every version's fields and types, and the renames that
// led from one to the next. A save is stamped with the version that wrote it; MigrateSave, written into the SaveGame
// Blueprint as plain nodes, steps an older save up one version at a time (a renamed field is copied into its new name,
// converted when its type changed, and cleared), so a shipped game reads every save an earlier build wrote. A field
// renamed away stays on the class, under Migration, because an old save can only load into a property of its name.
// The owner Blueprint (a Game Instance, a player, any Blueprint holding the state) gets SaveGameState and
// LoadGameState: the fields copied to and from its own variables, through a slot, migrated on load.
//
// Each compile also writes a golden save of the version it made (Tests/SaveFixtures/<the SaveGame's package
// path>/v<N>.sav, every field set to a known value, with that value's text beside it), written by the class as it is
// then. The audit loads every golden save of every earlier version into the class as it is now, runs the compiled
// MigrateSave on it, and checks each field against the value the schema's history says it must hold: real old saves,
// read the way the game reads them, not a model of them.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FProperty;
class UBlueprint;
class UClass;
class UFunction;
class USaveGame;
class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
struct FEdGraphPinType;
class UWorld;

namespace McpSaveSystem {
inline const TCHAR *const VersionVar = TEXT("SaveSchemaVersion");
inline const TCHAR *const HistoryVar = TEXT("SaveSchemaHistory");
inline const TCHAR *const MigrateFn = TEXT("MigrateSave");
inline const TCHAR *const SaveFn = TEXT("SaveGameState");
inline const TCHAR *const LoadFn = TEXT("LoadGameState");
inline const TCHAR *const SlotVar = TEXT("SaveSlotName");
inline const TCHAR *const UserVar = TEXT("SaveUserIndex");
inline const TCHAR *const SchemaTag = TEXT("SaveSchema");
inline const TCHAR *const OwnerTag = TEXT("SaveSystem");

struct FSaveField {
  FString Name;
  FString Type;        // canonical, the add_variable grammar (TypeKey)
  FString Source;      // the owner's variable; empty: the field's name
  FString RenamedFrom; // the previous version's field it continues
  FString Default;     // the field's default, as text
};

struct FVersion {
  int32 Version = 1;
  TArray<TPair<FString, FString>> Fields; // name, type
  TMap<FString, FString> Renames;         // new name -> the previous version's name
  TMap<FString, FString> Defaults;        // name -> default text: a save leaves out a value equal to its default
  const FString *TypeOf(const FString &Name) const;
};

struct FSpec {
  FString SaveGamePath, OwnerPath, SlotName = TEXT("Save");
  int32 UserIndex = 0;
  bool bAutoLoad = false, bAutoSave = false;
  TArray<FSaveField> Fields; // types may be empty until the owner fills them
};

// Payload -> Spec; types resolved and made canonical, sources defaulted. False with OutWhy.
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// The add_variable grammar for a pin type; empty when a save cannot hold it (a delegate, a wildcard).
FString TypeKey(const FEdGraphPinType &Type);
// A type string -> its canonical TypeKey; empty with OutWhy when it does not resolve.
FString Canonical(const FString &Spelling, FString &OutWhy);
FString PropertyType(const FProperty &Property);

// The history kept on the SaveGame Blueprint, as JSON text.
FString WriteHistory(const TArray<FVersion> &History);
bool ReadHistory(const FString &Text, TArray<FVersion> &Out);
// The history a compiled SaveGame class carries (its SaveSchemaHistory default); false when it has none.
bool ClassHistory(const UClass &Class, TArray<FVersion> &Out);

// The schema Spec asks for against History: the same version when nothing changed, else the next one with its
// renames. Refuses a rename from a field the previous version lacks or still has, a name an earlier version used
// for something else, a type change no conversion covers, and a kept field's new default (a save leaves out a value
// equal to the default, so every old save that held the old default would read the new one). OutNote names what changed.
bool Plan(const TArray<FVersion> &History, const TArray<FSaveField> &Fields, TArray<FVersion> &OutHistory, FString &OutWhy, TArray<FString> &OutNotes);

// Changing From into To: in place (the engine converts a numeric tag on load), through a conversion function (a
// renamed field), or not at all.
bool IsNumeric(const FString &Type);
UFunction *Conversion(const FString &From, const FString &To);
bool Convertible(const FString &From, const FString &To, bool bInPlace);

// Every name any version used that the class must still carry for old saves: name -> its last type.
TMap<FString, FString> MigrationFields(const TArray<FVersion> &History);
// Name's default in the last version that had it.
FString OldDefault(const TArray<FVersion> &History, const FString &Name);
// Whether migration clears an old name back to its default, and the literal it sets (empty: the type's zero): a
// scalar takes its default as a pin literal; another type only when its default is the zero value.
bool Clearable(const FString &Type, const FString &Default, FString &OutLiteral);

// The SaveGame Blueprint at Path, made from USaveGame when missing. Null with OutWhy when Path holds something else.
UBlueprint *SaveGameAsset(const FString &Path, bool bCreate, FString &OutWhy);
// Before the recipe: variables whose type the new schema changes in place are retyped, dropped fields removed, and
// the fields the new version adds made, so no step of the recipe compiles the class while MigrateSave is rebuilt.
void PrepareVariables(UBlueprint &SaveGame, const TArray<FVersion> &History);
// The fields the newest version adds, made on SaveGame before its recipe runs (a field the recipe would refuse is left to it).
void AddNewFields(UBlueprint &SaveGame, const TArray<FVersion> &History);
TSharedPtr<FJsonObject> SchemaRecipe(const TArray<FVersion> &History, const TArray<FSaveField> &Fields);
TSharedPtr<FJsonObject> OwnerRecipe(const FSpec &Spec, const UClass &SaveClass, const UBlueprint &Owner, FString &OutWhy);
// The owner's variable for each field: present, and of the field's type. Fills a field's empty type from it.
bool CheckOwner(const UBlueprint &Owner, TArray<FSaveField> &Fields, FString &OutWhy);

// Every field of Save set to a value of its type that differs from its default, by Seed.
void Sample(USaveGame &Save, const TArray<TPair<FString, FString>> &Fields, int32 Seed);
bool SampleProperty(const FProperty &Property, void *Value, int32 Seed);
FString Export(const FProperty &Property, const void *Container);
// Hard object references (an actor, a component) do not survive a session.
bool Portable(const FProperty &Property);

// Tests/SaveFixtures/<the SaveGame's package path>, where a compile writes its golden saves (McpSaveSystemFixtureDir.cpp).
FString FixtureDir(const UBlueprint &SaveGame);
// Where the audit reads them: FixtureDir, or, while that has none, the folder earlier compiles named for the SaveGame
// alone, when every save in it is this class's.
FString ReadFixtureDir(const UBlueprint &SaveGame);
// A compile moves this class's golden saves from that older folder into an empty FixtureDir: the files moved. OutWhy
// says what could not be moved.
TArray<FString> AdoptOldFixtures(const UBlueprint &SaveGame, FString &OutWhy);

// A Blueprint that saves to or loads from a slot (McpSaveSystemSlots.cpp).
struct FSlotUse {
  UBlueprint *Blueprint = nullptr;
  UClass *SaveClass = nullptr; // the SaveGame class it writes, or casts a load to; null when its graph does not say
  bool bSaves = false;
  bool bLoads = false;
};
// Every Blueprint other than Except that saves to or loads from Slot under UserIndex, one row per SaveGame class: the
// Blueprints that reference a SaveGame Blueprint, read for their SaveGameToSlot and LoadGameFromSlot calls.
TArray<FSlotUse> SlotUses(const FString &Slot, int32 UserIndex, const UBlueprint *Except);
// "<Blueprint> saves and loads it with <SaveGame class>".
FString DescribeUse(const FSlotUse &Use);
// Writes v<N>.sav and v<N>.json (each field's text) for History's last version. False with OutWhy.
bool WriteFixture(UClass &SaveClass, const FString &Dir, const FVersion &Version, FString &OutWhy);
// A golden save's bytes and its values' text.
bool ReadFixture(const FString &Dir, int32 Version, TArray<uint8> &OutBytes, TMap<FString, FString> &OutValues);
// Runs the compiled MigrateSave on Save; false when it refused (a save from a newer schema) or is missing.
bool RunMigrate(USaveGame &Save, bool &OutRefused);
// A field's value text after migrating from Fixture's version (value texts by name), walking History: empty Out with
// true when the field did not exist then (its default is expected). False when a conversion is missing.
bool Expected(const TArray<FVersion> &History, int32 From, const TMap<FString, FString> &Fixture, const FString &Field, const UClass &Class, FString &Out, bool &bDefault);

TSharedPtr<FJsonObject> Audit(UBlueprint &SaveGame, UBlueprint *Owner, const FString &Dir, FString &OutWhy, FString &OutCode);
// The Play test facts (keepPlayTest): the one owner in the open level holds the values it was placed with.
TArray<FString> PlayFacts(UWorld &World, const UClass &Owner, const FSpec &Spec);

bool Handle(UEngineWireSubsystem &Bridge, const FString &RequestId, const FString &SubAction, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpSaveSystem
