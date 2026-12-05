// Copyright (c) 2025 EngineWire Contributors
// Reflection on engine AI nodes (EQS tests, Behavior Tree tasks) whose fields are protected or changed type across
// 5.x (a Wait task's float became FValueOrBBKey_Float): set from text, read as a number or a class.
#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "UObject/UnrealType.h"

namespace McpTactics::Props {
inline bool Put(UObject &Object, const TCHAR *Name, const FString &Text) {
  FProperty *P = Object.GetClass()->FindPropertyByName(Name);
  return P && MCP_PROPERTY_IMPORT_TEXT(P, *Text, P->ContainerPtrToValuePtr<void>(&Object), &Object, PPF_None) != nullptr;
}
// A number into a plain float, or into a struct holding it as DefaultValue (FAIDataProvider*Value, FValueOrBBKey_*).
inline bool PutNumber(UObject &Object, const TCHAR *Name, double Value) {
  const FProperty *P = Object.GetClass()->FindPropertyByName(Name);
  const FString Text = FString::Printf(TEXT("%.9g"), Value);
  return P && Put(Object, Name, P->IsA<FStructProperty>() ? FString::Printf(TEXT("(DefaultValue=%s)"), *Text) : Text);
}
inline double NumberAt(const FProperty *P, const void *Value) {
  if (const FStructProperty *S = CastField<FStructProperty>(P)) {
    const FProperty *Inner = S->Struct->FindPropertyByName(TEXT("DefaultValue"));
    return Inner ? NumberAt(Inner, Inner->ContainerPtrToValuePtr<void>(Value)) : 0;
  }
  if (const FBoolProperty *B = CastField<FBoolProperty>(P)) {
    return B->GetPropertyValue(Value) ? 1 : 0;
  }
  if (const FEnumProperty *E = CastField<FEnumProperty>(P)) {
    return double(E->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value));
  }
  if (const FNumericProperty *N = CastField<FNumericProperty>(P)) {
    return N->IsFloatingPoint() ? N->GetFloatingPointPropertyValue(Value) : double(N->GetSignedIntPropertyValue(Value));
  }
  return 0;
}
inline double Number(const UObject &Object, const TCHAR *Name) {
  const FProperty *P = Object.GetClass()->FindPropertyByName(Name);
  return P ? NumberAt(P, P->ContainerPtrToValuePtr<void>(&Object)) : 0;
}
// A field inside a struct field (FEnvDirection's DirMode), as a number.
inline double NumberIn(const UObject &Object, const TCHAR *Struct, const TCHAR *Name) {
  const FStructProperty *S = CastField<FStructProperty>(Object.GetClass()->FindPropertyByName(Struct));
  const FProperty *P = S ? S->Struct->FindPropertyByName(Name) : nullptr;
  return P ? NumberAt(P, P->ContainerPtrToValuePtr<void>(S->ContainerPtrToValuePtr<void>(&Object))) : 0;
}
inline UObject *ObjectAt(const FProperty *P, const void *Value) {
  const FObjectPropertyBase *O = CastField<FObjectPropertyBase>(P);
  return O ? O->GetObjectPropertyValue(Value) : nullptr;
}
// A class or object field, at the top level or inside a struct field.
inline UObject *ObjectOf(const UObject &Object, const TCHAR *Name, const TCHAR *Inside = nullptr) {
  const FProperty *P = Object.GetClass()->FindPropertyByName(Inside ? Inside : Name);
  const void *At = P ? P->ContainerPtrToValuePtr<void>(&Object) : nullptr;
  if (Inside && P) {
    const FStructProperty *S = CastField<FStructProperty>(P);
    P = S ? S->Struct->FindPropertyByName(Name) : nullptr;
    At = P ? P->ContainerPtrToValuePtr<void>(At) : nullptr;
  }
  return P ? ObjectAt(P, At) : nullptr;
}
// A name field inside a struct field (a key selector's SelectedKeyName).
inline FName NameIn(const UObject &Object, const TCHAR *Struct, const TCHAR *Name) {
  const FStructProperty *S = CastField<FStructProperty>(Object.GetClass()->FindPropertyByName(Struct));
  const FNameProperty *P = S ? CastField<FNameProperty>(S->Struct->FindPropertyByName(Name)) : nullptr;
  return P ? P->GetPropertyValue_InContainer(S->ContainerPtrToValuePtr<void>(&Object)) : NAME_None;
}
} // namespace McpTactics::Props
