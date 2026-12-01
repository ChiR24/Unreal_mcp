// Copyright (c) 2025 EngineWire Contributors
// compile_wanted_system and audit_wanted_system (manage_blueprint): a wanted level written into an Actor Blueprint from
// the Wanted recipe (Resources/Recipes/Gameplay), proved by the model checker on the class it compiled to.
#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/Gameplay/Wanted/McpWanted.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpBlueprintHandlers {
namespace {
TArray<double> Numbers(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, TArray<double> Default) {
  const TArray<TSharedPtr<FJsonValue>> *Array = nullptr;
  if (!Payload->TryGetArrayField(Field, Array)) {
    return Default;
  }
  TArray<double> Out;
  for (const TSharedPtr<FJsonValue> &Value : *Array) {
    Out.Add(Value.IsValid() ? Value->AsNumber() : 0.0);
  }
  return Out;
}

// The settings asked for, defaulted: five levels, four crimes, responders doubling then rising by four.
McpWanted::FConfig ConfigOf(const TSharedPtr<FJsonObject> &Payload) {
  McpWanted::FConfig Config;
  Config.MaxHeat = GetJsonNumberField(Payload, TEXT("maxHeat"), 100.0);
  Config.Margin = GetJsonNumberField(Payload, TEXT("dropMargin"), 5.0);
  Config.Decay = GetJsonNumberField(Payload, TEXT("decayPerSecond"), 2.0);
  Config.Cooldown = GetJsonNumberField(Payload, TEXT("cooldownSeconds"), 5.0);
  Config.Thresholds = Numbers(Payload, TEXT("thresholds"), {10.0, 30.0, 50.0, 70.0, 90.0});
  const TArray<double> Units = Numbers(Payload, TEXT("responseUnits"), {});
  for (int32 Level = 0; Level <= Config.Thresholds.Num() && Units.Num() == 0; ++Level) {
    Config.Responses.Add(Level <= 2 ? Level * 2 : (Level - 1) * 4);
  }
  for (const double Each : Units) {
    Config.Responses.Add(FMath::RoundToInt32(Each));
  }
  const TArray<TSharedPtr<FJsonValue>> *Crimes = nullptr;
  if (Payload->TryGetArrayField(TEXT("crimes"), Crimes)) {
    for (const TSharedPtr<FJsonValue> &Value : *Crimes) {
      const TSharedPtr<FJsonObject> *Crime = nullptr;
      if (Value.IsValid() && Value->TryGetObject(Crime)) {
        Config.Crimes.Add({FName(*GetJsonStringField(*Crime, TEXT("name")).TrimStartAndEnd()), GetJsonNumberField(*Crime, TEXT("heat"))});
      } else {
        Config.Crimes.Add({NAME_None, 0.0});
      }
    }
  } else {
    Config.Crimes = {{TEXT("Trespass"), 10.0}, {TEXT("Theft"), 20.0}, {TEXT("Assault"), 35.0}, {TEXT("Murder"), 60.0}};
  }
  return Config;
}

McpWanted::FCheckSpec SpecOf(const TSharedPtr<FJsonObject> &Payload) {
  McpWanted::FCheckSpec Spec;
  Spec.StepSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("stepSeconds"), 1.0), 0.05, 60.0);
  Spec.MaxStates = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxStates"), 5000), 100, 100000);
  return Spec;
}

TArray<TSharedPtr<FJsonValue>> NumberValues(const TArray<double> &Values) {
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const double Each : Values) {
    Out.Add(MakeShared<FJsonValueNumber>(Each));
  }
  return Out;
}

UBlueprint *ActorBlueprint(const FBlueprintActionContext &Context, FString &Normalized) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  const FString Path = ResolveBlueprintRequestedPath();
  FString Error;
  UBlueprint *Blueprint = Path.IsEmpty() ? nullptr : LoadBlueprintAsset(Path, Normalized, Error);
  if (!Blueprint || !FBlueprintEditorUtils::IsActorBased(Blueprint)) {
    Bridge.SendAutomationError(RequestingSocket, RequestId,
                               Blueprint ? TEXT("A wanted system goes on an Actor Blueprint (the player pawn, or a game "
                                                "manager actor)")
                                         : (Error.IsEmpty() ? TEXT("blueprintPath must name a Blueprint") : *Error),
                               Blueprint ? TEXT("NOT_AN_ACTOR_BLUEPRINT") : TEXT("BLUEPRINT_NOT_FOUND"));
    return nullptr;
  }
  Normalized = Normalized.IsEmpty() ? Path : Normalized;
  return Blueprint;
}
} // namespace

bool HandleBlueprintWantedSystem(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  const bool bCompile = ActionMatchesPattern(TEXT("compile_wanted_system"));
  if (!bCompile && !ActionMatchesPattern(TEXT("audit_wanted_system"))) {
    return false;
  }
  FString Target, Error, Code;
  UBlueprint *Blueprint = ActorBlueprint(Context, Target);
  if (!Blueprint) {
    return true;
  }
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpWanted::AuditClass(Blueprint->GeneratedClass, SpecOf(LocalPayload), Error, Code);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, Audit.IsValid(),
                                  Audit ? FString::Printf(TEXT("Wanted system audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Error,
                                  Audit, Code);
    return true;
  }
  const McpWanted::FConfig Config = ConfigOf(LocalPayload);
  Error = McpWanted::Refusal(Config);
  if (!Error.IsEmpty()) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
    return true;
  }
  // The crimes go in as the map's export text, each name quoted so any name imports.
  TArray<FString> Crimes;
  for (const McpWanted::FCrime &Crime : Config.Crimes) {
    Crimes.Add(FString::Printf(TEXT("(\"%s\", %f)"), *Crime.Name.ToString().ReplaceCharWithEscapedChar(), Crime.Heat));
  }
  TArray<double> Responses;
  for (const int32 Each : Config.Responses) {
    Responses.Add(Each);
  }
  TMap<FString, TSharedPtr<FJsonValue>> Values;
  Values.Add(TEXT("MaxHeat"), MakeShared<FJsonValueNumber>(Config.MaxHeat));
  Values.Add(TEXT("Thresholds"), MakeShared<FJsonValueArray>(NumberValues(Config.Thresholds)));
  Values.Add(TEXT("DropMargin"), MakeShared<FJsonValueNumber>(Config.Margin));
  Values.Add(TEXT("Decay"), MakeShared<FJsonValueNumber>(Config.Decay));
  Values.Add(TEXT("Cooldown"), MakeShared<FJsonValueNumber>(Config.Cooldown));
  Values.Add(TEXT("Crimes"), MakeShared<FJsonValueString>(FString::Printf(TEXT("(%s)"), *FString::Join(Crimes, TEXT(",")))));
  Values.Add(TEXT("Responses"), MakeShared<FJsonValueArray>(NumberValues(Responses)));
  const TSharedPtr<FJsonObject> Recipe = McpBlueprintBehaviour::LoadRecipe(TEXT("Gameplay"), TEXT("Wanted"), Values, Error);
  if (!Recipe) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, Error, TEXT("INVALID_RECIPE"));
    return true;
  }
  const McpBlueprintBehaviour::FAuthorResult Result =
      McpBlueprintBehaviour::Author(Bridge, RequestId, RequestingSocket, Target, Recipe);
  if (!Result.bApplied) {
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, false, Result.Message, Result.Report, Result.ErrorCode);
    return true;
  }
  const TSharedPtr<FJsonObject> Report = Result.Report;
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  // The proof: the model checker on the class just compiled.
  const TSharedPtr<FJsonObject> Proof = McpWanted::AuditClass(Blueprint->GeneratedClass, SpecOf(LocalPayload), Error, Code);
  const FString Verdict = Proof ? GetJsonStringField(Proof, TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  } else {
    Report->SetStringField(TEXT("proofError"), Error);
  }
  Report->SetNumberField(TEXT("levels"), Config.Thresholds.Num());
  const FString Message = FString::Printf(
      TEXT("Wanted system written: %d levels from %d crimes, cooling %.1f/s after %.1f s out of sight; proof %s over %d "
           "states. Call ReportCrime(Crime, Witnessed) and SetSeen(Seen); bind OnWantedLevelChanged."),
      Config.Thresholds.Num(), Config.Crimes.Num(), Config.Decay, Config.Cooldown, *Verdict,
      Proof ? static_cast<int32>(GetJsonNumberField(Proof, TEXT("states"))) : 0);
  Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, Message, Report, FString());
  return true;
}
} // namespace McpBlueprintHandlers
