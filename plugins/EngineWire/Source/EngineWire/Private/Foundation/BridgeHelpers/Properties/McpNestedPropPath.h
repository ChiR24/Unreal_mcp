#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "Foundation/BridgeHelpers/Properties/McpComponentNames.h"
#include "Foundation/BridgeHelpers/Security/McpSafeReflectionTarget.h"
#include "UObject/UnrealType.h"

// Up to 8 property names of Scope sharing a word (3+ letters, split at capitals) with Wanted, so a
// miss names what the caller probably meant ("FadeAmount" finds OnAudioFadeChangeEvent); empty
// when nothing shares one. A miss used to say only "not found in scope". A shared word counts by
// how rare it is in Scope, so "LifeTime" lists InitialLifeSpan before the many ...Time properties.
static inline FString McpSimilarPropertyNames(const UStruct *Scope, const FString &Wanted) {
  TArray<FString> Words;
  FString Word;
  for (const TCHAR Char : Wanted + TEXT(" ")) {
    const bool bBreak = FChar::IsUpper(Char) || !FChar::IsAlnum(Char);
    if (bBreak && Word.Len() >= 3) {
      Words.Add(Word);
    }
    if (bBreak) {
      Word.Reset();
    }
    if (FChar::IsAlnum(Char)) {
      Word.AppendChar(Char);
    }
  }
  TArray<FString> Names;
  for (TFieldIterator<FProperty> It(Scope); It; ++It) {
    Names.Add(It->GetName());
  }
  TArray<int32> Holders;
  for (const FString &Each : Words) {
    Holders.Add(Names.FilterByPredicate([&Each](const FString &Name) { return Name.Contains(Each); }).Num());
  }
  TArray<TPair<double, FString>> Scored;
  for (const FString &Name : Names) {
    double Score = 0.0;
    for (int32 Index = 0; Index < Words.Num(); ++Index) {
      Score += Name.Contains(Words[Index]) ? 1.0 / Holders[Index] : 0.0;
    }
    if (Score > 0.0) {
      Scored.Emplace(Score, Name);
    }
  }
  Scored.StableSort([](const TPair<double, FString> &A, const TPair<double, FString> &B) { return A.Key > B.Key; });
  TArray<FString> Similar;
  for (int32 Index = 0; Index < FMath::Min(8, Scored.Num()); ++Index) {
    Similar.Add(Scored[Index].Value);
  }
  return FString::Join(Similar, TEXT(", "));
}

// A deprecated property is registered under its old name (UHT strips _DEPRECATED) only so old assets still load;
// the engine no longer reads it, so a write answered success and changed nothing (a Niagara mesh renderer's
// PivotOffset, which moved into each Meshes entry). The refusal names where a member of that name lives now.
static inline FString McpDeprecatedPropertyError(const UStruct *Scope, const FProperty *Property) {
  TArray<FString> Homes;
  for (TFieldIterator<FProperty> It(Scope); It; ++It) {
    const FArrayProperty *Array = CastField<FArrayProperty>(*It);
    const FStructProperty *Inner = CastField<FStructProperty>(Array ? Array->Inner : *It);
    if (*It != Property && Inner && Inner->Struct && FindFProperty<FProperty>(Inner->Struct, Property->GetFName())) {
      Homes.Add(Array ? FString::Printf(TEXT("%s (an array: write it whole, each entry with its own %s)"), *It->GetName(), *Property->GetName())
                      : It->GetName() + TEXT(".") + Property->GetName());
    }
  }
  return FString::Printf(TEXT("'%s' is a deprecated property of %s: the engine keeps it only to load old assets and no longer reads it, so a write would change nothing%s"),
                         *Property->GetName(), *Scope->GetName(), Homes.IsEmpty() ? TEXT("") : *(TEXT("; it lives on as ") + FString::Join(Homes, TEXT(", "))));
}

// The property a segment of a path names. The details panel shows a bool without its b prefix (Simulate Physics is
// bSimulatePhysics), and a few engine bools carry none, so on the last segment a b is added, or one added by habit is dropped
// (bCastShadow is CastShadow).
static inline FProperty *McpNamedProperty(const UStruct *Scope, const FString &Name, bool bLast) {
  FProperty *Found = FindFProperty<FProperty>(Scope, FName(*Name));
  if (!Found && bLast) {
    Found = CastField<FBoolProperty>(FindFProperty<FProperty>(Scope, FName(*(TEXT("b") + Name))));
    if (!Found && Name.Len() > 1 && Name[0] == TEXT('b') && FChar::IsUpper(Name[1])) {
      Found = CastField<FBoolProperty>(FindFProperty<FProperty>(Scope, FName(*Name.RightChop(1))));
    }
  }
  return Found;
}

static inline FProperty *ResolveNestedPropertyPath(UObject *RootObject,
                                                   const FString &PropertyPath,
                                                   void *&OutContainerPtr,
                                                   FString &OutError) {
  OutError.Empty();
  OutContainerPtr = nullptr;

  if (!RootObject) {
    OutError = TEXT("Root object is null");
    return nullptr;
  }

  if (PropertyPath.IsEmpty()) {
    OutError = TEXT("Property path is empty");
    return nullptr;
  }

  TArray<FString> PathSegments;
  PropertyPath.ParseIntoArray(PathSegments, TEXT("."), true);
  if (PathSegments.Num() == 0) {
    OutError = TEXT("Invalid property path format");
    return nullptr;
  }

  UStruct *CurrentTypeScope = RootObject->GetClass();
  void *CurrentContainer = RootObject;
  UObject *CurrentObject = RootObject; // null while the walk is inside a struct
  FProperty *CurrentProperty = nullptr;

  for (int32 Index = 0; Index < PathSegments.Num(); ++Index) {
    const FString &Segment = PathSegments[Index];
    const bool bIsLastSegment = Index == PathSegments.Num() - 1;

    CurrentProperty = McpNamedProperty(CurrentTypeScope, Segment, bIsLastSegment);
    if (CurrentProperty && CurrentProperty->HasAnyPropertyFlags(CPF_Deprecated)) {
      OutError = McpDeprecatedPropertyError(CurrentTypeScope, CurrentProperty);
      return nullptr;
    }
    // An actor's instance components (placed in the level, or added by AddInstanceComponent) have no property
    // behind them, so a middle segment may name one: by the name a create call reported, or by its class.
    AActor *Actor = !CurrentProperty && !bIsLastSegment ? Cast<AActor>(CurrentObject) : nullptr;
    if (UActorComponent *Part = McpFindComponentExactly(Actor, Segment)) {
      CurrentObject = Part;
      CurrentContainer = Part;
      CurrentTypeScope = Part->GetClass();
      continue;
    }
    // A path from the actor ("PointLightComponent.Intensity") given to one of its components: a first segment naming
    // that component itself is dropped; one naming another of the actor's components is refused by name.
    UActorComponent *Component = !CurrentProperty && !bIsLastSegment && Index == 0 ? Cast<UActorComponent>(CurrentObject) : nullptr;
    UActorComponent *Named = Component ? McpFindComponentExactly(Component->GetOwner(), Segment) : nullptr;
    if (Named == Component && Named) {
      continue;
    }
    if (Named) {
      FString Rest;
      PropertyPath.Split(TEXT("."), nullptr, &Rest);
      OutError = FString::Printf(TEXT("'%s' is %s's component %s (%s), not a property of %s: set %s on that component "
                                      "(componentName %s)"),
                                 *Segment, *Component->GetOwner()->GetActorNameOrLabel(), *Named->GetName(),
                                 *Named->GetClass()->GetName(), *Component->GetName(), *Rest, *Segment);
      return nullptr;
    }
    if (!CurrentProperty) {
      const FString Similar = McpSimilarPropertyNames(CurrentTypeScope, Segment);
      OutError = FString::Printf(
          TEXT("Property '%s' not found in scope '%s' (segment %d of %d)%s%s"),
          *Segment, *CurrentTypeScope->GetName(), Index + 1,
          PathSegments.Num(), Similar.IsEmpty() ? TEXT("") : *(TEXT("; similar: ") + Similar),
          Actor && !Actor->IsTemplate() ? *(TEXT("; its components: ") + McpListComponents(Actor)) : TEXT(""));
      return nullptr;
    }

    if (bIsLastSegment) {
      OutContainerPtr = CurrentContainer;
      return CurrentProperty;
    }

    if (FObjectProperty *ObjectProperty =
            CastField<FObjectProperty>(CurrentProperty)) {
      UObject *NextObject =
          ObjectProperty->GetObjectPropertyValue_InContainer(CurrentContainer);
      if (!NextObject) {
        OutError = FString::Printf(
            TEXT("Object property '%s' is null (segment %d of %d)"), *Segment,
            Index + 1, PathSegments.Num());
        return nullptr;
      }
      // The root was checked before the walk; a reference can lead anywhere, so each object it enters is checked
      // too: a /Script settings CDO (bRequireCapabilityToken, the tokens) is never reachable this way, nor a
      // package outside a path-restricted caller's prefixes.
      if (!McpSafeReflectionTarget::IsAddressable(NextObject)) {
        OutError = FString::Printf(
            TEXT("Object property '%s' references %s, which the property walk may not enter (segment %d of %d)"),
            *Segment, *NextObject->GetPathName(), Index + 1, PathSegments.Num());
        return nullptr;
      }
      CurrentContainer = NextObject;
      CurrentObject = NextObject;
      CurrentTypeScope = NextObject->GetClass();
    } else if (FStructProperty *StructProperty =
                   CastField<FStructProperty>(CurrentProperty)) {
      CurrentContainer =
          StructProperty->ContainerPtrToValuePtr<void>(CurrentContainer);
      CurrentObject = nullptr;
      CurrentTypeScope = StructProperty->Struct;
    } else {
      OutError = FString::Printf(
          TEXT("Cannot traverse into property '%s' of type '%s'"), *Segment,
          *CurrentProperty->GetClass()->GetName());
      return nullptr;
    }
  }

  OutError = TEXT("Unexpected end of property path resolution");
  return nullptr;
}

// Appends the dotted path of every struct member named Name below Scope, at any
// depth. Only by-value structs are walked: they cannot contain themselves, and
// following object references would reach unrelated objects.
static inline void McpCollectNestedMemberPaths(const UStruct *Scope, const FName Name,
                                               const FString &Prefix, TArray<FString> &Out) {
  for (TFieldIterator<FStructProperty> It(Scope); It; ++It) {
    if (!It->Struct) {
      continue;
    }
    const FString Path = Prefix + It->GetName() + TEXT(".");
    if (const FProperty *Member = FindFProperty<FProperty>(It->Struct, Name)) {
      Out.Add(Path + Member->GetName());
    }
    McpCollectNestedMemberPaths(It->Struct, Name, Path, Out);
  }
}

/**
 * The one resolver the property get and set actions share (component, SCS
 * template and object properties). A dotted path walks structs and object
 * references to any depth (BodyInstance.CollisionEnabled,
 * LightmassSettings.bShadowIndirectOnly). A bare name that is not a property of
 * the object itself is looked for among its struct members at any depth and
 * resolves when exactly one carries it; several matches are an error naming
 * them. OutResolvedPath is the full path that resolved.
 */
static inline FProperty *McpResolvePropertyPath(UObject *RootObject, const FString &PropertyPath,
                                                void *&OutContainerPtr, FString &OutResolvedPath,
                                                FString &OutError) {
  OutResolvedPath = PropertyPath;
  FProperty *Property = ResolveNestedPropertyPath(RootObject, PropertyPath, OutContainerPtr, OutError);
  if (Property || !RootObject || PropertyPath.IsEmpty()) {
    return Property;
  }
  // Behind a part it is looked for in that part: StaticMeshComponent.CollisionProfileName.
  const UObject *Holder = RootObject;
  FString Part, Name = PropertyPath;
  if (PropertyPath.Split(TEXT("."), &Part, &Name, ESearchCase::CaseSensitive, ESearchDir::FromEnd)) {
    void *PartContainer = nullptr;
    FString Unsaid;
    const FObjectPropertyBase *Held = CastField<FObjectPropertyBase>(ResolveNestedPropertyPath(RootObject, Part, PartContainer, Unsaid));
    Holder = Held && PartContainer ? Held->GetObjectPropertyValue_InContainer(PartContainer) : McpFindComponentExactly(Cast<AActor>(RootObject), Part);
    Part += TEXT(".");
  }
  TArray<FString> Candidates;
  if (Holder) {
    McpCollectNestedMemberPaths(Holder->GetClass(), FName(*Name), FString(), Candidates);
    if (Candidates.IsEmpty()) {
      McpCollectNestedMemberPaths(Holder->GetClass(), FName(*(TEXT("b") + Name)), FString(), Candidates);
    }
  }
  if (Candidates.Num() == 1) {
    OutResolvedPath = Part + Candidates[0];
    return ResolveNestedPropertyPath(RootObject, OutResolvedPath, OutContainerPtr, OutError);
  }
  if (Candidates.Num() > 1) {
    OutError = FString::Printf(TEXT("'%s' matches several nested properties; name the full path, one of: %s"),
                               *PropertyPath, *FString::Join(Candidates, TEXT(", ")));
  }
  return nullptr;
}
