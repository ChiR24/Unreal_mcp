// Copyright (c) 2025 EngineWire Contributors
// A small writer over McpRecipeSteps for compilers that write whole graphs: generated node ids, pure calls whose inputs
// are either pin references ("$id.Pin", linked) or literal defaults, and exec flow kept as the list of open exec outputs
// that the next node joins. Also array variables with defaults, and typed reads of a class default's or a placed
// actor's variables by name.
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeSteps.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

namespace McpRecipeSteps {
inline const TCHAR *const ArrayLib = TEXT("/Script/Engine.KismetArrayLibrary");

struct FWriter {
  FSteps S;
  FString Prefix;
  int32 Next = 0;
  TArray<FString> Open; // exec outputs that run on into the next node

  FWriter(const FString &InPrefix, const FString &Entry) : Prefix(InPrefix), Open({Entry}) {}

  FString Id() { return FString::Printf(TEXT("%s%d"), *Prefix, Next++); }
  static FString PinOf(const FString &Id, const FString &Name) { return TEXT("$") + Id + TEXT(".") + Name; }

  // Inputs: a value starting with "$" is linked, any other is the pin's default.
  void Feed(const FString &Id, const TSharedPtr<FJsonObject> &Step, const TArray<TPair<FString, FString>> &Inputs) {
    TSharedPtr<FJsonObject> Defaults;
    for (const TPair<FString, FString> &In : Inputs) {
      if (In.Value.StartsWith(TEXT("$"))) {
        S.Link(In.Value, PinOf(Id, In.Key));
        continue;
      }
      Defaults = Defaults ? Defaults : MakeShared<FJsonObject>();
      Defaults->SetStringField(In.Key, In.Value);
    }
    if (Defaults) {
      Step->SetObjectField(TEXT("pinDefaults"), Defaults);
    }
  }
  // A pure call's output.
  FString Pure(const FString &Fn, const FString &Class, const TArray<TPair<FString, FString>> &Inputs, const FString &Out = TEXT("ReturnValue")) {
    const FString I = Id();
    Feed(I, S.Call(I, Fn, Class), Inputs);
    return PinOf(I, Out);
  }
  FString Get(const FString &Variable) { return S.Get(Id(), Variable); }
  FString Self() {
    const FString I = Id();
    S.Node(I, TEXT("Self"));
    return PinOf(I, TEXT("self"));
  }
  // Array[Index].
  FString At(const FString &Array, const FString &Index) { return Pure(TEXT("Array_Get"), ArrayLib, {{TEXT("TargetArray"), Get(Array)}, {TEXT("Index"), Index}}, TEXT("Item")); }
  FString Op(const FString &Fn, const FString &A, const FString &B) { return Pure(Fn, MathLib, {{TEXT("A"), A}, {TEXT("B"), B}}); }

  // Runs Node after every open exec output; ExecIn names its exec input.
  void Join(const FString &Node, const FString &ExecIn = TEXT("execute")) {
    for (const FString &From : Open) {
      S.Link(From, PinOf(Node, ExecIn));
    }
  }
  // An impure node in the flow; the flow goes on from its Then pin. Returns its id.
  FString Do(const TSharedPtr<FJsonObject> &Step, const FString &Node, const TArray<TPair<FString, FString>> &Inputs, const FString &Then = TEXT("then")) {
    Feed(Node, Step, Inputs);
    Join(Node);
    Open = {PinOf(Node, Then)};
    return Node;
  }
  FString Call(const FString &Fn, const FString &Class, const TArray<TPair<FString, FString>> &Inputs) {
    const FString I = Id();
    return Do(S.Call(I, Fn, Class), I, Inputs);
  }
  // An impure call whose output is read (a BlueprintPure=false getter): it runs in the flow, and Out is its value.
  FString CallFor(const FString &Fn, const FString &Class, const TArray<TPair<FString, FString>> &Inputs, const FString &Out = TEXT("ReturnValue")) {
    return PinOf(Call(Fn, Class, Inputs), Out);
  }
  void Set(const FString &Variable, const FString &Value, const FString &Class = FString(), const FString &Target = FString()) {
    const FString I = Id();
    TArray<TPair<FString, FString>> Inputs = {{Variable, Value}};
    if (!Target.IsEmpty()) {
      Inputs.Add({TEXT("self"), Target});
    }
    Do(S.Node(I, TEXT("VariableSet"), Variable, Class), I, Inputs);
  }
  // Variable += Delta (an int).
  void Add(const FString &Variable, const FString &Delta) { Set(Variable, Op(TEXT("Add_IntInt"), Get(Variable), Delta)); }
  // A Branch on Condition: the flow goes on through then; returns the else pin.
  FString If(const FString &Condition) {
    const FString I = Id();
    S.Node(I, TEXT("Branch"));
    S.Link(Condition, PinOf(I, TEXT("Condition")));
    Join(I);
    Open = {PinOf(I, TEXT("then"))};
    return PinOf(I, TEXT("else"));
  }
  // A ForEachLoop over Array: Body writes the loop body from the element pin; the flow goes on from Completed.
  void ForEach(const FString &Array, TFunctionRef<void(const FString &Element)> Body) {
    const FString I = Id();
    S.Node(I, TEXT("ForEachLoop"));
    S.Link(Array, PinOf(I, TEXT("Array")));
    Join(I, TEXT("Exec"));
    Open = {PinOf(I, TEXT("LoopBody"))};
    Body(PinOf(I, TEXT("Array Element")));
    Open = {PinOf(I, TEXT("Completed"))};
  }
  // A ForLoop from First to Last (inclusive): Body writes the loop body from the index pin; the flow goes on from Completed.
  void ForRange(const FString &First, const FString &Last, TFunctionRef<void(const FString &Index)> Body) {
    const FString I = Id();
    Feed(I, S.Node(I, TEXT("ForLoop")), {{TEXT("FirstIndex"), First}, {TEXT("LastIndex"), Last}});
    Join(I, TEXT("execute"));
    Open = {PinOf(I, TEXT("LoopBody"))};
    Body(PinOf(I, TEXT("Index")));
    Open = {PinOf(I, TEXT("Completed"))};
  }
};


// An array variable with its default items.
template <typename T>
TSharedPtr<FJsonValue> List(const FString &Name, const FString &Type, const TArray<T> &Values, const FString &Category, TFunctionRef<TSharedPtr<FJsonValue>(const T &)> Of) {
  const TSharedPtr<FJsonObject> Out = Variable(Name, TEXT("Array:") + Type, FString(), true, Category)->AsObject();
  TArray<TSharedPtr<FJsonValue>> Items;
  for (const T &V : Values) {
    Items.Add(Of(V));
  }
  Out->SetArrayField(TEXT("defaultValue"), Items);
  return MakeShared<FJsonValueObject>(Out);
}
inline TSharedPtr<FJsonValue> Ints(const FString &Name, const TArray<int32> &Values, const FString &Category) {
  return List<int32>(Name, TEXT("Int"), Values, Category, [](const int32 &V) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueNumber>(V); });
}
inline TSharedPtr<FJsonValue> Reals(const FString &Name, const TArray<double> &Values, const FString &Category) {
  return List<double>(Name, TEXT("Double"), Values, Category, [](const double &V) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueNumber>(V); });
}
inline TSharedPtr<FJsonValue> Strings(const FString &Name, const TArray<FString> &Values, const FString &Category) {
  return List<FString>(Name, TEXT("String"), Values, Category, [](const FString &V) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueString>(V); });
}
// A literal a pin or variable default takes: full precision, never an exponent (McpJsonNumberToString).
inline FString Num(double V) { return McpJsonNumberToString(V); }

// Typed access to one object's variables; a missing or mistyped variable reads false.
struct FVars {
  const UClass &Class;
  const void *Object;

  FVars(const UClass &InClass, const void *InObject) : Class(InClass), Object(InObject) {}

  template <typename TProp, typename TValue> bool ArrayOf(const TCHAR *Name, TArray<TValue> &Out) const {
    const FArrayProperty *P = CastField<FArrayProperty>(Class.FindPropertyByName(Name));
    const TProp *Inner = P ? CastField<TProp>(P->Inner) : nullptr;
    if (!Inner) {
      return false;
    }
    FScriptArrayHelper Array(P, P->ContainerPtrToValuePtr<void>(const_cast<void *>(Object)));
    Out.Reset();
    for (int32 I = 0; I < Array.Num(); ++I) {
      Out.Add(Inner->GetPropertyValue(Array.GetRawPtr(I)));
    }
    return true;
  }
  bool Strings(const TCHAR *Name, TArray<FString> &Out) const { return ArrayOf<FStrProperty>(Name, Out); }
  bool Ints(const TCHAR *Name, TArray<int32> &Out) const { return ArrayOf<FIntProperty>(Name, Out); }
  bool Int(const TCHAR *Name, int32 Index, int32 &Out) const {
    TArray<int32> All;
    if (!Ints(Name, All) || !All.IsValidIndex(Index)) {
      return false;
    }
    Out = All[Index];
    return true;
  }
  bool Real(const TCHAR *Name, int32 Index, double &Out) const {
    TArray<double> All;
    if (!ArrayOf<FDoubleProperty>(Name, All) || !All.IsValidIndex(Index)) {
      return false;
    }
    Out = All[Index];
    return true;
  }
  template <typename TProp, typename TValue> bool ScalarOf(const TCHAR *Name, TValue &Out) const {
    const TProp *P = CastField<TProp>(Class.FindPropertyByName(Name));
    if (!P) {
      return false;
    }
    Out = P->GetPropertyValue_InContainer(Object);
    return true;
  }
  bool Scalar(const TCHAR *Name, int32 &Out) const { return ScalarOf<FIntProperty>(Name, Out); }
  bool Scalar(const TCHAR *Name, double &Out) const { return ScalarOf<FDoubleProperty>(Name, Out); }
  bool Scalar(const TCHAR *Name, bool &Out) const { return ScalarOf<FBoolProperty>(Name, Out); }
  // The actors an Object array holds.
  TArray<UObject *> Objects(const TCHAR *Name) const {
    TArray<UObject *> Out;
    const FArrayProperty *P = CastField<FArrayProperty>(Class.FindPropertyByName(Name));
    const FObjectPropertyBase *Inner = P ? CastField<FObjectPropertyBase>(P->Inner) : nullptr;
    if (Inner) {
      FScriptArrayHelper Array(P, P->ContainerPtrToValuePtr<void>(const_cast<void *>(Object)));
      for (int32 I = 0; I < Array.Num(); ++I) {
        Out.Add(Inner->GetObjectPropertyValue(Array.GetRawPtr(I)));
      }
    }
    return Out;
  }
};
} // namespace McpRecipeSteps
