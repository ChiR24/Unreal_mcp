// McpMotionRun.cpp — see header.
#include "Domains/ControlActor/Motion/McpMotionRun.h"

#include "Domains/ControlActor/Motion/McpMotionJudge.h"
#include "Foundation/Reflection/McpPropertyReflection.h"

namespace {
constexpr int32 McpMaxWatchedActors = 4;

// Whether a struct is the engine's gameplay attribute (FGameplayAttributeData or one derived from it), told by name:
// nothing here links the Gameplay Abilities plugin, which a project may not have on.
bool McpIsAttributeData(const UStruct *Struct) {
  static const FName AttributeData(TEXT("GameplayAttributeData"));
  for (; Struct; Struct = Struct->GetSuperStruct()) {
    if (Struct->GetFName() == AttributeData) {
      return true;
    }
  }
  return false;
}

// The attribute set that holds a gameplay attribute of the actor's ability system, named by the attribute ("Health") or
// by its set and itself ("AS_Hero.Health", the set by its class name, with or without a Blueprint class's _C). The
// sets are the ones the system has spawned (its SpawnedAttributes), so a set the actor holds in no property of its own
// is found too. Null when no component holds such an attribute.
UObject *McpFindAttributeOwner(AActor *Actor, const FString &Wanted, FName &OutAttribute) {
  FString SetName, AttributeName = Wanted;
  Wanted.Split(TEXT("."), &SetName, &AttributeName);
  TInlineComponentArray<UActorComponent *> Components;
  Actor->GetComponents(Components);
  for (UActorComponent *Component : Components) {
    const FArrayProperty *Sets = FindFProperty<FArrayProperty>(Component->GetClass(), TEXT("SpawnedAttributes"));
    const FObjectPropertyBase *Inner = Sets ? CastField<FObjectPropertyBase>(Sets->Inner) : nullptr;
    if (!Inner) {
      continue;
    }
    FScriptArrayHelper Held(Sets, Sets->ContainerPtrToValuePtr<void>(Component));
    for (int32 At = 0; At < Held.Num(); ++At) {
      UObject *Set = Inner->GetObjectPropertyValue(Held.GetRawPtr(At));
      FString ClassName = Set ? Set->GetClass()->GetName() : FString();
      const bool bNamed = SetName.IsEmpty() || ClassName.Equals(SetName, ESearchCase::IgnoreCase) ||
                          (ClassName.RemoveFromEnd(TEXT("_C")) && ClassName.Equals(SetName, ESearchCase::IgnoreCase));
      const FStructProperty *Attribute = Set && bNamed ? FindFProperty<FStructProperty>(Set->GetClass(), FName(*AttributeName)) : nullptr;
      if (Attribute && McpIsAttributeData(Attribute->Struct) && McpSafeReflectionTarget::IsAddressable(Set)) {
        OutAttribute = Attribute->GetFName();
        return Set;
      }
    }
  }
  return nullptr;
}

// A gameplay attribute's current value: a number, which a judge clause and a start trigger can compare. Unset for any
// other property.
TOptional<float> McpAttributeCurrent(UObject *Owner, FProperty *Property) {
  const FStructProperty *Data = CastField<FStructProperty>(Property);
  const FFloatProperty *Current = Data && McpIsAttributeData(Data->Struct) ? FindFProperty<FFloatProperty>(Data->Struct, TEXT("CurrentValue")) : nullptr;
  return Current ? TOptional<float>(Current->GetPropertyValue_InContainer(Data->ContainerPtrToValuePtr<void>(Owner))) : TOptional<float>();
}

// Each property's value as JSON, by the name it was asked by.
TSharedPtr<FJsonObject> McpMotionPropertyValues(const TArray<FMcpMotionProperty> &Properties) {
  TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
  for (const FMcpMotionProperty &Watched : Properties) {
    UObject *Owner = Watched.Owner.Get();
    if (FProperty *Property = Owner ? Owner->GetClass()->FindPropertyByName(Watched.Property) : nullptr) {
      const TOptional<float> Current = McpAttributeCurrent(Owner, Property);
      if (Current.IsSet()) {
        Values->SetNumberField(Watched.Label, Current.GetValue());
      } else {
        Values->SetField(Watched.Label, McpPropertyReflection::ExportPropertyToJsonValueOrText(Owner, Property));
      }
    }
  }
  return Values;
}

// watch: each other actor's location and rotation (and its properties) beside the sample; one that is gone is left out.
void McpSampleMotionWatched(const FMcpMotionRun &Run, FJsonObject &Sample) {
  if (Run.Watched.Num() == 0) {
    return;
  }
  TSharedPtr<FJsonObject> Watched = MakeShared<FJsonObject>();
  for (const FMcpMotionWatched &Other : Run.Watched) {
    const AActor *Actor = Other.Actor.Get();
    if (!IsValid(Actor)) {
      continue;
    }
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(Actor->GetActorLocation()));
    const FRotator Turn = Actor->GetActorRotation(); // in every sample, so judge can read "<actor>.rotation.yaw"
    Entry->SetArrayField(TEXT("rotation"), McpHandlerUtils::RoundedVectorToJsonArray(FVector(Turn.Pitch, Turn.Yaw, Turn.Roll)));
    if (Other.Properties.Num() > 0) {
      Entry->SetObjectField(TEXT("properties"), McpMotionPropertyValues(Other.Properties));
    }
    Watched->SetObjectField(Other.Name, Entry);
  }
  Sample.SetObjectField(TEXT("watched"), Watched);
}
} // namespace

void McpTakeMotionSample(FMcpMotionRun &Run, AActor *Actor, double GameTime) {
  const FVector Location = Actor->GetActorLocation();
  TSharedPtr<FJsonObject> Sample = MakeShared<FJsonObject>();
  Sample->SetNumberField(TEXT("t"), McpRoundTo(GameTime - Run.StartGame, 1000.0));
  Sample->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(Location));
  // GetVelocity reads a movement component or a physics body, so an actor moved by setting its location (a scripted
  // cart, a tweened platform) read as standing still while it crossed 570 cm/s; it takes what its positions show.
  const FVector Moved = Run.Samples.Num() > 0 && GameTime > Run.LastSampleGame ? (Location - Run.Last) / (GameTime - Run.LastSampleGame) : FVector::ZeroVector;
  Sample->SetArrayField(TEXT("velocity"), McpHandlerUtils::RoundedVectorToJsonArray(Actor->GetVelocity().IsNearlyZero() ? Moved : Actor->GetVelocity()));
  // A floating hull's roll or a turning pawn's heading was unreadable over time. The rotation rides on the first
  // sample and on each one where it moved, so an actor that never turns adds nothing.
  const FRotator Rotation = Actor->GetActorRotation();
  if (!Run.LastRotation.IsSet() || !Rotation.Equals(Run.LastRotation.GetValue(), 0.05)) {
    Sample->SetArrayField(TEXT("rotation"), McpHandlerUtils::RoundedVectorToJsonArray(FVector(Rotation.Pitch, Rotation.Yaw, Rotation.Roll)));
    Run.LastRotation = Rotation;
  }
  if (Run.Properties.Num() > 0) {
    Sample->SetObjectField(TEXT("properties"), McpMotionPropertyValues(Run.Properties));
  }
  if (Run.Samples.Num() == 0) {
    Run.First = Location;
  }
  Run.Last = Location;
  Run.LastSampleGame = GameTime;
  Run.Extent += Location;
  McpSampleMotionPoints(Run.Points, Actor, *Sample, GameTime);
  McpSampleMotionFeel(Run.Feel, Actor, GameTime - Run.StartGame);
  McpSampleMotionOverlaps(Run.Overlaps, Actor, *Sample);
  McpSampleMotionWatched(Run, *Sample);
  McpSampleMotionPicture(Run, *Actor, *Sample, GameTime);
  Run.Samples.Add(MakeShared<FJsonValueObject>(Sample));
}

TSharedPtr<FJsonObject> McpMotionResult(const FMcpMotionRun &Run, const FString &ActorName, const FString &Ended) {
  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetStringField(TEXT("actorName"), ActorName);
  Data->SetArrayField(TEXT("samples"), Run.Samples);
  Data->SetNumberField(TEXT("sampleCount"), Run.Samples.Num());
  Data->SetNumberField(TEXT("gameSeconds"), McpRoundTo(Run.LastGame - Run.StartGame, 1000.0));
  Data->SetNumberField(TEXT("realSeconds"), McpRoundTo(FPlatformTime::Seconds() - Run.StartReal, 100.0));
  Data->SetStringField(TEXT("endedBecause"), Ended);
  if (Run.Samples.Num() > 0) {
    Data->SetArrayField(TEXT("start"), McpHandlerUtils::RoundedVectorToJsonArray(Run.First));
    Data->SetArrayField(TEXT("end"), McpHandlerUtils::RoundedVectorToJsonArray(Run.Last));
    Data->SetArrayField(TEXT("min"), McpHandlerUtils::RoundedVectorToJsonArray(Run.Extent.Min));
    Data->SetArrayField(TEXT("max"), McpHandlerUtils::RoundedVectorToJsonArray(Run.Extent.Max));
  }
  if (Run.Missing.Num() > 0) {
    Data->SetArrayField(TEXT("missingProperties"), Run.Missing);
  }
  McpAddMotionPointStats(Run.Points, *Data);
  McpAddMotionFeel(Run.Feel, Run.Inputs, *Data);
  McpAddMotionOverlapResult(Run.Overlaps, *Data);
  if (Run.LastInPicture >= 0.0) {
    Data->SetArrayField(TEXT("leftPicture"), Run.LeftPicture);
  }
  McpMotionJudge::AddTo(Run.Judge, Run.Samples, Ended, *Data);
  if (Run.Inputs.Num() > 0) {
    Data->SetArrayField(TEXT("inputsApplied"), McpMotionInputsJson(Run.Inputs));
  }
  if (Run.Calls.Num() > 0) {
    Data->SetArrayField(TEXT("callsApplied"), McpMotionCallsJson(Run.Calls));
  }
  if (Run.Waited >= 0.0) {
    Data->SetNumberField(TEXT("waitedSeconds"), McpRoundTo(Run.Waited, 1000.0));
  }
  if (Run.Hold.bWindowRestored) {
    Data->SetBoolField(TEXT("windowRestored"), true);
  }
  return Data;
}

bool McpMotionValueText(AActor *Actor, const FString &Name, FString &OutValue) {
  UObject *Owner = nullptr;
  FName Attribute;
  FProperty *Property = McpResolveActorPropertyPath(Actor, Name, Owner);
  if (!Property && (Owner = McpFindAttributeOwner(Actor, Name, Attribute)) != nullptr) {
    Property = Owner->GetClass()->FindPropertyByName(Attribute);
  }
  if (!Property) {
    return false;
  }
  const TOptional<float> Current = McpAttributeCurrent(Owner, Property);
  OutValue = Current.IsSet() ? FString::SanitizeFloat(Current.GetValue()) : McpPropertyReflection::GetPropertyValueAsString(Owner, Property);
  return true;
}

void McpResolveMotionProperties(AActor *Actor, const TArray<TSharedPtr<FJsonValue>> *Names, TArray<FMcpMotionProperty> &Out,
                                TArray<TSharedPtr<FJsonValue>> &Missing) {
  if (!Names) {
    return;
  }
  for (const TSharedPtr<FJsonValue> &Name : *Names) {
    FString Wanted;
    if (!Name.IsValid() || !Name->TryGetString(Wanted) || Wanted.IsEmpty()) {
      continue;
    }
    UObject *Owner = nullptr;
    FName Attribute;
    if (FProperty *Property = McpResolveActorPropertyPath(Actor, Wanted, Owner)) {
      Out.Add({Wanted, Owner, Property->GetFName()});
    } else if (UObject *Set = McpFindAttributeOwner(Actor, Wanted, Attribute)) {
      Out.Add({Wanted, Set, Attribute});
    } else {
      Missing.Add(MakeShared<FJsonValueString>(Wanted));
    }
  }
}

bool McpParseMotionWatch(const TSharedPtr<FJsonObject> &Payload, TFunctionRef<AActor *(const FString &)> Find, FMcpMotionRun &Run,
                         FString &Error) {
  const TArray<TSharedPtr<FJsonValue>> *Entries = nullptr;
  if (!Payload.IsValid() || !Payload->TryGetArrayField(TEXT("watch"), Entries) || !Entries) {
    return true;
  }
  if (Entries->Num() > McpMaxWatchedActors) {
    Error = FString::Printf(TEXT("watch takes at most %d actors."), McpMaxWatchedActors);
    return false;
  }
  for (const TSharedPtr<FJsonValue> &Value : *Entries) {
    const TSharedPtr<FJsonObject> *Entry = nullptr;
    FMcpMotionWatched Other;
    if (!Value.IsValid() || !Value->TryGetObject(Entry) || !Entry || !(*Entry)->TryGetStringField(TEXT("actorName"), Other.Name)) {
      Error = TEXT("each watch entry is {actorName, propertyNames?}.");
      return false;
    }
    AActor *Actor = Find(Other.Name);
    if (!IsValid(Actor)) {
      Error = FString::Printf(TEXT("watch: no actor named %s in the running game."), *Other.Name);
      return false;
    }
    Other.Actor = Actor;
    const TArray<TSharedPtr<FJsonValue>> *Names = nullptr;
    (*Entry)->TryGetArrayField(TEXT("propertyNames"), Names);
    TArray<TSharedPtr<FJsonValue>> Missing;
    McpResolveMotionProperties(Actor, Names, Other.Properties, Missing);
    for (const TSharedPtr<FJsonValue> &Name : Missing) {
      Run.Missing.Add(MakeShared<FJsonValueString>(Other.Name + TEXT(".") + Name->AsString()));
    }
    Run.Watched.Add(MoveTemp(Other));
  }
  return true;
}
