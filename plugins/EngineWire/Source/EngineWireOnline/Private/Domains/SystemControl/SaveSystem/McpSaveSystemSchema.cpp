// Copyright (c) 2025 EngineWire Contributors
// The save schema: the spec read from the call, the history kept on the SaveGame Blueprint, and the plan that turns
// the fields asked for into the next version (or keeps the current one).
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"

#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpSaveSystem {
namespace {
bool IsIdentifier(const FString &Name) {
  if (Name.IsEmpty() || FChar::IsDigit(Name[0])) {
    return false;
  }
  for (const TCHAR C : Name) {
    if (!FChar::IsAlnum(C) && C != TEXT('_')) {
      return false;
    }
  }
  return true;
}
} // namespace

const FString *FVersion::TypeOf(const FString &Name) const {
  for (const TPair<FString, FString> &Field : Fields) {
    if (Field.Key == Name) {
      return &Field.Value;
    }
  }
  return nullptr;
}

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out.SaveGamePath = GetJsonStringField(Payload, TEXT("saveGamePath"));
  Out.OwnerPath = GetJsonStringField(Payload, TEXT("ownerPath"));
  Payload->TryGetStringField(TEXT("slotName"), Out.SlotName);
  double User = 0;
  Payload->TryGetNumberField(TEXT("userIndex"), User);
  Out.UserIndex = FMath::Max(0, static_cast<int32>(User));
  Payload->TryGetBoolField(TEXT("autoLoad"), Out.bAutoLoad);
  Payload->TryGetBoolField(TEXT("autoSave"), Out.bAutoSave);
  if (Out.SaveGamePath.IsEmpty() || !Out.SaveGamePath.StartsWith(TEXT("/"))) {
    OutWhy = TEXT("saveGamePath must name the SaveGame Blueprint (/Game/...): made when missing");
    return false;
  }
  // As edit_save_game and list_save_games refuse a slot: a separator, a drive colon or a Windows device name (NUL, CON...).
  if (Out.SlotName.IsEmpty() || Out.SlotName.Contains(TEXT("/")) || Out.SlotName.Contains(TEXT("\\")) || Out.SlotName.Contains(TEXT("..")) ||
      Out.SlotName.Contains(TEXT(":")) || McpIsReservedDeviceSegment(Out.SlotName)) {
    OutWhy = FString::Printf(TEXT("slotName must be a plain slot name, not `%s`"), *Out.SlotName);
    return false;
  }
  if ((Out.bAutoLoad || Out.bAutoSave) && Out.OwnerPath.IsEmpty()) {
    OutWhy = TEXT("autoLoad and autoSave run on the owner: give ownerPath");
    return false;
  }
  const TArray<TSharedPtr<FJsonValue>> *Fields = nullptr;
  if (!Payload->TryGetArrayField(TEXT("fields"), Fields) || Fields->Num() == 0) {
    OutWhy = TEXT("fields must list what is saved: names, or {name, type, source, renamedFrom, default}");
    return false;
  }
  for (const TSharedPtr<FJsonValue> &Each : *Fields) {
    FSaveField F;
    FString Type;
    const TSharedPtr<FJsonObject> *Object = nullptr;
    if (Each->TryGetObject(Object)) {
      F.Name = GetJsonStringField(*Object, TEXT("name"));
      Type = GetJsonStringField(*Object, TEXT("type"));
      F.Source = GetJsonStringField(*Object, TEXT("source"));
      F.RenamedFrom = GetJsonStringField(*Object, TEXT("renamedFrom"));
      F.Default = GetJsonStringField(*Object, TEXT("default"));
    } else {
      Each->TryGetString(F.Name);
    }
    F.Source = F.Source.IsEmpty() ? F.Name : F.Source;
    if (!IsIdentifier(F.Name) || F.Name == VersionVar || F.Name == HistoryVar || (!F.RenamedFrom.IsEmpty() && !IsIdentifier(F.RenamedFrom))) {
      OutWhy = FString::Printf(TEXT("field `%s`: a name is letters, digits and underscores (not %s or %s)"), *F.Name, VersionVar, HistoryVar);
      return false;
    }
    if (Out.Fields.ContainsByPredicate([&F](const FSaveField &Other) { return Other.Name == F.Name; })) {
      OutWhy = FString::Printf(TEXT("field %s is listed twice"), *F.Name);
      return false;
    }
    if (!Type.IsEmpty()) {
      F.Type = Canonical(Type, OutWhy);
      if (F.Type.IsEmpty()) {
        OutWhy = FString::Printf(TEXT("field %s: %s"), *F.Name, *OutWhy);
        return false;
      }
    } else if (Out.OwnerPath.IsEmpty()) {
      OutWhy = FString::Printf(TEXT("field %s has no type: give type, or ownerPath to take it from the owner's variable"), *F.Name);
      return false;
    }
    Out.Fields.Add(F);
  }
  return true;
}

FString WriteHistory(const TArray<FVersion> &History) {
  TArray<TSharedPtr<FJsonValue>> Versions;
  for (const FVersion &V : History) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("v"), V.Version);
    TArray<TSharedPtr<FJsonValue>> Fields;
    for (const TPair<FString, FString> &F : V.Fields) {
      Fields.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueString>(F.Key), MakeShared<FJsonValueString>(F.Value),
                                                                          MakeShared<FJsonValueString>(V.Defaults.FindRef(F.Key))}));
    }
    Row->SetArrayField(TEXT("fields"), Fields);
    const TSharedPtr<FJsonObject> Renames = MakeShared<FJsonObject>();
    for (const TPair<FString, FString> &R : V.Renames) {
      Renames->SetStringField(R.Key, R.Value);
    }
    Row->SetObjectField(TEXT("renames"), Renames);
    Versions.Add(MakeShared<FJsonValueObject>(Row));
  }
  FString Text;
  const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
  FJsonSerializer::Serialize(Versions, Writer);
  return Text;
}

bool ReadHistory(const FString &Text, TArray<FVersion> &Out) {
  Out.Reset();
  TArray<TSharedPtr<FJsonValue>> Versions;
  if (Text.IsEmpty()) {
    return true;
  }
  if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Versions)) {
    return false;
  }
  for (const TSharedPtr<FJsonValue> &Each : Versions) {
    const TSharedPtr<FJsonObject> *Row = nullptr;
    if (!Each->TryGetObject(Row)) {
      return false;
    }
    FVersion V;
    double Number = 0;
    (*Row)->TryGetNumberField(TEXT("v"), Number);
    V.Version = static_cast<int32>(Number);
    const TArray<TSharedPtr<FJsonValue>> *Fields = nullptr;
    if (!(*Row)->TryGetArrayField(TEXT("fields"), Fields) || V.Version != Out.Num() + 1) {
      return false;
    }
    for (const TSharedPtr<FJsonValue> &F : *Fields) {
      const TArray<TSharedPtr<FJsonValue>> *Pair = nullptr;
      if (!F->TryGetArray(Pair) || Pair->Num() < 2 || Pair->Num() > 3) {
        return false;
      }
      V.Fields.Add({(*Pair)[0]->AsString(), (*Pair)[1]->AsString()});
      if (Pair->Num() == 3) {
        V.Defaults.Add((*Pair)[0]->AsString(), (*Pair)[2]->AsString());
      }
    }
    const TSharedPtr<FJsonObject> *Renames = nullptr;
    if ((*Row)->TryGetObjectField(TEXT("renames"), Renames)) {
      for (const auto &R : (*Renames)->Values) {
        V.Renames.Add(FString(*R.Key), R.Value->AsString());
      }
    }
    Out.Add(V);
  }
  return true;
}

bool ClassHistory(const UClass &Class, TArray<FVersion> &Out) {
  const FStrProperty *P = CastField<FStrProperty>(Class.FindPropertyByName(HistoryVar));
  const UObject *Defaults = Class.GetDefaultObject(false);
  return P && Defaults && ReadHistory(P->GetPropertyValue_InContainer(Defaults), Out) && Out.Num() > 0;
}

bool Plan(const TArray<FVersion> &History, const TArray<FSaveField> &Fields, TArray<FVersion> &OutHistory, FString &OutWhy, TArray<FString> &OutNotes) {
  OutHistory = History;
  FVersion Next;
  for (const FSaveField &F : Fields) {
    Next.Fields.Add({F.Name, F.Type});
    Next.Defaults.Add(F.Name, F.Default);
  }
  if (History.Num() == 0) {
    OutHistory.Add(Next);
    OutNotes.Add(TEXT("version 1: the first schema"));
    return true;
  }
  const FVersion &Last = History.Last();
  for (const FSaveField &F : Fields) {
    const FString *Was = Last.TypeOf(F.Name);
    const FString *Before = Last.Defaults.Find(F.Name);
    if (Was && *Was == F.Type && Before && *Before != F.Default) {
      OutWhy = FString::Printf(TEXT("%s's default changes from `%s` to `%s`: a save leaves out a value equal to its default, so every old save that held `%s` "
                                    "would read `%s`. Keep the default, or give the field a new name with renamedFrom %s"),
                               *F.Name, **Before, *F.Default, **Before, *F.Default, *F.Name);
      return false;
    }
  }
  TArray<TPair<FString, FString>> Asked = Next.Fields, Kept = Last.Fields;
  const auto ByName = [](const TPair<FString, FString> &A, const TPair<FString, FString> &B) { return A.Key < B.Key; };
  Asked.Sort(ByName);
  Kept.Sort(ByName);
  if (Asked == Kept) {
    OutHistory.Last().Defaults = Next.Defaults;
    return true;
  }
  Next.Version = Last.Version + 1;
  TSet<FString> Used;
  for (const FSaveField &F : Fields) {
    const FString *Was = Last.TypeOf(F.Name);
    if (Was) {
      if (!Convertible(*Was, F.Type, true)) {
        OutWhy = FString::Printf(TEXT("%s changes from %s to %s: a save keeps a field's value under its name, and only a number can become another number in "
                                      "place. Give it a new name with renamedFrom %s, so old saves are converted into it"),
                                 *F.Name, **Was, *F.Type, *F.Name);
        return false;
      }
      if (*Was != F.Type) {
        OutNotes.Add(FString::Printf(TEXT("%s: %s to %s in place"), *F.Name, **Was, *F.Type));
      }
      continue;
    }
    for (const FVersion &Old : History) {
      if (Old.TypeOf(F.Name)) {
        OutWhy = FString::Printf(TEXT("%s was a field of version %d: old saves still carry it under that name. Choose another name"), *F.Name, Old.Version);
        return false;
      }
    }
    if (F.RenamedFrom.IsEmpty()) {
      OutNotes.Add(FString::Printf(TEXT("%s: added"), *F.Name));
      continue;
    }
    const FString *From = Last.TypeOf(F.RenamedFrom);
    if (!From || Next.TypeOf(F.RenamedFrom) || Used.Contains(F.RenamedFrom)) {
      OutWhy = FString::Printf(TEXT("%s is renamedFrom %s, which version %d %s"), *F.Name, *F.RenamedFrom, Last.Version,
                               !From ? TEXT("does not have") : Used.Contains(F.RenamedFrom) ? TEXT("already renames into another field") : TEXT("still keeps as a field"));
      return false;
    }
    if (!Convertible(*From, F.Type, false)) {
      OutWhy = FString::Printf(TEXT("%s is renamedFrom %s, but no conversion takes a %s to a %s"), *F.Name, *F.RenamedFrom, **From, *F.Type);
      return false;
    }
    Used.Add(F.RenamedFrom);
    Next.Renames.Add(F.Name, F.RenamedFrom);
    OutNotes.Add(FString::Printf(TEXT("%s: renamed from %s%s"), *F.Name, *F.RenamedFrom, *From == F.Type ? TEXT("") : *FString::Printf(TEXT(" (%s to %s)"), **From, *F.Type)));
  }
  for (const TPair<FString, FString> &Old : Last.Fields) {
    if (!Next.TypeOf(Old.Key) && !Used.Contains(Old.Key)) {
      OutNotes.Add(FString::Printf(TEXT("%s: dropped (old saves' values are discarded)"), *Old.Key));
    }
  }
  OutNotes.Insert(FString::Printf(TEXT("version %d"), Next.Version), 0);
  OutHistory.Add(Next);
  return true;
}
} // namespace McpSaveSystem
