// Copyright (c) 2025 EngineWire Contributors
// compile_juice, audit_juice and measure_juice (manage_effect, measure_juice in McpJuiceLive.cpp): feedback bundles written onto an Actor Blueprint, with the camera
// shake they play made beside it, then proved by the audit on the class it compiled to.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Effect/Juice/McpJuice.h"
#include "Domains/Effect/Juice/McpJuiceLive.h"
#include "Domains/Effect/McpEffectPrivate.h"

#include "Camera/CameraShakeBase.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace McpEffectHandlers {
namespace {
// A class by its path, its _C, or its Blueprint's.
UClass *ClassAt(const FString &Path) {
  if (UClass *Class = LoadObject<UClass>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet)) {
    return Class;
  }
  if (UClass *Class = LoadObject<UClass>(nullptr, *(Path + TEXT("_C")), nullptr, LOAD_NoWarn | LOAD_Quiet)) {
    return Class;
  }
  const UBlueprint *Blueprint = LoadObject<UBlueprint>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
  return Blueprint ? Blueprint->GeneratedClass : nullptr;
}

// Every burst a Niagara system and every sound a sound, as full object paths; false with the reason.
bool ResolveAssets(McpJuice::FSpec &Spec, FString &OutWhy) {
  for (McpJuice::FEvent &E : Spec.Events) {
    const UNiagaraSystem *Burst = E.Burst.IsEmpty() ? nullptr : LoadObject<UNiagaraSystem>(nullptr, *E.Burst, nullptr, LOAD_NoWarn | LOAD_Quiet);
    const USoundBase *Sound = E.Sound.IsEmpty() ? nullptr : LoadObject<USoundBase>(nullptr, *E.Sound, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if ((!E.Burst.IsEmpty() && !Burst) || (!E.Sound.IsEmpty() && !Sound)) {
      OutWhy = FString::Printf(TEXT("%s: %s is no %s"), *E.Name, !E.Burst.IsEmpty() && !Burst ? *E.Burst : *E.Sound,
                               !E.Burst.IsEmpty() && !Burst ? TEXT("Niagara system") : TEXT("sound"));
      return false;
    }
    E.Burst = Burst ? Burst->GetPathName() : FString();
    E.Sound = Sound ? Sound->GetPathName() : FString();
  }
  return true;
}
} // namespace

bool HandleJuice(const FEffectActionContext &Context) {
  if (Context.SubAction == TEXT("measure_juice")) {
    return McpJuiceLive::Handle(Context.Bridge, Context.RequestId, Context.Payload, Context.Socket);
  }
  const bool bCompile = Context.SubAction == TEXT("compile_juice");
  if (!bCompile && Context.SubAction != TEXT("audit_juice")) {
    return false;
  }
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    Context.SendError(TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
    return true;
  }
  if (McpHandlerUtils::IsPlaySessionRunning()) {
    Context.SendError(TEXT("Play is running: stop it first (the probe runs in the editor's level)"), TEXT("PIE_ACTIVE"));
    return true;
  }
  const FString Path = GetJsonStringField(Context.Payload, TEXT("blueprintPath"));
  UBlueprint *Blueprint = Path.IsEmpty() ? nullptr : LoadObject<UBlueprint>(nullptr, *Path);
  if (!Blueprint) {
    Context.SendError(Path.IsEmpty() ? TEXT("Missing blueprintPath.") : TEXT("Blueprint not found."), Path.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("NOT_FOUND"));
    return true;
  }
  FString Why, Code;
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpJuice::Audit(*World, *Blueprint, Why, Code);
    Context.Bridge.SendAutomationResponse(Context.Socket, Context.RequestId, Audit.IsValid(),
                                          Audit ? FString::Printf(TEXT("Juice audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why, Audit,
                                          Audit ? FString() : Code);
    return true;
  }
  if (!Blueprint->ParentClass || !Blueprint->ParentClass->IsChildOf(AActor::StaticClass())) {
    Context.SendError(TEXT("A juice bundle is written onto an Actor Blueprint"), TEXT("NOT_AN_ACTOR_BLUEPRINT"));
    return true;
  }
  McpJuice::FSpec Spec;
  if (!McpJuice::ReadSpec(Context.Payload, Spec, Why) || !ResolveAssets(Spec, Why)) {
    Context.SendError(Why, TEXT("INVALID_ARGUMENT"));
    return true;
  }
  const bool bShakes = Spec.Events.ContainsByPredicate([](const McpJuice::FEvent &E) { return E.Shake > 0; });
  bool bMadeShake = false;
  if (!Spec.ShakeClass.IsEmpty()) {
    const UClass *Shake = ClassAt(Spec.ShakeClass);
    if (!Shake || !Shake->IsChildOf(UCameraShakeBase::StaticClass())) {
      Context.SendError(FString::Printf(TEXT("shakeClass %s is no camera shake class"), *Spec.ShakeClass), TEXT("INVALID_ARGUMENT"));
      return true;
    }
    Spec.ShakeClass = Shake->GetPathName();
  }
  // Refused before anything is written: compile_juice proves what it writes, and here it could not.
  if (!McpJuice::CanProveHere(Spec, Why)) {
    Context.SendError(Why, TEXT("NO_RENDERER"));
    return true;
  }
  if (Spec.ShakeClass.IsEmpty() && bShakes) {
    const FString Package = Blueprint->GetOutermost()->GetName();
    const FString ShakePath = FPackageName::GetLongPackagePath(Package) / FString::Printf(TEXT("CS_%s_Juice"), *FPackageName::GetShortName(Package));
    const UClass *Shake = McpJuice::MakeShake(ShakePath, Spec.Shake, Why);
    if (!Shake) {
      Context.SendError(Why, TEXT("SHAKE_NOT_MADE"));
      return true;
    }
    Spec.ShakeClass = Shake->GetPathName();
    bMadeShake = true;
  }
  // Each burst left out is authored: a Niagara system of the event's own beside the Blueprint.
  TArray<TSharedPtr<FJsonValue>> Authored;
  for (McpJuice::FEvent &E : Spec.Events) {
    if (!E.bAuthorBurst) {
      continue;
    }
    const FString Package = Blueprint->GetOutermost()->GetName();
    const FString BurstPath = FPackageName::GetLongPackagePath(Package) / FString::Printf(TEXT("NS_%s_%s"), *FPackageName::GetShortName(Package), *E.Name);
    const UNiagaraSystem *System = McpJuice::AuthorBurst(BurstPath, E, Why);
    if (!System) {
      Context.SendError(FString::Printf(TEXT("%s's burst: %s"), *E.Name, *Why), TEXT("BURST_NOT_AUTHORED"));
      return true;
    }
    E.Burst = System->GetPathName();
    Authored.Add(MakeShared<FJsonValueString>(E.Burst));
  }
  const McpBlueprintBehaviour::FAuthorResult Result =
      McpBlueprintBehaviour::Author(Context.Bridge, Context.RequestId, Context.Socket, Blueprint->GetPathName(), McpJuice::Recipe(Spec));
  if (!Result.bApplied) {
    Context.Bridge.SendAutomationResponse(Context.Socket, Context.RequestId, false, Result.Message, Result.Report, Result.ErrorCode);
    return true;
  }
  const TSharedPtr<FJsonObject> Report = Result.Report;
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  Report->SetStringField(TEXT("shakeClass"), Spec.ShakeClass);
  Report->SetBoolField(TEXT("madeShake"), bMadeShake);
  Report->SetArrayField(TEXT("authoredBursts"), Authored);
  TArray<TSharedPtr<FJsonValue>> Calls;
  for (const McpJuice::FEvent &E : Spec.Events) {
    Calls.Add(MakeShared<FJsonValueString>(McpJuice::FunctionOf(E)));
  }
  Report->SetArrayField(TEXT("events"), Calls);
  const TSharedPtr<FJsonObject> Proof = McpJuice::Audit(*World, *Blueprint, Why, Code);
  const FString Verdict = Proof ? GetJsonStringField(Proof, TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  }
  Context.Bridge.SendAutomationResponse(Context.Socket, Context.RequestId, true,
                                        FString::Printf(TEXT("Juice written: %d event(s)%s; proof %s."), Spec.Events.Num(),
                                                        Spec.ShakeClass.IsEmpty() ? TEXT(", no shake") : *FString::Printf(TEXT(", shaking with %s"), *FPackageName::ObjectPathToObjectName(Spec.ShakeClass)),
                                                        *Verdict),
                                        Report);
  return true;
}
} // namespace McpEffectHandlers
