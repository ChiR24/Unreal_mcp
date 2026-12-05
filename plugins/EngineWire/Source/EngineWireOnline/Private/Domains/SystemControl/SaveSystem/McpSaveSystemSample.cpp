// Copyright (c) 2025 EngineWire Contributors
// Golden saves: each field set to a value of its own type that differs from its default (so the save really carries
// it), written by the class as it is at that version, with each value's text beside it. And what a migrated field must
// then hold: the golden value carried through the history's steps, each rename's conversion run as the very library
// function the graph calls, each in-place change converted as the engine converts a numeric tag (a C cast).
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "GameFramework/SaveGame.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/UnrealType.h"

namespace McpSaveSystem {
namespace {
bool SampleEnum(const UEnum *Enum, int64 Current, int32 Seed, int64 &Out) {
  const int32 Count = Enum ? Enum->NumEnums() - (Enum->ContainsExistingMax() ? 1 : 0) : 0;
  for (int32 Try = 0; Try < Count; ++Try) {
    Out = Enum->GetValueByIndex((Seed + Try) % Count);
    if (Out != Current) {
      return true;
    }
  }
  return false;
}

FString Path(const FString &Dir, int32 Version, const TCHAR *Ext) { return Dir / FString::Printf(TEXT("v%d.%s"), Version, Ext); }

// The engine's conversion of a numeric tag into another numeric property (TProperty_Numeric::ConvertFromType).
FString NumericCast(const FString &Text, const FString &From, const FString &To) {
  const bool bFromReal = From == TEXT("Double");
  const double Real = bFromReal ? FCString::Atod(*Text) : static_cast<double>(FCString::Atoi64(*Text));
  const int64 Whole = bFromReal ? static_cast<int64>(Real) : FCString::Atoi64(*Text);
  if (To == TEXT("Double")) {
    return FString::Printf(TEXT("%.17g"), Real);
  }
  if (To == TEXT("Byte")) {
    return FString::Printf(TEXT("%u"), static_cast<uint32>(static_cast<uint8>(Whole)));
  }
  return FString::Printf(TEXT("%lld"), To == TEXT("Int") ? static_cast<long long>(static_cast<int32>(Whole)) : static_cast<long long>(Whole));
}

// Text through Fn, as its graph node runs it.
bool Convert(UFunction &Fn, const FString &Text, FString &Out) {
  FMcpScopedParamBlock Params(&Fn);
  FProperty *In = nullptr, *Ret = nullptr;
  for (TFieldIterator<FProperty> It(&Fn); It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
    (It->HasAnyPropertyFlags(CPF_ReturnParm) ? Ret : In) = *It;
  }
  if (!In || !Ret || !MCP_PROPERTY_IMPORT_TEXT(In, *Text, In->ContainerPtrToValuePtr<void>(Params.Data()), nullptr, PPF_None)) {
    return false;
  }
  Fn.GetOuterUClass()->GetDefaultObject()->ProcessEvent(&Fn, Params.Data());
  Out.Reset();
  MCP_PROPERTY_EXPORT_TEXT(Ret, Out, Ret->ContainerPtrToValuePtr<void>(Params.Data()), nullptr, nullptr, PPF_None);
  return true;
}
} // namespace

bool SampleProperty(const FProperty &Property, void *Value, int32 Seed) {
  if (const FBoolProperty *B = CastField<FBoolProperty>(&Property)) {
    B->SetPropertyValue(Value, !B->GetPropertyValue(Value));
    return true;
  }
  if (const FEnumProperty *E = CastField<FEnumProperty>(&Property)) {
    int64 V = 0;
    FNumericProperty *Under = E->GetUnderlyingProperty();
    return SampleEnum(E->GetEnum(), Under->GetSignedIntPropertyValue(Value), Seed, V) ? (Under->SetIntPropertyValue(Value, V), true) : false;
  }
  if (const FNumericProperty *N = CastField<FNumericProperty>(&Property)) {
    if (const UEnum *Enum = N->GetIntPropertyEnum()) {
      int64 V = 0;
      return SampleEnum(Enum, N->GetSignedIntPropertyValue(Value), Seed, V) ? (N->SetIntPropertyValue(Value, V), true) : false;
    }
    if (N->IsFloatingPoint()) {
      N->SetFloatingPointPropertyValue(Value, Seed + 0.25);
    } else {
      N->SetIntPropertyValue(Value, static_cast<int64>(Seed % 200 + 3));
    }
    return true;
  }
  if (const FStrProperty *S = CastField<FStrProperty>(&Property)) {
    S->SetPropertyValue(Value, FString::Printf(TEXT("s%d"), Seed));
    return true;
  }
  if (const FNameProperty *Nm = CastField<FNameProperty>(&Property)) {
    Nm->SetPropertyValue(Value, FName(*FString::Printf(TEXT("n%d"), Seed)));
    return true;
  }
  if (const FTextProperty *T = CastField<FTextProperty>(&Property)) {
    T->SetPropertyValue(Value, FText::FromString(FString::Printf(TEXT("t%d"), Seed)));
    return true;
  }
  if (const FStructProperty *St = CastField<FStructProperty>(&Property)) {
    bool bAny = false;
    int32 I = 0;
    for (TFieldIterator<FProperty> It(St->Struct); It; ++It, ++I) {
      for (int32 Index = 0; Index < It->ArrayDim; ++Index) {
        bAny |= SampleProperty(**It, It->ContainerPtrToValuePtr<void>(Value, Index), Seed + I * 3 + Index + 1);
      }
    }
    return bAny;
  }
  if (const FArrayProperty *A = CastField<FArrayProperty>(&Property)) {
    FScriptArrayHelper Array(A, Value);
    Array.Resize(2);
    return SampleProperty(*A->Inner, Array.GetRawPtr(0), Seed + 1) | SampleProperty(*A->Inner, Array.GetRawPtr(1), Seed + 2);
  }
  if (const FSetProperty *Set = CastField<FSetProperty>(&Property)) {
    FScriptSetHelper Helper(Set, Value);
    const int32 Index = Helper.AddDefaultValue_Invalid_NeedsRehash();
    const bool bSet = SampleProperty(*Set->ElementProp, Helper.GetElementPtr(Index), Seed + 1);
    Helper.Rehash();
    return bSet;
  }
  if (const FMapProperty *Map = CastField<FMapProperty>(&Property)) {
    FScriptMapHelper Helper(Map, Value);
    const int32 Index = Helper.AddDefaultValue_Invalid_NeedsRehash();
    const bool bSet = SampleProperty(*Map->KeyProp, Helper.GetKeyPtr(Index), Seed + 1) | SampleProperty(*Map->ValueProp, Helper.GetValuePtr(Index), Seed + 2);
    Helper.Rehash();
    return bSet;
  }
  if (const FSoftObjectProperty *Soft = CastField<FSoftObjectProperty>(&Property)) {
    const FString Name = FString::Printf(TEXT("S%d"), Seed);
    Soft->SetPropertyValue(Value, FSoftObjectPtr(FSoftObjectPath(FString::Printf(TEXT("/Game/SaveSample/%s.%s%s"), *Name, *Name, CastField<FSoftClassProperty>(&Property) ? TEXT("_C") : TEXT("")))));
    return true;
  }
  if (const FClassProperty *C = CastField<FClassProperty>(&Property)) {
    const bool bOther = C->GetObjectPropertyValue(Value) != C->MetaClass;
    C->SetObjectPropertyValue(Value, C->MetaClass);
    return bOther;
  }
  return false; // a hard object reference: nothing outlives the session to point at
}

bool Portable(const FProperty &Property) {
  if (CastField<FClassProperty>(&Property) || CastField<FSoftObjectProperty>(&Property)) {
    return true;
  }
  if (CastField<FObjectPropertyBase>(&Property) || CastField<FInterfaceProperty>(&Property) || CastField<FDelegateProperty>(&Property) ||
      CastField<FMulticastDelegateProperty>(&Property)) {
    return false;
  }
  if (const FStructProperty *St = CastField<FStructProperty>(&Property)) {
    for (TFieldIterator<FProperty> It(St->Struct); It; ++It) {
      if (!Portable(**It)) {
        return false;
      }
    }
  }
  if (const FArrayProperty *A = CastField<FArrayProperty>(&Property)) {
    return Portable(*A->Inner);
  }
  if (const FSetProperty *Set = CastField<FSetProperty>(&Property)) {
    return Portable(*Set->ElementProp);
  }
  if (const FMapProperty *Map = CastField<FMapProperty>(&Property)) {
    return Portable(*Map->KeyProp) && Portable(*Map->ValueProp);
  }
  return true;
}

FString Export(const FProperty &Property, const void *Container) {
  FString Out;
  MCP_PROPERTY_EXPORT_TEXT(&Property, Out, Property.ContainerPtrToValuePtr<void>(Container), nullptr, nullptr, PPF_None);
  return Out;
}

void Sample(USaveGame &Save, const TArray<TPair<FString, FString>> &Fields, int32 Seed) {
  const UObject *Defaults = Save.GetClass()->GetDefaultObject();
  for (int32 I = 0; I < Fields.Num(); ++I) {
    const FProperty *P = Save.GetClass()->FindPropertyByName(*Fields[I].Key);
    for (int32 Try = 0; P && Try < 3; ++Try) {
      SampleProperty(*P, P->ContainerPtrToValuePtr<void>(&Save), Seed * 100 + I * 11 + Try * 5 + 1);
      if (!P->Identical_InContainer(&Save, Defaults)) {
        break;
      }
    }
  }
}

FString FixtureDir(const UBlueprint &SaveGame) {
  return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tests/SaveFixtures") / SaveGame.GetName());
}

bool WriteFixture(UClass &SaveClass, const FString &Dir, const FVersion &Version, FString &OutWhy) {
  USaveGame *Save = NewObject<USaveGame>(GetTransientPackage(), &SaveClass);
  Sample(*Save, Version.Fields, Version.Version);
  const FIntProperty *Stamp = CastField<FIntProperty>(SaveClass.FindPropertyByName(VersionVar));
  if (Stamp) {
    Stamp->SetPropertyValue_InContainer(Save, Version.Version);
  }
  const TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
  for (const TPair<FString, FString> &F : Version.Fields) {
    if (const FProperty *P = SaveClass.FindPropertyByName(*F.Key)) {
      Values->SetStringField(F.Key, Export(*P, Save));
    }
  }
  TArray<uint8> Bytes;
  FString Json;
  FJsonSerializer::Serialize(Values.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
  IFileManager::Get().MakeDirectory(*Dir, true);
  if (!Stamp || !UGameplayStatics::SaveGameToMemory(Save, Bytes) || !FFileHelper::SaveArrayToFile(Bytes, *Path(Dir, Version.Version, TEXT("sav"))) ||
      !FFileHelper::SaveStringToFile(Json, *Path(Dir, Version.Version, TEXT("json")))) {
    OutWhy = FString::Printf(TEXT("could not write the golden save of version %d to %s"), Version.Version, *Dir);
    return false;
  }
  return true;
}

bool RunMigrate(USaveGame &Save, bool &OutRefused) {
  UFunction *Fn = Save.GetClass()->FindFunctionByName(MigrateFn);
  const FBoolProperty *Success = Fn ? CastField<FBoolProperty>(Fn->FindPropertyByName(TEXT("Success"))) : nullptr;
  if (!Success) {
    return false;
  }
  FEditorScriptExecutionGuard Guard;
  FMcpScopedParamBlock Params(Fn);
  Save.ProcessEvent(Fn, Params.Data());
  OutRefused = !Success->GetPropertyValue_InContainer(Params.Data());
  return true;
}

bool Expected(const TArray<FVersion> &History, int32 From, const TMap<FString, FString> &Fixture, const FString &Field, const UClass &Class, FString &Out, bool &bDefault) {
  struct FStep {
    FString From, To;
    bool bRename;
  };
  TArray<FStep> Steps;
  FString Name = Field;
  bDefault = false;
  for (int32 K = History.Num(); K > From; --K) {
    const FVersion &Now = History[K - 1], &Before = History[K - 2];
    const FString *Old = Now.Renames.Find(Name);
    const FString Prior = Old ? *Old : Name;
    if (!Before.TypeOf(Prior)) {
      bDefault = true;
      return true;
    }
    Steps.Insert({*Before.TypeOf(Prior), *Now.TypeOf(Name), Old != nullptr}, 0);
    Name = Prior;
  }
  const FString *Golden = Fixture.Find(Name);
  if (!Golden) {
    bDefault = true;
    return true;
  }
  Out = *Golden;
  for (const FStep &S : Steps) {
    if (S.From == S.To) {
      continue;
    }
    if (!S.bRename) {
      Out = NumericCast(Out, S.From, S.To);
      continue;
    }
    UFunction *Fn = Conversion(S.From, S.To);
    if (!Fn || !Convert(*Fn, Out, Out)) {
      return false;
    }
  }
  return true;
}

bool ReadFixture(const FString &Dir, int32 Version, TArray<uint8> &OutBytes, TMap<FString, FString> &OutValues) {
  FString Json;
  TSharedPtr<FJsonObject> Values;
  if (!FFileHelper::LoadFileToArray(OutBytes, *Path(Dir, Version, TEXT("sav")), FILEREAD_Silent) || !FFileHelper::LoadFileToString(Json, *Path(Dir, Version, TEXT("json"))) ||
      !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Values) || !Values) {
    return false;
  }
  for (const auto &V : Values->Values) {
    OutValues.Add(FString(*V.Key), V.Value->AsString());
  }
  return true;
}
} // namespace McpSaveSystem
