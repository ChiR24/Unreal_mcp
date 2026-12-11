// Copyright (c) 2025 EngineWire Contributors
// The checker's machine for a Blueprint: a transient instance of its class, driven through its own functions by
// ProcessEvent and put in each state through its variables, so the proof judges the graph that was compiled.
#include "Domains/Blueprint/Gameplay/Wanted/McpWanted.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/UnrealType.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpWanted {
namespace {
const TCHAR *const Variables[] = {TEXT("Heat"), TEXT("WantedLevel"), TEXT("TimeUnseen"), TEXT("SeenByPolice"),
                                  TEXT("MaxHeat"), TEXT("LevelThresholds"), TEXT("DropMargin"), TEXT("DecayPerSecond"),
                                  TEXT("CooldownSeconds"), TEXT("CrimeHeat"), TEXT("ResponseUnits")};
const TCHAR *const Functions[] = {TEXT("ReportCrime"), TEXT("SetSeen"), TEXT("AdvanceWanted"), TEXT("GetResponseUnits")};

double NumberAt(const FProperty *Property, const void *Value) {
  const FNumericProperty *Numeric = CastField<FNumericProperty>(Property);
  return !Numeric ? 0.0
         : Numeric->IsFloatingPoint() ? Numeric->GetFloatingPointPropertyValue(Value)
                                      : static_cast<double>(Numeric->GetSignedIntPropertyValue(Value));
}

void SetNumberAt(const FProperty *Property, void *Value, double Number) {
  if (const FNumericProperty *Numeric = CastField<FNumericProperty>(Property)) {
    if (Numeric->IsFloatingPoint()) {
      Numeric->SetFloatingPointPropertyValue(Value, Number);
    } else {
      Numeric->SetIntPropertyValue(Value, FMath::RoundToInt64(Number));
    }
  }
}

class FBlueprintMachine final : public IMachine {
public:
  explicit FBlueprintMachine(UObject *InObject) : Object(InObject) {}

  FProperty *Var(const TCHAR *Name) const { return Object->GetClass()->FindPropertyByName(Name); }
  double Number(const TCHAR *Name) const { return NumberAt(Var(Name), Var(Name)->ContainerPtrToValuePtr<void>(Object)); }
  void SetNumber(const TCHAR *Name, double Value) { SetNumberAt(Var(Name), Var(Name)->ContainerPtrToValuePtr<void>(Object), Value); }
  bool Flag(const TCHAR *Name) const {
    const FBoolProperty *Bool = CastField<FBoolProperty>(Var(Name));
    return Bool && Bool->GetPropertyValue_InContainer(Object);
  }

  FState Get() const override {
    return {Number(TEXT("Heat")), static_cast<int32>(Number(TEXT("WantedLevel"))), Number(TEXT("TimeUnseen")),
            Flag(TEXT("SeenByPolice"))};
  }
  void Set(const FState &State) override {
    SetNumber(TEXT("Heat"), State.Heat);
    SetNumber(TEXT("WantedLevel"), State.Level);
    SetNumber(TEXT("TimeUnseen"), State.Unseen);
    if (const FBoolProperty *Bool = CastField<FBoolProperty>(Var(TEXT("SeenByPolice")))) {
      Bool->SetPropertyValue_InContainer(Object, State.bSeen);
    }
  }
  // Calls the Blueprint function Name, letting Fill set its parameters first and Read read them after.
  template <typename FillT, typename ReadT> void Call(const TCHAR *Name, FillT &&Fill, ReadT &&Read) {
    UFunction *Function = Object->FindFunction(Name);
    FMcpScopedParamBlock Params(Function);
    Fill(Function, Params.Data());
    FEditorScriptExecutionGuard Guard;
    Object->ProcessEvent(Function, Params.Data());
    Read(Function, Params.Data());
  }
  static void Param(UFunction *Function, uint8 *Data, const TCHAR *Name, TFunctionRef<void(FProperty *, void *)> Write) {
    if (FProperty *Property = Function->FindPropertyByName(Name)) {
      Write(Property, Property->ContainerPtrToValuePtr<void>(Data));
    }
  }
  void Crime(FName Name, bool bWitnessed) override {
    Call(TEXT("ReportCrime"), [&](UFunction *F, uint8 *Data) {
      Param(F, Data, TEXT("Crime"), [&](FProperty *P, void *V) { if (FNameProperty *N = CastField<FNameProperty>(P)) N->SetPropertyValue(V, Name); });
      Param(F, Data, TEXT("Witnessed"), [&](FProperty *P, void *V) { if (FBoolProperty *B = CastField<FBoolProperty>(P)) B->SetPropertyValue(V, bWitnessed); });
    }, [](UFunction *, uint8 *) {});
  }
  void Seen(bool bSeen) override {
    Call(TEXT("SetSeen"), [&](UFunction *F, uint8 *Data) {
      Param(F, Data, TEXT("Seen"), [&](FProperty *P, void *V) { if (FBoolProperty *B = CastField<FBoolProperty>(P)) B->SetPropertyValue(V, bSeen); });
    }, [](UFunction *, uint8 *) {});
  }
  void Advance(double Seconds) override {
    Call(TEXT("AdvanceWanted"), [&](UFunction *F, uint8 *Data) {
      Param(F, Data, TEXT("DeltaSeconds"), [&](FProperty *P, void *V) { SetNumberAt(P, V, Seconds); });
    }, [](UFunction *, uint8 *) {});
  }
  bool Units(int32 Level, int32 &Out) override {
    const FArrayProperty *Array = CastField<FArrayProperty>(Var(TEXT("ResponseUnits")));
    if (!Array) {
      return false;
    }
    FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(Object));
    if (Level < 0 || Level >= Helper.Num()) {
      return false;
    }
    const FState Before = Get();
    SetNumber(TEXT("WantedLevel"), Level);
    double Units = 0.0;
    Call(TEXT("GetResponseUnits"), [](UFunction *, uint8 *) {}, [&](UFunction *F, uint8 *Data) {
      Param(F, Data, TEXT("Units"), [&](FProperty *P, void *V) { Units = NumberAt(P, V); });
    });
    Set(Before);
    Out = static_cast<int32>(Units);
    return true;
  }

  // The settings the instance carries, from its class defaults.
  FConfig Config() const {
    FConfig Out;
    Out.MaxHeat = Number(TEXT("MaxHeat"));
    Out.Margin = Number(TEXT("DropMargin"));
    Out.Decay = Number(TEXT("DecayPerSecond"));
    Out.Cooldown = Number(TEXT("CooldownSeconds"));
    if (const FArrayProperty *Array = CastField<FArrayProperty>(Var(TEXT("LevelThresholds")))) {
      FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(Object));
      for (int32 Each = 0; Each < Helper.Num(); ++Each) {
        Out.Thresholds.Add(NumberAt(Array->Inner, Helper.GetRawPtr(Each)));
      }
    }
    if (const FArrayProperty *Array = CastField<FArrayProperty>(Var(TEXT("ResponseUnits")))) {
      FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(Object));
      for (int32 Each = 0; Each < Helper.Num(); ++Each) {
        Out.Responses.Add(static_cast<int32>(NumberAt(Array->Inner, Helper.GetRawPtr(Each))));
      }
    }
    if (const FMapProperty *Map = CastField<FMapProperty>(Var(TEXT("CrimeHeat")))) {
      FScriptMapHelper Helper(Map, Map->ContainerPtrToValuePtr<void>(Object));
      // By internal index, which every engine's helper takes (the iterator overloads arrive later).
      const FNameProperty *Key = CastField<FNameProperty>(Map->KeyProp);
      for (int32 Index = 0; Index < Helper.GetMaxIndex(); ++Index) {
        if (Helper.IsValidIndex(Index)) {
          Out.Crimes.Add({Key ? Key->GetPropertyValue(Helper.GetKeyPtr(Index)) : NAME_None, NumberAt(Map->ValueProp, Helper.GetValuePtr(Index))});
        }
      }
    }
    return Out;
  }

private:
  UObject *Object;
};

// The instance the check drives. An actor runs its Blueprint functions only inside a world (AActor::ProcessEvent), so
// it is a temporary editor actor, hidden and transient, destroyed afterwards with the level's dirty flag as it was.
struct FInstance {
  UObject *Object = nullptr;
  AActor *Actor = nullptr;
  UPackage *Package = nullptr;
  bool bWasDirty = false;

  explicit FInstance(UClass *Class) {
    UWorld *World = McpHandlerUtils::GetEditorWorld();
    if (!Class->IsChildOf(AActor::StaticClass())) {
      Object = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient);
      return;
    }
    if (!World) {
      return;
    }
    Package = World->PersistentLevel ? World->PersistentLevel->GetOutermost() : nullptr;
    bWasDirty = Package && Package->IsDirty();
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient;
    Params.bTemporaryEditorActor = true;
    Params.bHideFromSceneOutliner = true;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Actor = World->SpawnActor<AActor>(Class, FTransform::Identity, Params);
    Object = Actor;
  }
  ~FInstance() {
    if (Actor && Actor->GetWorld()) {
      Actor->GetWorld()->DestroyActor(Actor);
    }
    if (Package) {
      Package->SetDirtyFlag(bWasDirty);
    }
  }
};

// The parts the class lacks, by name; empty when it has the Wanted contract.
TArray<FString> Missing(const UClass *Class) {
  TArray<FString> Out;
  for (const TCHAR *Name : Variables) {
    if (!Class->FindPropertyByName(Name)) {
      Out.Add(FString::Printf(TEXT("variable %s"), Name));
    }
  }
  for (const TCHAR *Name : Functions) {
    if (!Class->FindFunctionByName(Name)) {
      Out.Add(FString::Printf(TEXT("function %s"), Name));
    }
  }
  const FMapProperty *Map = CastField<FMapProperty>(Class->FindPropertyByName(TEXT("CrimeHeat")));
  if (Map && !CastField<FNameProperty>(Map->KeyProp)) {
    Out.Add(TEXT("CrimeHeat keyed by Name"));
  }
  // The responders per level are read as an array; a ResponseUnits of another type is a missing part, not a crash.
  const FProperty *Responders = Class->FindPropertyByName(TEXT("ResponseUnits"));
  if (Responders && !CastField<FArrayProperty>(Responders)) {
    Out.Add(TEXT("ResponseUnits as an array"));
  }
  return Out;
}
} // namespace

TSharedPtr<FJsonObject> Report(const FCheck &Check, const FConfig &Config) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  const int32 Failed = Check.Failed();
  Out->SetStringField(TEXT("verdict"), Failed > 0 ? TEXT("fail") : Check.bComplete ? TEXT("pass") : TEXT("inconclusive"));
  Out->SetNumberField(TEXT("failed"), Failed);
  Out->SetNumberField(TEXT("states"), Check.States);
  Out->SetNumberField(TEXT("transitions"), Check.Transitions);
  Out->SetBoolField(TEXT("complete"), Check.bComplete);
  Out->SetNumberField(TEXT("levels"), Config.Thresholds.Num());
  TArray<TSharedPtr<FJsonValue>> Reached;
  for (const int32 Level : Check.Reached) {
    Reached.Add(MakeShared<FJsonValueNumber>(Level));
  }
  Out->SetArrayField(TEXT("reached"), Reached);
  const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
  for (const TPair<FString, FRule> &Rule : Check.Rules) {
    const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
    Each->SetNumberField(TEXT("checked"), Rule.Value.Checked);
    Each->SetNumberField(TEXT("failed"), Rule.Value.Failed);
    Rules->SetObjectField(Rule.Key, Each);
  }
  Out->SetObjectField(TEXT("rules"), Rules);
  TArray<TSharedPtr<FJsonValue>> Violations;
  for (const FViolation &Violation : Check.Violations) {
    const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
    Each->SetStringField(TEXT("rule"), Violation.Rule);
    Each->SetStringField(TEXT("where"), Violation.Where);
    TArray<TSharedPtr<FJsonValue>> Trace;
    for (const FString &Step : Violation.Trace) {
      Trace.Add(MakeShared<FJsonValueString>(Step));
    }
    Each->SetArrayField(TEXT("trace"), Trace);
    Violations.Add(MakeShared<FJsonValueObject>(Each));
  }
  Out->SetArrayField(TEXT("violations"), Violations);
  return Out;
}

TSharedPtr<FJsonObject> AuditClass(UClass *Class, const FCheckSpec &Spec, FString &OutError, FString &OutCode) {
  const TArray<FString> Lacks = Class ? Missing(Class) : TArray<FString>{TEXT("a compiled class")};
  if (Lacks.Num() > 0) {
    OutCode = TEXT("NOT_A_WANTED_SYSTEM");
    OutError = FString::Printf(TEXT("Not a wanted system (compile_wanted_system writes one); it lacks %s"),
                               *FString::Join(Lacks, TEXT(", ")));
    return nullptr;
  }
  // Its variables start at the class defaults.
  const FInstance Instance(Class);
  if (!Instance.Object) {
    OutCode = TEXT("EDITOR_NOT_READY");
    OutError = TEXT("No editor world to check the wanted system in");
    return nullptr;
  }
  FBlueprintMachine Machine(Instance.Object);
  const FConfig Config = Machine.Config();
  OutError = Refusal(Config);
  if (!OutError.IsEmpty()) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  const TSharedPtr<FJsonObject> Out = Report(Check(Machine, Config, Spec), Config);
  Out->SetNumberField(TEXT("stepSeconds"), Spec.StepSeconds);
  return Out;
}
} // namespace McpWanted
