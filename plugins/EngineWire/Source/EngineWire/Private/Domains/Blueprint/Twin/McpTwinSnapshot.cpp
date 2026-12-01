// Copyright (c) 2025 EngineWire Contributors
// What audit_digital_twin puts back (McpTwin.h): every saved property of an object a sample may change, kept as text
// before the samples, put back where it differs after them, and compared again whole.
#include "Domains/Blueprint/Twin/McpTwin.h"

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "UObject/Object.h"
#include "UObject/UnrealType.h"

namespace McpTwin {
FSnapshot TakeSnapshot(UObject &Object) {
  FSnapshot Out;
  Out.Object = &Object;
  for (TFieldIterator<FProperty> It(Object.GetClass()); It; ++It) {
    FProperty *Property = *It;
    if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient | CPF_Deprecated)) {
      continue;
    }
    for (int32 Element = 0; Element < Property->ArrayDim; ++Element) {
      FString Text;
      MCP_PROPERTY_EXPORT_TEXT(Property, Text, Property->ContainerPtrToValuePtr<void>(&Object, Element), nullptr, nullptr, PPF_None);
      Out.Values.Emplace(Property, Element, MoveTemp(Text));
    }
  }
  return Out;
}

TArray<FString> RestoreSnapshot(const FSnapshot &Snapshot) {
  UObject *Object = Snapshot.Object.Get();
  if (!Object) {
    return {TEXT("an object the samples could change is gone")};
  }
  const auto Now = [Object](const FProperty *Property, int32 Element) {
    FString Text;
    MCP_PROPERTY_EXPORT_TEXT(Property, Text, Property->ContainerPtrToValuePtr<void>(Object, Element), nullptr, nullptr, PPF_None);
    return Text;
  };
  bool bChanged = false;
  for (const TTuple<FProperty *, int32, FString> &Value : Snapshot.Values) {
    if (Now(Value.Get<0>(), Value.Get<1>()) != Value.Get<2>()) {
      MCP_PROPERTY_IMPORT_TEXT(Value.Get<0>(), *Value.Get<2>(), Value.Get<0>()->ContainerPtrToValuePtr<void>(Object, Value.Get<1>()), Object, PPF_None);
      bChanged = true;
    }
  }
  if (bChanged) {
    // What the engine derives from them (where a component is drawn, its proxy) follows the values put back.
    if (USceneComponent *Scene = Cast<USceneComponent>(Object)) {
      Scene->UpdateComponentToWorld();
    }
    if (UActorComponent *Component = Cast<UActorComponent>(Object)) {
      Component->MarkRenderStateDirty();
    }
  }
  TArray<FString> Differ;
  for (const TTuple<FProperty *, int32, FString> &Value : Snapshot.Values) {
    const FString Held = Now(Value.Get<0>(), Value.Get<1>());
    if (Held != Value.Get<2>()) {
      Differ.Add(FString::Printf(TEXT("%s.%s is now %s, was %s"), *Object->GetName(), *Value.Get<0>()->GetName(), *Held.Left(80), *Value.Get<2>().Left(80)));
    }
  }
  return Differ;
}
} // namespace McpTwin
