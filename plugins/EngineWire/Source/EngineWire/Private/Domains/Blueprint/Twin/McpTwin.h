// Copyright (c) 2025 EngineWire Contributors
// Digital twins (blueprint.compile_digital_twin, blueprint.audit_digital_twin): level actors driven by live MQTT data.
// An Actor Blueprint is written, with plain engine nodes and the engine's MQTT plugin, to connect to a broker at
// BeginPlay, subscribe one topic filter per binding and, on each message, read a value from the payload (the payload
// itself, or a field of a JSON object), map it (a range onto a range, a threshold, a colour ramp) and hand it to a
// setter or property of an actor or component in the level. The audit proves each binding: its filter is valid MQTT,
// no two bindings with overlapping filters drive the same member, the class subscribes every filter with its handler,
// and sample payloads driven through the compiled handlers leave each target holding what this model says they should,
// after which every property of the targets, their actors and the twin is put back and compared with what it was.
#pragma once

#include "CoreMinimal.h"
#include "Templates/Tuple.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class FJsonObject;
class FProperty;
class UBlueprint;
class UFunction;
class UObject;
class UWorld;

namespace McpTwin {
enum class EKind : uint8 { Number, Integer, Bool, Color };

struct FBinding {
  FString Topic;     // MQTT topic filter, + and # allowed
  FString Field;     // a key of a JSON object payload; empty reads the payload itself
  FString Target;    // the actor
  FString Component; // a component of it, by name or class (default: the actor, else the first with Member)
  FString Member;    // the setter function (SetIntensity) or the property
  FString ReadBack;  // the property that holds what the setter set (default from the setter's name)
  bool bProperty = false;
  EKind Kind = EKind::Number;
  bool bMapped = false;
  double InMin = 0.0, InMax = 1.0, OutMin = 0.0, OutMax = 1.0;
  double Threshold = 0.5; // Bool: on above it
  FLinearColor Low = FLinearColor::Black, High = FLinearColor::White;
};

// ---- Pure ----

// Whether Filter is a valid MQTT 3.1.1 topic filter (4.7): no empty filter, + a whole level, # a whole last level.
bool ValidFilter(const FString &Filter, FString &OutWhy);
// Whether Topic matches Filter (4.7.1; a topic starting with $ is matched by no wildcard at its first level).
bool Matches(const FString &Filter, const FString &Topic);
// Whether some topic matches both filters (none starting with $ when either begins with a wildcard).
bool Overlap(const FString &A, const FString &B);
// A topic the filter matches: + and # filled with "sample".
FString SampleTopic(const FString &Filter);
// The value the twin reads from Payload, as its graph does: the text after the first "Field": (the key with its colon,
// case-sensitive; the payload itself when Field is empty), quotes removed; true or on (any case, leading) read 1, else
// the leading number, else 0. False when Field is given and absent. A text read of the first such key, not a JSON
// parse: a nested object holding a key of that name before it is read first, and "Field" : with a space before the colon
// is not found.
bool Read(const FString &Payload, const FString &Field, double &OutValue);
// What the drive takes for Value: the range mapped (clamped) when given, rounded for Integer, 1 or 0 for Bool.
double Scaled(const FBinding &Binding, double Value);
FLinearColor ColorOf(const FBinding &Binding, double Value);
// Payloads that exercise a binding: below, inside and above its range (or 0, 1, 10), in its format; words for Bool.
TArray<FString> SamplePayloads(const FBinding &Binding);
// The bindings as the twin stores them, and back.
FString Store(const TArray<FBinding> &Bindings);
bool Parse(const FString &Text, TArray<FBinding> &Out, FString &OutWhy);
// A binding from a request entry: {topic, field, target, component, function | property, readProperty, map, threshold,
// colors}; the kind comes from the member later.
bool ReadBinding(const TSharedPtr<FJsonObject> &Entry, FBinding &Out, FString &OutWhy);

// ---- Editor ----

// What a binding drives in the level: the object, the setter or property, its value parameter and what reads it back.
struct FResolved {
  UObject *Object = nullptr;
  UFunction *Setter = nullptr;
  FProperty *Value = nullptr;    // the setter's value parameter, or the property
  FProperty *ReadBack = nullptr; // may be null: the binding cannot be checked
};
bool Resolve(UWorld &World, FBinding &Binding, FResolved &Out, FString &OutWhy);

// Every saved property of an object (not transient or deprecated), as text, element by element: what a sample driven
// through a setter may change, the member it sets and whatever the setter changed beside it.
struct FSnapshot {
  TWeakObjectPtr<UObject> Object;
  TArray<TTuple<FProperty *, int32, FString>> Values; // the property, the element, its text
};
FSnapshot TakeSnapshot(UObject &Object);
// Puts back every value of Snapshot that differs now (by its text; a component's transform and render state brought up
// to date), then reads them all again: those that still differ, as "Object.Property is now X, was Y".
TArray<FString> RestoreSnapshot(const FSnapshot &Snapshot);

struct FBroker {
  FString Host = TEXT("localhost");
  int32 Port = 1883;
  FString Username;
};
// The recipe (McpBlueprintBehaviour) that writes the twin: variables, TwinRead, TwinApply<i>, TwinMessage<i>,
// TwinConnected and the BeginPlay hook that connects.
TSharedPtr<FJsonObject> Recipe(const TArray<FBinding> &Bindings, const TArray<FResolved> &Resolved, const FBroker &Broker);
// The audit of a compiled twin as it stands in the level.
TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, AActor *Twin, FString &OutWhy, FString &OutCode);
} // namespace McpTwin
