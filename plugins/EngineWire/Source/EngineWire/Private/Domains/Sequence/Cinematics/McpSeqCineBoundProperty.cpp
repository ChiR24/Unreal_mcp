#include "Domains/Sequence/Cinematics/McpSeqCine.h"

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "MovieScenePossessable.h"
#include "UObject/UnrealType.h"

// Where a property track of a binding goes. The engine's property path steps through structs and arrays only: a path
// such as "RootComponent.Intensity" on an actor's binding resolves to the RootComponent pointer itself, and at play the
// keyed float was written over that pointer (the next transform evaluation of the actor then crashed). A component's
// property is keyed on the component's own binding under the actor's, as Sequencer binds a component.

namespace McpSequenceCinematics {
namespace {
// What the binding stands for: its object in the editor level, else its class default or spawnable template.
UObject *BoundObjectOrTemplate(ULevelSequence &Sequence, const FGuid &Guid) {
  UMovieScene *MovieScene = Sequence.GetMovieScene();
  const FMovieScenePossessable *Possessable = MovieScene->FindPossessable(Guid);
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (World && Possessable && !Possessable->GetParent().IsValid()) {
    TArray<UObject *, TInlineAllocator<1>> Found;
    LocateBindingObjects(&Sequence, Guid, World, Found);
    if (Found.Num() > 0) {
      return Found[0];
    }
  }
  return GetBindingTemplate(MovieScene, Guid);
}

// The component the path's first segment names on Actor (a component property, or an instance component by its
// name), with the rest of the path in OutRest; null when the first segment is no component.
UActorComponent *LeadingComponent(AActor &Actor, const FString &Path, FString &OutRest) {
  FString Head;
  if (!Path.Split(TEXT("."), &Head, &OutRest)) {
    return nullptr;
  }
  if (const FObjectPropertyBase *Property = FindFProperty<FObjectPropertyBase>(Actor.GetClass(), FName(*Head))) {
    return Cast<UActorComponent>(Property->GetObjectPropertyValue_InContainer(&Actor));
  }
  TArray<UActorComponent *> Components;
  Actor.GetComponents(Components);
  UActorComponent *const *Named = Components.FindByPredicate([&Head](const UActorComponent *Each) {
    return Each && Each->GetName().Equals(Head, ESearchCase::IgnoreCase);
  });
  return Named ? *Named : nullptr;
}

// The first segment of Path, from Scope, that steps into an object; empty when the path stays in structs.
FString ObjectStep(const UStruct *Scope, const FString &Path) {
  TArray<FString> Segments;
  Path.ParseIntoArray(Segments, TEXT("."), true);
  for (int32 Index = 0; Scope && Index + 1 < Segments.Num(); ++Index) {
    const FProperty *Property = FindFProperty<FProperty>(Scope, FName(*Segments[Index]));
    if (CastField<FObjectPropertyBase>(Property)) {
      return Segments[Index];
    }
    const FStructProperty *Struct = CastField<FStructProperty>(Property);
    Scope = Struct ? Struct->Struct : nullptr;
  }
  return FString();
}
} // namespace

FProperty *ResolveBoundProperty(ULevelSequence *Sequence, const FGuid &Guid, FString &InOutPath, FGuid &OutGuid,
                                FNewBinding &OutMade, FString &OutError) {
  OutGuid = Guid;
  UObject *Bound = Sequence && Sequence->GetMovieScene() ? BoundObjectOrTemplate(*Sequence, Guid) : nullptr;
  if (!Bound) {
    OutError = TEXT("Binding has no resolvable object template");
    return nullptr;
  }
  AActor *Actor = Cast<AActor>(Bound);
  FString Rest;
  UActorComponent *Component = Actor ? LeadingComponent(*Actor, InOutPath, Rest) : nullptr;
  FString Path = Component ? Rest : InOutPath;
  void *Container = nullptr;
  FProperty *Property = ResolveNestedPropertyPath(Component ? static_cast<UObject *>(Component) : Bound, Path, Container, OutError);
  // A property the actor lacks and its root component has (RelativeScale3D, a light's Intensity, ...) is the root's.
  USceneComponent *Root = !Property && !Component && Actor ? Actor->GetRootComponent() : nullptr;
  FString RootError;
  if (Root && (Property = ResolveNestedPropertyPath(Root, Path, Container, RootError)) != nullptr) {
    Component = Root;
    OutError.Empty();
  }
  if (!Property) {
    return nullptr;
  }
  const FString Step = ObjectStep((Component ? static_cast<UObject *>(Component) : Bound)->GetClass(), Path);
  if (!Step.IsEmpty()) {
    OutError = FString::Printf(TEXT("the path steps into the object '%s', which a sequence's property track cannot reach "
                                    "(it would write over the pointer): bind that object and key its own property"),
                               *Step);
    return nullptr;
  }
  // The last segment as the property is named: the resolver takes a bool without its b (Hidden for bHidden), which the
  // track's own path lookup does not.
  int32 Dot = INDEX_NONE;
  InOutPath = Path.FindLastChar(TEXT('.'), Dot) ? Path.Left(Dot + 1) + Property->GetName() : Property->GetName();
  if (!Component) {
    return Property;
  }
  UMovieScene *MovieScene = Sequence->GetMovieScene();
  for (int32 Index = 0; Index < MovieScene->GetPossessableCount(); ++Index) {
    const FMovieScenePossessable &Possessable = MovieScene->GetPossessable(Index);
    if (Possessable.GetParent() == Guid && Possessable.GetName() == Component->GetName()) {
      OutGuid = Possessable.GetGuid();
      return Property;
    }
  }
  OutGuid = BindComponentUnderActor(Sequence, Guid, Component, Actor);
  if (!OutGuid.IsValid()) {
    OutError = FString::Printf(TEXT("its component %s could not be bound under the actor"), *Component->GetName());
    return nullptr;
  }
  OutMade.Sequence = Sequence;
  OutMade.Guid = OutGuid;
  return Property;
}
} // namespace McpSequenceCinematics
