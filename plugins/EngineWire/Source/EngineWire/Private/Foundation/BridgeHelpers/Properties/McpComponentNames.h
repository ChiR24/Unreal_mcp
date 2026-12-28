#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPActorBinding.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"

// The names a component goes by. Its object name (LightComponent0) is the one the outliner shows; the actor's
// property that holds it (PointLightComponent on a PointLight) is the one C++, Blueprints and the engine's docs use,
// so it is the one a model reaches for; its class names it too when the actor has only one of that class. A lookup by
// object name alone refused "PointLightComponent" on every PointLight and named nothing the caller could use instead.

// The actor's object property that holds Component, or NAME_None.
static inline FName McpComponentPropertyName(const AActor *Actor, const UActorComponent *Component) {
  for (TFieldIterator<FObjectProperty> It(Actor ? Actor->GetClass() : nullptr); Actor && Component && It; ++It) {
    if (It->GetObjectPropertyValue_InContainer(Actor) == Component) {
      return It->GetFName();
    }
  }
  return NAME_None;
}

// The component Name names exactly: its object name or path (or a path ending in ".Name" / ":Name"), the actor's
// property that holds it (McpFindActorComponent), or its class when the actor has one component of that class, with
// the number the engine gives most parts or without (a fog's HeightFogComponent0 is an ExponentialHeightFogComponent,
// so ExponentialHeightFogComponent0 is meant for it). Null when none does.
static inline UActorComponent *McpFindComponentExactly(AActor *Actor, const FString &Name) {
  if (!Actor || Name.IsEmpty()) {
    return nullptr;
  }
  const ESearchCase::Type Ci = ESearchCase::IgnoreCase;
  TArray<UActorComponent *> Components;
  Actor->GetComponents(Components);
  FString Unnumbered = Name;
  while (Unnumbered.Len() > 1 && (FChar::IsDigit(Unnumbered[Unnumbered.Len() - 1]) || Unnumbered.EndsWith(TEXT("_")))) {
    Unnumbered.LeftChopInline(1);
  }
  UActorComponent *OfClass = nullptr;
  int32 OfClassCount = 0;
  for (UActorComponent *Component : Components) {
    const FString Path = Component ? Component->GetPathName() : FString();
    const int32 Sep = Path.Len() - Name.Len() - 1;
    if (Component && (Path.Equals(Name, Ci) ||
                      (Sep >= 0 && Path.EndsWith(Name, Ci) && (Path[Sep] == TEXT('.') || Path[Sep] == TEXT(':'))))) {
      return Component;
    }
    if (Component && (Component->GetClass()->GetName().Equals(Name, Ci) || Component->GetClass()->GetName().Equals(Unnumbered, Ci))) {
      OfClass = Component;
      ++OfClassCount;
    }
  }
  if (UActorComponent *Held = McpFindActorComponent(Actor, Name, UActorComponent::StaticClass())) {
    return Held;
  }
  return OfClassCount == 1 ? OfClass : nullptr;
}

// "LightComponent0 (PointLightComponent, property PointLightComponent), ..." for a refusal, so the caller can pick one.
static inline FString McpListComponents(const AActor *Actor) {
  TArray<UActorComponent *> Components;
  if (Actor) {
    Actor->GetComponents(Components);
  }
  TArray<FString> Rows;
  for (const UActorComponent *Component : Components) {
    const FName Held = Component ? McpComponentPropertyName(Actor, Component) : NAME_None;
    if (!Component) {
      continue;
    }
    const bool bOwnName = Held.IsNone() || Held.ToString().Equals(Component->GetName(), ESearchCase::IgnoreCase);
    Rows.Add(FString::Printf(TEXT("%s (%s%s%s)"), *Component->GetName(), *Component->GetClass()->GetName(),
                             bOwnName ? TEXT("") : TEXT(", property "), bOwnName ? TEXT("") : *Held.ToString()));
  }
  constexpr int32 Most = 20;
  const int32 More = Rows.Num() - Most;
  if (More > 0) {
    Rows.SetNum(Most);
    Rows.Add(FString::Printf(TEXT("and %d more"), More));
  }
  return Rows.Num() > 0 ? FString::Join(Rows, TEXT(", ")) : FString(TEXT("no components"));
}

// The refusal for a component name that names none of Actor's, listing the ones it has.
static inline FString McpNoComponentMessage(const AActor *Actor, const FString &Name) {
  return FString::Printf(TEXT("%s has no component %s; its components: %s"),
                         Actor ? *Actor->GetActorNameOrLabel() : TEXT("the actor"), *Name, *McpListComponents(Actor));
}
