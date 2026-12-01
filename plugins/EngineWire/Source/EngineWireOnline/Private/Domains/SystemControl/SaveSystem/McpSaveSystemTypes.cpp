// Copyright (c) 2025 EngineWire Contributors
// Save field types in one canonical spelling (the add_variable grammar), and what one type may become: a number into
// another number in place, as the engine converts a numeric tag on load, or anything through the one-value library
// conversion a renamed field's migration calls. And the old names a history keeps, with their defaults.
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"

#include "EdGraphSchema_K2.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetStringLibrary.h"
#include "Kismet/KismetTextLibrary.h"

namespace McpSaveSystem {
namespace {
FString Terminal(const FName Category, const FName SubCategory, const UObject *Sub) {
  const FString Path = Sub ? Sub->GetPathName() : FString();
  if (Category == UEdGraphSchema_K2::PC_Boolean) {
    return TEXT("Bool");
  }
  if (Category == UEdGraphSchema_K2::PC_Byte || Category == UEdGraphSchema_K2::PC_Enum) {
    return Cast<UEnum>(Sub) ? TEXT("Enum:") + Path : Category == UEdGraphSchema_K2::PC_Byte ? TEXT("Byte") : FString();
  }
  if (Category == UEdGraphSchema_K2::PC_Int) {
    return TEXT("Int");
  }
  if (Category == UEdGraphSchema_K2::PC_Int64) {
    return TEXT("Int64");
  }
  if (Category == UEdGraphSchema_K2::PC_Real) {
    return TEXT("Double");
  }
  if (Category == UEdGraphSchema_K2::PC_String) {
    return TEXT("String");
  }
  if (Category == UEdGraphSchema_K2::PC_Name) {
    return TEXT("Name");
  }
  if (Category == UEdGraphSchema_K2::PC_Text) {
    return TEXT("Text");
  }
  if (Category == UEdGraphSchema_K2::PC_Struct && Sub) {
    static const TCHAR *const Short[] = {TEXT("Vector"), TEXT("Vector2D"), TEXT("Vector4"), TEXT("Rotator"), TEXT("Transform"), TEXT("Color"), TEXT("LinearColor")};
    for (const TCHAR *Name : Short) {
      if (Path == FString(TEXT("/Script/CoreUObject.")) + Name) {
        return Name;
      }
    }
    return TEXT("Struct:") + Path;
  }
  const TPair<FName, const TCHAR *> Refs[] = {{UEdGraphSchema_K2::PC_Object, TEXT("Object:")}, {UEdGraphSchema_K2::PC_Class, TEXT("Class:")},
                                              {UEdGraphSchema_K2::PC_SoftObject, TEXT("SoftObject:")}, {UEdGraphSchema_K2::PC_SoftClass, TEXT("SoftClass:")}};
  for (const TPair<FName, const TCHAR *> &Ref : Refs) {
    if (Category == Ref.Key && Sub && SubCategory != UEdGraphSchema_K2::PSC_Self) {
      return Ref.Value + Path;
    }
  }
  return FString();
}

struct FConv {
  const TCHAR *From, *To;
  UClass *(*Lib)();
  const TCHAR *Names[2];
};
UClass *Math() { return UKismetMathLibrary::StaticClass(); }
UClass *Strings() { return UKismetStringLibrary::StaticClass(); }
UClass *Texts() { return UKismetTextLibrary::StaticClass(); }
// What a renamed field's value goes through. Each must take one value of From and return To (checked when found), so
// a library that names it differently in an engine version is simply not offered there.
const FConv Conversions[] = {
    {TEXT("Int"), TEXT("Double"), &Math, {TEXT("Conv_IntToDouble"), TEXT("Conv_IntToFloat")}},
    {TEXT("Int"), TEXT("Int64"), &Math, {TEXT("Conv_IntToInt64"), nullptr}},
    {TEXT("Int"), TEXT("Byte"), &Math, {TEXT("Conv_IntToByte"), nullptr}},
    {TEXT("Int"), TEXT("Bool"), &Math, {TEXT("Conv_IntToBool"), nullptr}},
    {TEXT("Int64"), TEXT("Int"), &Math, {TEXT("Conv_Int64ToInt"), nullptr}},
    {TEXT("Int64"), TEXT("Double"), &Math, {TEXT("Conv_Int64ToDouble"), nullptr}},
    {TEXT("Int64"), TEXT("Byte"), &Math, {TEXT("Conv_Int64ToByte"), nullptr}},
    {TEXT("Double"), TEXT("Int"), &Math, {TEXT("FTrunc"), nullptr}},
    {TEXT("Double"), TEXT("Int64"), &Math, {TEXT("FTrunc64"), nullptr}},
    {TEXT("Byte"), TEXT("Int"), &Math, {TEXT("Conv_ByteToInt"), nullptr}},
    {TEXT("Byte"), TEXT("Int64"), &Math, {TEXT("Conv_ByteToInt64"), nullptr}},
    {TEXT("Byte"), TEXT("Double"), &Math, {TEXT("Conv_ByteToDouble"), TEXT("Conv_ByteToFloat")}},
    {TEXT("Bool"), TEXT("Int"), &Math, {TEXT("Conv_BoolToInt"), nullptr}},
    {TEXT("Bool"), TEXT("Double"), &Math, {TEXT("Conv_BoolToDouble"), TEXT("Conv_BoolToFloat")}},
    {TEXT("Bool"), TEXT("Byte"), &Math, {TEXT("Conv_BoolToByte"), nullptr}},
    {TEXT("Int"), TEXT("String"), &Strings, {TEXT("Conv_IntToString"), nullptr}},
    {TEXT("Int64"), TEXT("String"), &Strings, {TEXT("Conv_Int64ToString"), nullptr}},
    {TEXT("Byte"), TEXT("String"), &Strings, {TEXT("Conv_ByteToString"), nullptr}},
    {TEXT("Double"), TEXT("String"), &Strings, {TEXT("Conv_DoubleToString"), TEXT("Conv_FloatToString")}},
    {TEXT("Bool"), TEXT("String"), &Strings, {TEXT("Conv_BoolToString"), nullptr}},
    {TEXT("Name"), TEXT("String"), &Strings, {TEXT("Conv_NameToString"), nullptr}},
    {TEXT("Vector"), TEXT("String"), &Strings, {TEXT("Conv_VectorToString"), nullptr}},
    {TEXT("Vector2D"), TEXT("String"), &Strings, {TEXT("Conv_Vector2dToString"), nullptr}},
    {TEXT("Rotator"), TEXT("String"), &Strings, {TEXT("Conv_RotatorToString"), nullptr}},
    {TEXT("Transform"), TEXT("String"), &Strings, {TEXT("Conv_TransformToString"), nullptr}},
    {TEXT("LinearColor"), TEXT("String"), &Strings, {TEXT("Conv_ColorToString"), nullptr}},
    {TEXT("String"), TEXT("Int"), &Strings, {TEXT("Conv_StringToInt"), nullptr}},
    {TEXT("String"), TEXT("Int64"), &Strings, {TEXT("Conv_StringToInt64"), nullptr}},
    {TEXT("String"), TEXT("Double"), &Strings, {TEXT("Conv_StringToDouble"), TEXT("Conv_StringToFloat")}},
    {TEXT("String"), TEXT("Name"), &Strings, {TEXT("Conv_StringToName"), nullptr}},
    {TEXT("Text"), TEXT("String"), &Texts, {TEXT("Conv_TextToString"), nullptr}},
    {TEXT("String"), TEXT("Text"), &Texts, {TEXT("Conv_StringToText"), nullptr}},
    {TEXT("Name"), TEXT("Text"), &Texts, {TEXT("Conv_NameToText"), nullptr}},
};
} // namespace

FString TypeKey(const FEdGraphPinType &Type) {
  const FString Key = Terminal(Type.PinCategory, Type.PinSubCategory, Type.PinSubCategoryObject.Get());
  if (Key.IsEmpty() || Type.bIsReference) {
    return Key;
  }
  switch (Type.ContainerType) {
  case EPinContainerType::Array:
    return TEXT("Array:") + Key;
  case EPinContainerType::Set:
    return TEXT("Set:") + Key;
  case EPinContainerType::Map: {
    const FString Value = Terminal(Type.PinValueType.TerminalCategory, Type.PinValueType.TerminalSubCategory, Type.PinValueType.TerminalSubCategoryObject.Get());
    return Value.IsEmpty() ? FString() : FString::Printf(TEXT("Map:%s,%s"), *Key, *Value);
  }
  default:
    return Key;
  }
}

FString Canonical(const FString &Spelling, FString &OutWhy) {
  const McpBlueprintUtils::FTypeResolutionResult R = McpBlueprintUtils::ResolvePinType(Spelling);
  if (!R.bSuccess) {
    OutWhy = R.OutError;
    return FString();
  }
  const FString Key = TypeKey(R.PinType);
  OutWhy = Key.IsEmpty() ? FString::Printf(TEXT("a save cannot hold a %s"), *Spelling) : FString();
  return Key;
}

FString PropertyType(const FProperty &Property) {
  FEdGraphPinType Type;
  return GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(&Property, Type) ? TypeKey(Type) : FString();
}

bool IsNumeric(const FString &Type) { return Type == TEXT("Byte") || Type == TEXT("Int") || Type == TEXT("Int64") || Type == TEXT("Double"); }

UFunction *Conversion(const FString &From, const FString &To) {
  for (const FConv &C : Conversions) {
    if (From != C.From || To != C.To) {
      continue;
    }
    for (const TCHAR *Name : C.Names) {
      UFunction *Fn = Name ? C.Lib()->FindFunctionByName(Name) : nullptr;
      const FProperty *In = nullptr, *Ret = nullptr;
      int32 Inputs = 0;
      for (TFieldIterator<FProperty> It(Fn); Fn && It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
        Ret = It->HasAnyPropertyFlags(CPF_ReturnParm) ? *It : Ret;
        In = It->HasAnyPropertyFlags(CPF_ReturnParm) ? In : *It;
        Inputs += It->HasAnyPropertyFlags(CPF_ReturnParm) ? 0 : 1;
      }
      if (Fn && Inputs == 1 && In && Ret && PropertyType(*In) == From && PropertyType(*Ret) == To) {
        return Fn;
      }
    }
  }
  return nullptr;
}

bool Convertible(const FString &From, const FString &To, bool bInPlace) {
  return From == To || (bInPlace ? IsNumeric(From) && IsNumeric(To) : Conversion(From, To) != nullptr);
}

TMap<FString, FString> MigrationFields(const TArray<FVersion> &History) {
  TMap<FString, FString> Out;
  for (int32 I = 1; I < History.Num(); ++I) {
    for (const TPair<FString, FString> &R : History[I].Renames) {
      if (const FString *Type = History[I - 1].TypeOf(R.Value)) {
        Out.Add(R.Value, *Type);
      }
    }
  }
  return Out;
}

FString OldDefault(const TArray<FVersion> &History, const FString &Name) {
  for (int32 I = History.Num() - 1; I >= 0; --I) {
    if (History[I].TypeOf(Name)) {
      return History[I].Defaults.FindRef(Name);
    }
  }
  return FString();
}

bool Clearable(const FString &Type, const FString &Default, FString &OutLiteral) {
  static const TSet<FString> Scalars = {TEXT("Bool"), TEXT("Byte"), TEXT("Int"), TEXT("Int64"), TEXT("Double"), TEXT("String"), TEXT("Name")};
  OutLiteral = Scalars.Contains(Type) || Type.StartsWith(TEXT("Enum:")) ? Default : FString();
  return Default.IsEmpty() || !OutLiteral.IsEmpty();
}

} // namespace McpSaveSystem
