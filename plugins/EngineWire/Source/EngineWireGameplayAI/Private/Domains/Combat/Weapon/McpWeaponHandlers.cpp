// Copyright (c) 2025 EngineWire Contributors
// compile_weapon_handling and audit_weapon_handling (manage_combat): a gun written onto a Character Blueprint, with its
// fire and reload keys, zeroed for its round's flight, then proved by the audit on the class it compiled to.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Combat/McpCombatPrivate.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Domains/Combat/Weapon/McpWeapon.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Character.h"

namespace McpCombatHandlers {
namespace {
// The muzzle: a scene component variable of the class (its own or inherited) by name; empty when none is asked.
bool MuzzleOf(UBlueprint &Blueprint, const FString &Named, FString &OutWhy) {
  if (Named.IsEmpty()) {
    return true;
  }
  const FObjectProperty *P = Blueprint.GeneratedClass ? CastField<FObjectProperty>(Blueprint.GeneratedClass->FindPropertyByName(*Named)) : nullptr;
  if (P && P->PropertyClass && P->PropertyClass->IsChildOf(USceneComponent::StaticClass())) {
    return true;
  }
  OutWhy = FString::Printf(TEXT("%s has no scene component named %s"), *Blueprint.GetName(), *Named);
  return false;
}
} // namespace

bool FCombatActionContext::HandleWeaponHandling() const {
  const bool bCompile = SubAction == TEXT("compile_weapon_handling");
  if (!bCompile && SubAction != TEXT("audit_weapon_handling")) {
    return false;
  }
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  UBlueprint *Blueprint = World ? LoadBlueprintOrReply() : nullptr;
  if (!World || !Blueprint) {
    if (!World) {
      SendAutomationError(RequestingSocket, RequestId, TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
    }
    return true;
  }
  FString Why, Code;
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpWeapon::Audit(*World, *Blueprint, Payload, Why, Code);
    SendAutomationResponse(RequestingSocket, RequestId, Audit.IsValid(),
                           Audit ? FString::Printf(TEXT("Weapon handling audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }
  if (!Blueprint->ParentClass || !Blueprint->ParentClass->IsChildOf(ACharacter::StaticClass())) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("Weapon handling is written onto a Character Blueprint"), TEXT("NOT_A_CHARACTER_BLUEPRINT"));
    return true;
  }
  McpWeapon::FSpec Spec;
  if (!McpWeapon::ReadSpec(Payload, Spec, Why)) {
    SendAutomationError(RequestingSocket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
    return true;
  }
  const FString ProjectilePath = GetJsonStringField(Payload, TEXT("projectileClass"));
  // A projectile class falls by its own Projectile Gravity Scale (ReadProjectile scales the world's gravity by it once);
  // gravityScale is the round's scale when there is no class, so the two together would scale it twice.
  if (!ProjectilePath.IsEmpty() && Payload->HasField(TEXT("gravityScale"))) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("gravityScale is for rounds with no projectileClass: a projectile class falls by its own Projectile Gravity Scale. Send one or the other."), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  Spec.GravityZ = World->GetGravityZ() * (ProjectilePath.IsEmpty() ? FMath::Clamp(GetJsonNumberField(Payload, TEXT("gravityScale"), 1.0), 0.0, 5.0) : 1.0);
  if (!ProjectilePath.IsEmpty()) {
    // A class path, or the Blueprint asset's own path.
    UClass *Projectile = LoadObject<UClass>(nullptr, *ProjectilePath);
    const UBlueprint *Asset = Projectile ? nullptr : LoadObject<UBlueprint>(nullptr, *ProjectilePath);
    Projectile = Projectile ? Projectile : Asset ? Asset->GeneratedClass.Get() : nullptr;
    if (!Projectile || !Projectile->IsChildOf(AActor::StaticClass())) {
      SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("projectileClass %s is no Actor class"), *ProjectilePath), TEXT("INVALID_ARGUMENT"));
      return true;
    }
    if (!McpWeapon::ReadProjectile(*Projectile, Spec, Why)) {
      SendAutomationError(RequestingSocket, RequestId, Why, TEXT("COMPONENT_NOT_FOUND"));
      return true;
    }
  }
  const FString Muzzle = GetJsonStringField(Payload, TEXT("muzzle"));
  if (!MuzzleOf(*Blueprint, Muzzle, Why)) {
    SendAutomationError(RequestingSocket, RequestId, Why, TEXT("COMPONENT_NOT_FOUND"));
    return true;
  }
  double Zero = 0;
  const bool bZeroed = McpWeapon::ZeroAngle(Spec, Zero);
  // One snapshot for the gun and both keys, so a failure in any leaves the Blueprint as it was.
  const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Blueprint);
  TSharedPtr<FJsonObject> Report;
  for (int32 Part = 0; Part < 3; ++Part) {
    const TSharedPtr<FJsonObject> Recipe = Part == 0 ? McpWeapon::Recipe(Spec, Muzzle, Zero) : Part == 1 ? McpWeapon::FireRecipe(Spec.Fire) : McpWeapon::ReloadRecipe(Spec.Reload);
    const McpBlueprintBehaviour::FAuthorResult Result = McpBlueprintBehaviour::Author(Bridge, RequestId, RequestingSocket, Blueprint->GetPathName(), Recipe, &Before);
    if (!Result.bApplied) {
      SendAutomationResponse(RequestingSocket, RequestId, false, Result.Message, Result.Report, Result.ErrorCode);
      return true;
    }
    Report = Report ? Report : Result.Report;
  }
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  Report->SetNumberField(TEXT("zero"), Zero);
  Report->SetBoolField(TEXT("zeroed"), bZeroed);
  Report->SetStringField(TEXT("muzzle"), Muzzle);
  Report->SetStringField(TEXT("flight"), Spec.Projectile.IsEmpty() ? TEXT("trace") : Spec.Projectile);
  const TSharedPtr<FJsonObject> Proof = McpWeapon::Audit(*World, *Blueprint, Payload, Why, Code);
  const FString Verdict = Proof ? GetJsonStringField(Proof, TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  }
  McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("manage_combat.compile_weapon_handling"), Blueprint->GeneratedClass ? McpWeapon::PlayFacts(*World, *Blueprint->GeneratedClass.Get()) : TArray<FString>(), 4.0);
  SendAutomationResponse(RequestingSocket, RequestId, true,
                         FString::Printf(TEXT("Weapon handling written: %g rpm %s, a magazine of %d, %s; proof %s."), Spec.Rpm,
                                         Spec.Mode == McpWeapon::EMode::Auto ? TEXT("auto") : Spec.Mode == McpWeapon::EMode::Semi ? TEXT("semi") : TEXT("burst"), Spec.Magazine,
                                         Spec.Projectile.IsEmpty() ? TEXT("ballistic trace") : TEXT("projectile"), *Verdict),
                         Report);
  return true;
}
} // namespace McpCombatHandlers
