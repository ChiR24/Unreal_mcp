// Copyright (c) 2025 EngineWire Contributors
// audit_digital_twin: a compiled twin judged as it stands. Its bindings come from the class (TwinSpec); each sample
// payload is delivered as an MQTT message to the binding's own handler event on the placed twin, the target read back and held to what
// McpTwin's model says. Every saved property of the targets, their actors' components and the twin is kept before and
// put back after, then compared whole (restored): a setter that changed more than the member it sets is caught there,
// and the level's dirty flag is put back only when everything was.
#include "Domains/Blueprint/Twin/McpTwin.h"

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CreateDelegate.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/UnrealType.h"

namespace McpTwin {
namespace {
struct FCount {
  int32 Checked = 0, Failed = 0;
};

// Whether what Property holds in Object is what the binding should have set for Value.
bool Holds(const FProperty *Property, const UObject *Object, const FBinding &Binding, double Value, FString &OutHeld) {
  const void *At = Property->ContainerPtrToValuePtr<void>(Object);
  OutHeld.Empty();
  MCP_PROPERTY_EXPORT_TEXT(Property, OutHeld, At, nullptr, nullptr, PPF_None);
  if (const FStructProperty *Struct = CastField<FStructProperty>(Property)) {
    const FLinearColor Want = ColorOf(Binding, Value);
    if (Struct->Struct == TBaseStructure<FColor>::Get()) {
      const FColor Have = *static_cast<const FColor *>(At), Quantized = Want.ToFColor(true);
      return FMath::Abs(Have.R - Quantized.R) <= 1 && FMath::Abs(Have.G - Quantized.G) <= 1 && FMath::Abs(Have.B - Quantized.B) <= 1;
    }
    return static_cast<const FLinearColor *>(At)->Equals(Want, 1e-3f);
  }
  const double Want = Scaled(Binding, Value);
  if (const FBoolProperty *Bool = CastField<FBoolProperty>(Property)) {
    return Bool->GetPropertyValue(At) == (Want > 0.5);
  }
  const FNumericProperty *Numeric = CastField<FNumericProperty>(Property);
  const double Have = !Numeric ? 0.0 : Numeric->IsFloatingPoint() ? Numeric->GetFloatingPointPropertyValue(At) : double(Numeric->GetSignedIntPropertyValue(At));
  return Numeric && FMath::Abs(Have - Want) <= 1e-3 * FMath::Max(1.0, FMath::Abs(Want));
}

// A message as the broker would hand it over: the binding's handler event TwinMessage<i> takes an FMQTTClientMessage
// carrying the topic and the payload (bytes and the cached text GetPayloadString returns), set by reflection so this
// module does not link the MQTT plugin. The event runs the graph's own path: GetPayloadString, then TwinApply<i>.
void Deliver(AActor &Twin, int32 Index, const FString &Topic, const FString &Payload) {
  UFunction *Event = Twin.FindFunction(*FString::Printf(TEXT("TwinMessage%d"), Index));
  const FStructProperty *Message = Event ? CastField<FStructProperty>(Event->PropertyLink) : nullptr;
  if (!Message) {
    return;
  }
  FMcpScopedParamBlock Params(Event);
  void *Value = Message->ContainerPtrToValuePtr<void>(Params.Data());
  if (const FStrProperty *Text = CastField<FStrProperty>(Message->Struct->FindPropertyByName(TEXT("Topic")))) {
    Text->SetPropertyValue_InContainer(Value, Topic);
  }
  if (const FStrProperty *Text = CastField<FStrProperty>(Message->Struct->FindPropertyByName(TEXT("PayloadString")))) {
    Text->SetPropertyValue_InContainer(Value, Payload);
  }
  const FArrayProperty *Bytes = CastField<FArrayProperty>(Message->Struct->FindPropertyByName(TEXT("Payload")));
  if (Bytes && Bytes->Inner->IsA<FByteProperty>()) {
    const FTCHARToUTF8 Utf8(*Payload);
    FScriptArrayHelper Array(Bytes, Bytes->ContainerPtrToValuePtr<void>(Value));
    Array.Resize(Utf8.Length());
    FMemory::Memcpy(Array.GetRawPtr(), Utf8.Get(), Utf8.Length());
  }
  FEditorScriptExecutionGuard Guard;
  Twin.ProcessEvent(Event, Params.Data());
}
// The objects a sample may change: each target, the actor it belongs to and that actor's components, and the twin.
void AddWithActor(UObject *Object, TArray<UObject *> &Out) {
  AActor *Actor = Cast<AActor>(Object);
  const UActorComponent *Component = Cast<UActorComponent>(Object);
  Actor = Actor ? Actor : Component ? Component->GetOwner() : nullptr;
  if (!Actor) {
    if (Object) {
      Out.AddUnique(Object);
    }
    return;
  }
  Out.AddUnique(Actor);
  for (UActorComponent *Each : Actor->GetComponents()) {
    if (Each) {
      Out.AddUnique(Each);
    }
  }
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, AActor *Twin, FString &OutWhy, FString &OutCode) {
  UClass *Class = Blueprint.GeneratedClass;
  const FStrProperty *Spec = Class ? CastField<FStrProperty>(Class->FindPropertyByName(TEXT("TwinSpec"))) : nullptr;
  TArray<FBinding> Bindings;
  if (!Spec || !Parse(Spec->GetPropertyValue_InContainer(Class->GetDefaultObject()), Bindings, OutWhy)) {
    OutCode = TEXT("NOT_A_TWIN");
    OutWhy = Spec ? OutWhy : FString::Printf(TEXT("%s is no digital twin: compile_digital_twin writes one"), *Blueprint.GetName());
    return nullptr;
  }
  for (TActorIterator<AActor> It(&World, Class); It && !Twin; ++It) {
    Twin = *It;
  }
  TMap<FString, FCount> Rules;
  for (const TCHAR *Name : {TEXT("filters"), TEXT("conflicts"), TEXT("subscribes"), TEXT("targets"), TEXT("movable"), TEXT("applies"), TEXT("restored")}) {
    Rules.Add(Name);
  }
  TArray<TSharedPtr<FJsonValue>> Violations, Rows;
  auto Judge = [&](const TCHAR *Rule, bool bHolds, const FString &Where) {
    FCount &Count = Rules[Rule];
    ++Count.Checked;
    if (!bHolds && ++Count.Failed && Violations.Num() < 50) {
      const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
      V->SetStringField(TEXT("rule"), Rule);
      V->SetStringField(TEXT("where"), Where);
      Violations.Add(MakeShared<FJsonValueObject>(V));
    }
  };
  // What the event graph wires: the topics subscribed and the events their handlers name.
  TSet<FString> Topics, Handlers;
  for (const UEdGraph *Graph : Blueprint.UbergraphPages) {
    for (const UEdGraphNode *Node : Graph ? Graph->Nodes : TArray<UEdGraphNode *>()) {
      const UK2Node_CallFunction *Call = Cast<UK2Node_CallFunction>(Node);
      const UEdGraphPin *Topic = Call && Call->GetFunctionName() == TEXT("Subscribe") ? Call->FindPin(TEXT("InTopic")) : nullptr;
      if (Topic) {
        Topics.Add(Topic->DefaultValue);
      }
      if (const UK2Node_CreateDelegate *Bind = Cast<UK2Node_CreateDelegate>(Node)) {
        Handlers.Add(Bind->GetFunctionName().ToString());
      }
    }
  }
  TArray<FResolved> Resolved;
  for (int32 I = 0; I < Bindings.Num(); ++I) {
    FBinding &B = Bindings[I];
    FString Why;
    Judge(TEXT("filters"), ValidFilter(B.Topic, Why), Why);
    const FString Message = FString::Printf(TEXT("TwinMessage%d"), I);
    Judge(TEXT("subscribes"), Topics.Contains(B.Topic) && Handlers.Contains(Message) && Class->FindFunctionByName(*Message) &&
                                  Class->FindFunctionByName(*FString::Printf(TEXT("TwinApply%d"), I)),
          FString::Printf(TEXT("%s: not subscribed with its handler %s"), *B.Topic, *Message));
    FResolved &R = Resolved.AddDefaulted_GetRef();
    const bool bResolved = Resolve(World, B, R, Why);
    const FObjectProperty *Slot = CastField<FObjectProperty>(Class->FindPropertyByName(*FString::Printf(TEXT("Target%d"), I)));
    const UObject *Set = Twin && Slot ? Slot->GetObjectPropertyValue_InContainer(Twin) : nullptr;
    Judge(TEXT("targets"), bResolved && (!Twin || Set == R.Object),
          bResolved ? FString::Printf(TEXT("%s: Target%d on the twin is not %s"), *B.Topic, I, *GetNameSafe(R.Object)) : Why);
    const USceneComponent *Scene = Cast<USceneComponent>(R.Object);
    Judge(TEXT("movable"), !Scene || Scene->Mobility != EComponentMobility::Static,
          FString::Printf(TEXT("%s: %s is static, so nothing changes it in game"), *B.Topic, *GetNameSafe(R.Object)));
    for (int32 J = 0; J < I; ++J) {
      Judge(TEXT("conflicts"), !(R.Object && R.Object == Resolved[J].Object && B.Member == Bindings[J].Member && Overlap(B.Topic, Bindings[J].Topic)),
            FString::Printf(TEXT("%s and %s both set %s.%s"), *Bindings[J].Topic, *B.Topic, *GetNameSafe(R.Object), *B.Member));
    }
  }
  // The samples, through the class's own handlers, with everything they could change kept first and put back after each
  // binding, so each binding starts from the level as it was.
  UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
  const bool bWasDirty = Package && Package->IsDirty();
  TArray<UObject *> Touched;
  if (Twin) {
    AddWithActor(Twin, Touched);
    for (const FResolved &R : Resolved) {
      AddWithActor(R.Object, Touched);
    }
  }
  TArray<FSnapshot> Kept;
  for (UObject *Object : Touched) {
    Kept.Add(TakeSnapshot(*Object));
  }
  // The samples run inside an undo step that records every object they could change: dropped when the snapshots put
  // everything back, undone when they could not, so a sample never leaves the level changed.
  const bool bOutermost = GEditor && GEditor->Trans && !GEditor->IsTransactionActive();
  const FText Title = NSLOCTEXT("EngineWire", "AuditDigitalTwin", "Audit digital twin");
  TUniquePtr<FScopedTransaction> Transaction = bOutermost ? MakeUnique<FScopedTransaction>(Title) : nullptr;
  for (UObject *Object : Touched) {
    Object->Modify();
  }
  int32 Driven = 0, Unreadable = 0;
  for (int32 I = 0; I < Bindings.Num() && Twin; ++I) {
    const FBinding &B = Bindings[I];
    const FResolved &R = Resolved[I];
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("topic"), B.Topic);
    Row->SetStringField(TEXT("target"), GetNameSafe(R.Object));
    Row->SetStringField(TEXT("member"), B.Member);
    Row->SetStringField(TEXT("readBack"), B.ReadBack);
    if (!R.Object || !R.ReadBack) {
      Unreadable += R.Object ? 1 : 0;
      Rows.Add(MakeShared<FJsonValueObject>(Row));
      continue;
    }
    FString Held;
    int32 Samples = 0;
    for (const FString &Payload : SamplePayloads(B)) {
      double Value = 0.0;
      FString Prior;
      MCP_PROPERTY_EXPORT_TEXT(R.ReadBack, Prior, R.ReadBack->ContainerPtrToValuePtr<void>(R.Object), nullptr, nullptr, PPF_None);
      Deliver(*Twin, I, SampleTopic(B.Topic), Payload);
      const bool bFound = Read(Payload, B.Field, Value);
      // A payload without the field leaves the target as it was.
      bool bOk = Holds(R.ReadBack, R.Object, B, Value, Held);
      bOk = bFound ? bOk : Held == Prior;
      Judge(TEXT("applies"), bOk, FString::Printf(TEXT("%s: payload %s left %s at %s"), *B.Topic, *Payload, *B.ReadBack, *Held));
      ++Samples;
      ++Driven;
    }
    for (const FSnapshot &Snapshot : Kept) {
      RestoreSnapshot(Snapshot);
    }
    Row->SetNumberField(TEXT("samples"), Samples);
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  // Each object put back whole: every property it saves read again and compared with what it held before the samples.
  const auto PutBack = [&Kept](TArray<TArray<FString>> &Differs) {
    int32 Count = 0;
    Differs.Reset();
    for (const FSnapshot &Snapshot : Kept) {
      Count += Differs.Add_GetRef(RestoreSnapshot(Snapshot)).Num() > 0 ? 1 : 0;
    }
    return Count;
  };
  TArray<TArray<FString>> Differs;
  int32 NotRestored = PutBack(Differs);
  if (Transaction && NotRestored == 0) {
    Transaction->Cancel();
  }
  Transaction.Reset();
  const FTransaction *Top = bOutermost && GEditor->Trans->GetQueueLength() > 0 ? GEditor->Trans->GetTransaction(GEditor->Trans->GetQueueLength() - 1) : nullptr;
  if (NotRestored > 0 && Top && Top->GetTitle().EqualTo(Title) && GEditor->Trans->GetUndoCount() == 0 && GEditor->UndoTransaction(false)) {
    NotRestored = PutBack(Differs);
  }
  for (int32 Index = 0; Index < Kept.Num(); ++Index) {
    Judge(TEXT("restored"), Differs[Index].Num() == 0,
          FString::Printf(TEXT("%s not put back: %s"), *GetNameSafe(Kept[Index].Object.Get()), *FString::Join(Differs[Index], TEXT("; "))));
  }
  // Clean again only when everything was put back: a level the audit could not restore says so by staying dirty.
  if (Package && NotRestored == 0) {
    Package->SetDirtyFlag(bWasDirty);
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  const TSharedPtr<FJsonObject> RuleObject = MakeShared<FJsonObject>();
  int32 Failed = 0;
  for (const TPair<FString, FCount> &Rule : Rules) {
    const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
    Each->SetNumberField(TEXT("checked"), Rule.Value.Checked);
    Each->SetNumberField(TEXT("failed"), Rule.Value.Failed);
    RuleObject->SetObjectField(Rule.Key, Each);
    Failed += Rule.Value.Failed;
  }
  // Nothing driven proves nothing: no twin placed, or no target that reads back what it was set to.
  Out->SetStringField(TEXT("verdict"), Failed > 0 ? TEXT("fail") : (Driven == 0 || Unreadable > 0) ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetNumberField(TEXT("failed"), Failed);
  Out->SetNumberField(TEXT("bindings"), Bindings.Num());
  Out->SetNumberField(TEXT("samples"), Driven);
  Out->SetStringField(TEXT("twin"), Twin ? Twin->GetActorLabel() : FString());
  Out->SetObjectField(TEXT("rules"), RuleObject);
  Out->SetArrayField(TEXT("bindingResults"), Rows);
  Out->SetArrayField(TEXT("violations"), Violations);
  return Out;
}
} // namespace McpTwin
