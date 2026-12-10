// Copyright (c) 2025 EngineWire Contributors
// What compile_save_system writes. On the SaveGame Blueprint: the fields (category Save), every name a rename left
// behind (category Migration), SaveSchemaVersion and SaveSchemaHistory, and MigrateSave, which refuses a save from a
// newer schema and steps an older one up: for each version after the save's, each renamed field takes the old one's
// value (through its conversion when the type changed) and the old one is cleared; then the version is stamped. A
// type changed in place needs no step: the engine converts a numeric tag as it loads. On the owner: SaveSlotName,
// SaveUserIndex, SaveGameState (create, fill, stamp, write the slot) and LoadGameState (read the slot, migrate, copy
// back), and, when asked, their calls on the owner's start and end.
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Actor.h"
#include "GameFramework/SaveGame.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpSaveSystem {
namespace {
const TCHAR *const SaveCategory = TEXT("Save");
const TCHAR *const MigrationCategory = TEXT("Migration");
const TCHAR *const SchemaCategory = TEXT("Save Schema");

TSharedPtr<FJsonObject> PinDefault(const FString &Node, const FString &Pin, const FString &Value) {
  const TSharedPtr<FJsonObject> Step = MakeShared<FJsonObject>();
  Step->SetStringField(TEXT("edit"), TEXT("set_pin_default_value"));
  Step->SetStringField(TEXT("nodeId"), TEXT("$") + Node);
  Step->SetStringField(TEXT("pinName"), Pin);
  Step->SetStringField(TEXT("propertyValue"), Value);
  return Step;
}
// A return node that answers false.
FString Refuse(McpRecipeSteps::FWriter &W) {
  const FString Id = W.Id();
  W.S.Node(Id, TEXT("FunctionResult"), FString(), FString(), {{TEXT("Success"), TEXT("false")}});
  return McpRecipeSteps::FWriter::PinOf(Id, TEXT("execute"));
}
// Target's variable Name, of Class.
FString GetOn(McpRecipeSteps::FWriter &W, const FString &Class, const FString &Name, const FString &Target) {
  using namespace McpRecipeSteps;
  const FString Id = W.Id();
  W.S.Node(Id, TEXT("VariableGet"), Name, Class);
  W.S.Link(Target, FWriter::PinOf(Id, TEXT("self")));
  return FWriter::PinOf(Id, Name);
}
// A Cast of Object to Class: the flow goes on as the cast object; a failed cast runs Failed.
FString CastTo(McpRecipeSteps::FWriter &W, const UClass &Class, const FString &Object, const FString &Failed) {
  using namespace McpRecipeSteps;
  const FString Id = W.Id();
  W.S.Node(Id, TEXT("Cast"))->SetStringField(TEXT("targetClass"), Class.GetPathName());
  W.S.Link(Object, FWriter::PinOf(Id, TEXT("Object")));
  W.Join(Id);
  W.Open = {FWriter::PinOf(Id, TEXT("then"))};
  W.S.Link(FWriter::PinOf(Id, TEXT("CastFailed")), Failed);
  // The pin a Cast node names for its result (UK2Node_DynamicCast: "As" and the class's display name).
  return FWriter::PinOf(Id, TEXT("As") + Class.GetDisplayNameText().ToString());
}
FString InputOf(const UFunction &Fn) {
  for (TFieldIterator<FProperty> It(&Fn); It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
    if (!It->HasAnyPropertyFlags(CPF_ReturnParm)) {
      return It->GetName();
    }
  }
  return FString();
}
void Finish(McpRecipeSteps::FWriter &W, const FString &Function, const FString &Success = FString()) {
  using namespace McpRecipeSteps;
  W.Join(Function + TEXT("_return"));
  if (Success.IsEmpty()) {
    W.S.Out.Add(MakeShared<FJsonValueObject>(PinDefault(Function + TEXT("_return"), TEXT("Success"), TEXT("true"))));
  } else {
    W.S.Link(Success, FWriter::PinOf(Function + TEXT("_return"), TEXT("Success")));
  }
}
TSharedPtr<FJsonValue> WithOutput(const TSharedPtr<FJsonValue> &Fn) {
  Fn->AsObject()->SetBoolField(TEXT("isPublic"), true);
  return Fn;
}
} // namespace

UBlueprint *SaveGameAsset(const FString &Path, bool bCreate, FString &OutWhy) {
  const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
  const FString ObjectPath = PackageName + TEXT(".") + FPackageName::GetShortName(PackageName);
  UObject *Any = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
  UBlueprint *Asset = Cast<UBlueprint>(Any);
  if ((Any && !Asset) || (Asset && (!Asset->ParentClass || !Asset->ParentClass->IsChildOf(USaveGame::StaticClass())))) {
    OutWhy = FString::Printf(TEXT("%s is not a SaveGame Blueprint: give saveGamePath another name"), *PackageName);
    return nullptr;
  }
  if (Asset || !bCreate) {
    OutWhy = Asset ? FString() : FString::Printf(TEXT("%s does not exist: compile_save_system makes it"), *PackageName);
    return Asset;
  }
  FString Code;
  UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
  Asset = Package ? FKismetEditorUtilities::CreateBlueprint(USaveGame::StaticClass(), Package, FName(*FPackageName::GetShortName(PackageName)), BPTYPE_Normal,
                                                            UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass())
                  : nullptr;
  if (!Asset) {
    OutWhy = OutWhy.IsEmpty() ? FString::Printf(TEXT("Could not create %s"), *PackageName) : OutWhy;
    return nullptr;
  }
  FAssetRegistryModule::AssetCreated(Asset);
  return Asset;
}

void PrepareVariables(UBlueprint &SaveGame, const TArray<FVersion> &History) {
  const FVersion &Now = History.Last();
  const TMap<FString, FString> Kept = MigrationFields(History);
  TSet<FString> Ever;
  for (const FVersion &V : History) {
    for (const TPair<FString, FString> &F : V.Fields) {
      Ever.Add(F.Key);
    }
  }
  TArray<FName> Drop;
  TArray<TPair<FName, FEdGraphPinType>> Retype;
  for (const FBPVariableDescription &Var : SaveGame.NewVariables) {
    const FString Name = Var.VarName.ToString();
    const FString *Want = Now.TypeOf(Name) ? Now.TypeOf(Name) : Kept.Find(Name);
    if (Want && TypeKey(Var.VarType) != *Want) {
      Retype.Add({Var.VarName, McpBlueprintUtils::ResolvePinType(*Want).PinType});
    } else if (!Want && Ever.Contains(Name)) {
      Drop.Add(Var.VarName);
    }
  }
  for (const TPair<FName, FEdGraphPinType> &Each : Retype) {
    FBlueprintEditorUtils::ChangeMemberVariableType(&SaveGame, Each.Key, Each.Value);
  }
  for (const FName &Name : Drop) {
    FBlueprintEditorUtils::RemoveMemberVariable(&SaveGame, Name);
  }
  // The schema recipe first removes the previous MigrateSave, then adds its variables, then writes MigrateSave again.
  // Each variable it adds compiles the SaveGame Blueprint, and with it every Blueprint that uses its class: the
  // owner's LoadGameState was compiled against a class with no MigrateSave, which logged its call's pins as gone and
  // the function as missing (and failed the reply's engine-error check) though the owner compiled cleanly at the end.
  // Every field the new version adds is made here instead, while MigrateSave is still whole; Author compiles it once
  // before the recipe, and its add_variable steps then find each field and compile nothing. A field whose name is
  // taken, or whose default does not read as its type, is left to its add_variable step, which refuses it as before.
  TArray<TPair<FString, FString>> Wanted = Now.Fields;
  for (const TPair<FString, FString> &Old : Kept) {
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

TSharedPtr<FJsonObject> SchemaRecipe(const TArray<FVersion> &History, const TArray<FSaveField> &Fields) {
  using namespace McpRecipeSteps;
  const int32 Current = History.Last().Version;
  TArray<TSharedPtr<FJsonValue>> Vars = {Variable(VersionVar, TEXT("Int"), TEXT("0"), false, SchemaCategory),
                                         Variable(HistoryVar, TEXT("String"), WriteHistory(History), false, SchemaCategory)};
  for (const FSaveField &F : Fields) {
    Vars.Add(Variable(F.Name, F.Type, F.Default, true, SaveCategory));
  }
  for (const TPair<FString, FString> &Old : MigrationFields(History)) {
    Vars.Add(Variable(Old.Key, Old.Value, OldDefault(History, Old.Key), false, MigrationCategory));
  }
  FWriter W(TEXT("mg"), TEXT("$fmg.then"));
  W.S.Link(W.If(W.Op(TEXT("LessEqual_IntInt"), W.Get(VersionVar), FString::FromInt(Current))), Refuse(W));
  for (int32 K = 2; K <= Current; ++K) {
    const FVersion &Step = History[K - 1];
    if (Step.Renames.Num() == 0) {
      continue;
    }
    const FString Skip = W.If(W.Op(TEXT("Less_IntInt"), W.Get(VersionVar), FString::FromInt(K)));
    for (const TPair<FString, FString> &R : Step.Renames) {
      const FString &From = *History[K - 2].TypeOf(R.Value);
      const FString &To = *Step.TypeOf(R.Key);
      FString Value = W.Get(R.Value);
      if (From != To) {
        const UFunction *Fn = Conversion(From, To);
        Value = W.Pure(Fn->GetName(), Fn->GetOuterUClass()->GetPathName(), {{InputOf(*Fn), Value}});
      }
      W.Set(R.Key, Value);
      FString Literal;
      if (Clearable(From, OldDefault(History, R.Value), Literal)) {
        const FString Clear = W.Id();
        W.Do(W.S.Node(Clear, TEXT("VariableSet"), R.Value), Clear, Literal.IsEmpty() ? TArray<TPair<FString, FString>>() : TArray<TPair<FString, FString>>{{R.Value, Literal}});
      }
    }
    W.Open.Add(Skip);
  }
  W.Set(VersionVar, FString::FromInt(Current));
  Finish(W, TEXT("fmg"));
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Save schema: the saved fields, the names old saves still load into, and MigrateSave."));
  Out->SetStringField(TEXT("tag"), SchemaTag);
  Out->SetArrayField(TEXT("variables"), Vars);
  Out->SetArrayField(TEXT("functions"), {WithOutput(Function(TEXT("fmg"), MigrateFn, {}, {Pin(TEXT("Success"), TEXT("Bool"))}, false, W.S))});
  return Out;
}

bool CheckOwner(const UBlueprint &Owner, TArray<FSaveField> &Fields, FString &OutWhy) {
  const UClass *Class = Owner.GeneratedClass;
  if (!Class) {
    OutWhy = FString::Printf(TEXT("%s has no compiled class"), *Owner.GetName());
    return false;
  }
  if (Class->IsChildOf(USaveGame::StaticClass())) {
    OutWhy = TEXT("ownerPath is the Blueprint whose state is saved, not a SaveGame");
    return false;
  }
  for (FSaveField &F : Fields) {
    const FProperty *P = Class->FindPropertyByName(*F.Source);
    if (!P || !P->HasAnyPropertyFlags(CPF_BlueprintVisible) || P->HasAnyPropertyFlags(CPF_BlueprintReadOnly)) {
      OutWhy = FString::Printf(TEXT("%s has no variable %s a Blueprint can read and set: give the field's source, or add the variable"), *Owner.GetName(), *F.Source);
      return false;
    }
    const FString Type = PropertyType(*P);
    if (F.Default.IsEmpty()) {
      F.Default = Export(*P, Class->GetDefaultObject());
    }
    if (F.Type.IsEmpty()) {
      F.Type = Type;
    }
    if (Type.IsEmpty() || Type != F.Type) {
      OutWhy = FString::Printf(TEXT("field %s is a %s but %s's %s is a %s"), *F.Name, *F.Type, *Owner.GetName(), *F.Source, Type.IsEmpty() ? TEXT("type a save cannot hold") : *Type);
      return false;
    }
  }
  return true;
}

TSharedPtr<FJsonObject> OwnerRecipe(const FSpec &Spec, const UClass &SaveClass, const UBlueprint &Owner, FString &OutWhy) {
  using namespace McpRecipeSteps;
  const bool bInstance = Owner.ParentClass && Owner.ParentClass->IsChildOf(UGameInstance::StaticClass());
  const bool bActor = Owner.ParentClass && Owner.ParentClass->IsChildOf(AActor::StaticClass());
  if ((Spec.bAutoLoad || Spec.bAutoSave) && !bInstance && !bActor) {
    OutWhy = FString::Printf(TEXT("autoLoad and autoSave hook an Actor's BeginPlay and EndPlay or a Game Instance's Init and Shutdown; %s is neither"), *Owner.GetName());
    return nullptr;
  }
  const FString SaveClassPath = SaveClass.GetPathName();
  TArray<FVersion> History;
  const int32 Current = ClassHistory(SaveClass, History) && History.Num() > 0 ? History.Last().Version : 1;

  FWriter Save(TEXT("sv"), TEXT("$fsv.then"));
  const FString Made = Save.Call(TEXT("CreateSaveGameObject"), StaticsLib, {{TEXT("SaveGameClass"), SaveClassPath}});
  const FString As = CastTo(Save, SaveClass, FWriter::PinOf(Made, TEXT("ReturnValue")), Refuse(Save));
  for (const FSaveField &F : Spec.Fields) {
    Save.Set(F.Name, Save.Get(F.Source), SaveClassPath, As);
  }
  Save.Set(VersionVar, FString::FromInt(Current), SaveClassPath, As);
  const FString Wrote = Save.Call(TEXT("SaveGameToSlot"), StaticsLib, {{TEXT("SaveGameObject"), As}, {TEXT("SlotName"), Save.Get(SlotVar)}, {TEXT("UserIndex"), Save.Get(UserVar)}});
  Finish(Save, TEXT("fsv"), FWriter::PinOf(Wrote, TEXT("ReturnValue")));

  FWriter Load(TEXT("ld"), TEXT("$fld.then"));
  const FString No = Refuse(Load);
  // DoesSaveGameExist is a callable (it reads the disk), not a pure node: it runs in the exec chain, before its answer is read.
  const FString Exists = Load.Call(TEXT("DoesSaveGameExist"), StaticsLib, {{TEXT("SlotName"), Load.Get(SlotVar)}, {TEXT("UserIndex"), Load.Get(UserVar)}});
  Load.S.Link(Load.If(FWriter::PinOf(Exists, TEXT("ReturnValue"))), No);
  const FString Read = Load.Call(TEXT("LoadGameFromSlot"), StaticsLib, {{TEXT("SlotName"), Load.Get(SlotVar)}, {TEXT("UserIndex"), Load.Get(UserVar)}});
  const FString Loaded = CastTo(Load, SaveClass, FWriter::PinOf(Read, TEXT("ReturnValue")), No);
  const FString Migrated = Load.Call(MigrateFn, SaveClassPath, {{TEXT("self"), Loaded}});
  Load.S.Link(Load.If(FWriter::PinOf(Migrated, TEXT("Success"))), No);
  for (const FSaveField &F : Spec.Fields) {
    Load.Set(F.Source, GetOn(Load, SaveClassPath, F.Name, Loaded));
  }
  Finish(Load, TEXT("fld"));

  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Save system: SaveGameState and LoadGameState through a slot, old saves migrated on load."));
  Out->SetStringField(TEXT("tag"), OwnerTag);
  Out->SetArrayField(TEXT("variables"), {Variable(SlotVar, TEXT("String"), Spec.SlotName, true, SaveCategory),
                                         Variable(UserVar, TEXT("Int"), FString::FromInt(Spec.UserIndex), true, SaveCategory)});
  Out->SetArrayField(TEXT("functions"), {WithOutput(Function(TEXT("fsv"), SaveFn, {}, {Pin(TEXT("Success"), TEXT("Bool"))}, false, Save.S)),
                                         WithOutput(Function(TEXT("fld"), LoadFn, {}, {Pin(TEXT("Success"), TEXT("Bool"))}, false, Load.S))});
  TArray<TSharedPtr<FJsonValue>> Hooks;
  FSteps Graph;
  const auto Hook = [&](const TCHAR *Id, const TCHAR *Event, const TCHAR *Fn) {
    const TSharedPtr<FJsonObject> H = MakeShared<FJsonObject>();
    H->SetStringField(TEXT("id"), Id);
    H->SetStringField(TEXT("event"), Event);
    Hooks.Add(MakeShared<FJsonValueObject>(H));
    const FString Call = FString(Id) + TEXT("Call");
    Graph.Call(Call, Fn, FString());
    Graph.Link(FString::Printf(TEXT("$%s.then"), Id), FWriter::PinOf(Call, TEXT("execute")));
  };
  if (Spec.bAutoLoad) {
    Hook(TEXT("svLoad"), bInstance ? TEXT("Init") : TEXT("BeginPlay"), LoadFn);
  }
  if (Spec.bAutoSave) {
    Hook(TEXT("svSave"), bInstance ? TEXT("Shutdown") : TEXT("EndPlay"), SaveFn);
  }
  if (Hooks.Num() > 0) {
    Out->SetArrayField(TEXT("hooks"), Hooks);
    Out->SetArrayField(TEXT("eventGraph"), Graph.Out);
  }
  return Out;
}
} // namespace McpSaveSystem
