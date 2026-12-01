// Copyright (c) 2025 EngineWire Contributors
// What each binding of a digital twin drives: the actor, the component, the setter or property, the kind of value it
// takes, and the property that reads it back.
#include "Domains/Blueprint/Twin/McpTwin.h"

#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "EdGraphSchema_K2.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"

namespace McpTwin {
namespace {
TOptional<EKind> KindOf(const FProperty *Property) {
  if (CastField<FBoolProperty>(Property)) {
    return EKind::Bool;
  }
  if (CastField<FFloatProperty>(Property) || CastField<FDoubleProperty>(Property)) {
    return EKind::Number;
  }
  const FByteProperty *Byte = CastField<FByteProperty>(Property);
  if (CastField<FIntProperty>(Property) || CastField<FInt64Property>(Property) || (Byte && !Byte->Enum)) {
    return EKind::Integer;
  }
  const FStructProperty *Struct = CastField<FStructProperty>(Property);
  if (Struct && Struct->Struct == TBaseStructure<FLinearColor>::Get()) {
    return EKind::Color;
  }
  return {};
}

// A property that holds Kind: the same kind, or an 8-bit colour for a colour.
bool Holds(const FProperty *Property, EKind Kind) {
  const FStructProperty *Struct = CastField<FStructProperty>(Property);
  return Property && (KindOf(Property) == Kind || (Kind == EKind::Color && Struct && Struct->Struct == TBaseStructure<FColor>::Get()));
}

// The setter's value: its first parameter.
FProperty *FirstParameter(UFunction *Function) {
  for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
    if (!It->HasAnyPropertyFlags(CPF_ReturnParm) && (!It->HasAnyPropertyFlags(CPF_OutParm) || It->HasAnyPropertyFlags(CPF_ConstParm))) {
      return *It;
    }
  }
  return nullptr;
}

bool Named(const UObject *Object, const FString &Name) {
  const FString Class = Object->GetClass()->GetName();
  return Object->GetName().Equals(Name, ESearchCase::IgnoreCase) || Class.Equals(Name, ESearchCase::IgnoreCase) ||
         Class.Equals(Name + TEXT("Component"), ESearchCase::IgnoreCase);
}

// Whether Object has the member: a Blueprint-callable instance function that is not deprecated (an actor's deprecated
// forwarder, such as a point light's SetLightColor, gives way to its component's own), or a property Blueprints may
// write.
bool Has(const UObject *Object, const FBinding &Binding) {
  if (Binding.bProperty) {
    const FProperty *Property = FindFProperty<FProperty>(Object->GetClass(), FName(*Binding.Member));
    return Property && Property->HasAnyPropertyFlags(CPF_BlueprintVisible) && !Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly);
  }
  const UFunction *Function = Object->GetClass()->FindFunctionByName(FName(*Binding.Member));
  return Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) && !Function->HasAnyFunctionFlags(FUNC_Static) &&
         !Function->HasMetaData(FBlueprintMetadata::MD_DeprecatedFunction);
}
} // namespace

bool Resolve(UWorld &World, FBinding &Binding, FResolved &Out, FString &OutWhy) {
  AActor *Actor = FindActorByNameInWorldForMcp(&World, Binding.Target, true);
  if (!Actor) {
    OutWhy = FString::Printf(TEXT("No actor named %s"), *Binding.Target);
    return false;
  }
  TArray<UObject *> Candidates;
  if (Binding.Component.IsEmpty()) {
    Candidates.Add(Actor);
  }
  for (UActorComponent *Component : Actor->GetComponents()) {
    if (Component && (Binding.Component.IsEmpty() || Named(Component, Binding.Component))) {
      Candidates.Add(Component);
    }
  }
  for (UObject *Candidate : Candidates) {
    if (Has(Candidate, Binding)) {
      Out.Object = Candidate;
      break;
    }
  }
  if (!Out.Object) {
    OutWhy = FString::Printf(TEXT("%s%s has no %s %s Blueprints can %s"), *Binding.Target,
                             Binding.Component.IsEmpty() ? TEXT(" or its components") : *(TEXT("'s ") + Binding.Component),
                             Binding.bProperty ? TEXT("property") : TEXT("function"), *Binding.Member, Binding.bProperty ? TEXT("write") : TEXT("call"));
    return false;
  }
  UClass *Class = Out.Object->GetClass();
  if (Binding.bProperty) {
    Out.Value = FindFProperty<FProperty>(Class, FName(*Binding.Member));
  } else {
    Out.Setter = Class->FindFunctionByName(FName(*Binding.Member));
    Out.Value = FirstParameter(Out.Setter);
  }
  const TOptional<EKind> Kind = Out.Value ? KindOf(Out.Value) : TOptional<EKind>();
  if (!Kind.IsSet()) {
    OutWhy = FString::Printf(TEXT("%s.%s takes no number, integer, bool or linear colour"), *Class->GetName(), *Binding.Member);
    return false;
  }
  Binding.Kind = Kind.GetValue();
  // What holds the value afterwards: the property itself; for a setter the one named, else the one its name says.
  TArray<FString> Names;
  if (Binding.bProperty) {
    Names.Add(Binding.Member);
  } else if (!Binding.ReadBack.IsEmpty()) {
    Names.Add(Binding.ReadBack);
  } else {
    const FString Stem = Binding.Member.StartsWith(TEXT("Set")) ? Binding.Member.Mid(3) : Binding.Member;
    FString Param = Out.Value->GetName();
    Param.RemoveFromStart(TEXT("b"));
    Param.RemoveFromStart(TEXT("New"));
    Names = {Stem, TEXT("b") + Stem, Param, TEXT("b") + Param};
  }
  for (const FString &Name : Names) {
    FProperty *Property = FindFProperty<FProperty>(Class, FName(*Name));
    if (Holds(Property, Binding.Kind)) {
      Out.ReadBack = Property;
      Binding.ReadBack = Name;
      break;
    }
  }
  if (!Out.ReadBack && !Binding.ReadBack.IsEmpty()) {
    OutWhy = FString::Printf(TEXT("%s has no %s that holds what %s sets"), *Class->GetName(), *Binding.ReadBack, *Binding.Member);
    return false;
  }
  return true;
}
} // namespace McpTwin
