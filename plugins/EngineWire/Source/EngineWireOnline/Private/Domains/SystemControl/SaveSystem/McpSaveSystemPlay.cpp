// Copyright (c) 2025 EngineWire Contributors
// compile_save_system's Play test (keepPlayTest, McpPlayTests::KeepCompiled): an owner that loads on BeginPlay holds,
// in the running game, the values it was placed with. With no slot on disk yet the load finds none and leaves them;
// with autoSave, EndPlay writes them, so every later run loads them back through the schema's migration: the kept test
// is the round trip, run after run. Judged for one owner only (the placed one, or the player's pawn), since every owner
// shares the slot and the last to save wins; and only while Play leaves the saved fields as they were placed.
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/UnrealType.h"

namespace McpSaveSystem {
namespace {
// The field's value as the expect language writes it, or empty for a type it does not compare.
FString Literal(const FProperty &Property, const void *Container) {
  const void *Value = Property.ContainerPtrToValuePtr<void>(Container);
  if (const FNumericProperty *Numeric = CastField<FNumericProperty>(&Property)) {
    if (Numeric->IsEnum()) {
      return FString();
    }
    return Numeric->IsFloatingPoint() ? FString::Printf(TEXT("%.17g"), Numeric->GetFloatingPointPropertyValue(Value))
                                      : FString::Printf(TEXT("%lld"), Numeric->GetSignedIntPropertyValue(Value));
  }
  if (const FBoolProperty *Bool = CastField<FBoolProperty>(&Property)) {
    return Bool->GetPropertyValue(Value) ? TEXT("true") : TEXT("false");
  }
  if (CastField<FStrProperty>(&Property) || CastField<FNameProperty>(&Property)) {
    const FString Text = Export(Property, Container);
    return Text.Contains(TEXT("\"")) || Text.Contains(TEXT("\\")) ? FString() : TEXT("\"") + Text + TEXT("\"");
  }
  return FString();
}
} // namespace

TArray<FString> PlayFacts(UWorld &World, const UClass &Owner, const FSpec &Spec) {
  TArray<FString> Out;
  if (!Owner.IsChildOf(AActor::StaticClass())) {
    return Out; // a Game Instance: no actor of the level to name
  }
  if (!Spec.bAutoLoad || UGameplayStatics::DoesSaveGameExist(Spec.SlotName, Spec.UserIndex)) {
    return Out; // nothing loads, or a slot already holds values this level did not place
  }
  const TArray<FString> Subjects = McpPlayTests::Subjects(World, Owner);
  if (Subjects.Num() != 1 || Subjects[0].Contains(TEXT(" "))) {
    return Out;
  }
  const UObject *Holder = Owner.GetDefaultObject();
  for (TActorIterator<AActor> It(&World, const_cast<UClass *>(&Owner)); It; ++It) {
    Holder = *It;
  }
  for (const FSaveField &Field : Spec.Fields) {
    const FProperty *Property = Owner.FindPropertyByName(*(Field.Source.IsEmpty() ? Field.Name : Field.Source));
    const FString Value = Property ? Literal(*Property, Holder) : FString();
    if (!Value.IsEmpty()) {
      Out.Add(FString::Printf(TEXT("inPlay %s.%s == %s"), *Subjects[0], *Property->GetName(), *Value));
    }
  }
  return Out;
}
} // namespace McpSaveSystem
