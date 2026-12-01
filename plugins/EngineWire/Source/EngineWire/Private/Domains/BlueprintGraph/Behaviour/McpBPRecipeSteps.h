// Copyright (c) 2025 EngineWire Contributors
// Recipe steps as a compiler writes them for McpBlueprintBehaviour::Author: build_graph nodes with ids and pin
// defaults, links "$id.Pin" to "$id.Pin", and the variables, pins and functions of a recipe.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpRecipeSteps {
inline const TCHAR *const MathLib = TEXT("/Script/Engine.KismetMathLibrary");
inline const TCHAR *const SystemLib = TEXT("/Script/Engine.KismetSystemLibrary");
inline const TCHAR *const StringLib = TEXT("/Script/Engine.KismetStringLibrary");
inline const TCHAR *const StaticsLib = TEXT("/Script/Engine.GameplayStatics");
inline const TCHAR *const ActorClass = TEXT("/Script/Engine.Actor");

struct FSteps {
  TArray<TSharedPtr<FJsonValue>> Out;

  TSharedPtr<FJsonObject> Node(const FString &Id, const FString &Type, const FString &Member = FString(), const FString &Class = FString(),
                               std::initializer_list<TPair<const TCHAR *, FString>> Defaults = {}) {
    const TSharedPtr<FJsonObject> Step = MakeShared<FJsonObject>();
    Step->SetStringField(TEXT("edit"), TEXT("create_node"));
    Step->SetStringField(TEXT("id"), Id);
    Step->SetStringField(TEXT("nodeType"), Type);
    if (!Member.IsEmpty()) {
      Step->SetStringField(TEXT("memberName"), Member);
    }
    if (!Class.IsEmpty()) {
      Step->SetStringField(TEXT("memberClass"), Class);
    }
    if (Defaults.size() > 0) {
      const TSharedPtr<FJsonObject> Pins = MakeShared<FJsonObject>();
      for (const TPair<const TCHAR *, FString> &Each : Defaults) {
        Pins->SetStringField(Each.Key, Each.Value);
      }
      Step->SetObjectField(TEXT("pinDefaults"), Pins);
    }
    Out.Add(MakeShared<FJsonValueObject>(Step));
    return Step;
  }
  // A call: Class empty calls this Blueprint's own function.
  TSharedPtr<FJsonObject> Call(const FString &Id, const FString &Member, const FString &Class, std::initializer_list<TPair<const TCHAR *, FString>> Defaults = {}) {
    return Node(Id, TEXT("CallFunction"), Member, Class, Defaults);
  }
  // A variable's value as "$id.Name".
  FString Get(const FString &Id, const FString &Variable) {
    Node(Id, TEXT("VariableGet"), Variable);
    return TEXT("$") + Id + TEXT(".") + Variable;
  }
  void Link(const FString &From, const FString &To) {
    const TSharedPtr<FJsonObject> Step = MakeShared<FJsonObject>();
    Step->SetStringField(TEXT("edit"), TEXT("connect_pins"));
    Step->SetStringField(TEXT("from"), From);
    Step->SetStringField(TEXT("to"), To);
    Out.Add(MakeShared<FJsonValueObject>(Step));
  }
  // Exec: From (an exec output) into the node Id, returning Id's "then".
  FString Then(const FString &From, const FString &Id) {
    Link(From, TEXT("$") + Id + TEXT(".execute"));
    return TEXT("$") + Id + TEXT(".then");
  }
};

inline TSharedPtr<FJsonValue> Variable(const FString &Name, const FString &Type, const FString &Default, bool bEditable, const FString &Category) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("variableName"), Name);
  Out->SetStringField(TEXT("variableType"), Type);
  if (!Default.IsEmpty()) {
    Out->SetStringField(TEXT("defaultValue"), Default);
  }
  Out->SetStringField(TEXT("category"), Category);
  Out->SetBoolField(TEXT("instanceEditable"), bEditable);
  return MakeShared<FJsonValueObject>(Out);
}

inline TSharedPtr<FJsonValue> Pin(const FString &Name, const FString &Type) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("name"), Name);
  Out->SetStringField(TEXT("type"), Type);
  return MakeShared<FJsonValueObject>(Out);
}

// A function of the recipe: entry "$Id", return "$Id_return".
inline TSharedPtr<FJsonValue> Function(const FString &Id, const FString &Name, TArray<TSharedPtr<FJsonValue>> Inputs, TArray<TSharedPtr<FJsonValue>> Outputs,
                                       bool bPure, const FSteps &Steps) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("id"), Id);
  Out->SetStringField(TEXT("functionName"), Name);
  Out->SetArrayField(TEXT("inputs"), Inputs);
  Out->SetArrayField(TEXT("outputs"), Outputs);
  Out->SetBoolField(TEXT("pure"), bPure);
  Out->SetArrayField(TEXT("operations"), Steps.Out);
  return MakeShared<FJsonValueObject>(Out);
}
} // namespace McpRecipeSteps
