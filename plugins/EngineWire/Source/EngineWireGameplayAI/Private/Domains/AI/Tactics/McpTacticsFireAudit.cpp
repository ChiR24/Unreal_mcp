// Copyright (c) 2025 EngineWire Contributors
// audit_squad_tactics's fire rule, on the staged squad: the first probe's TacticsFireAt, driven through a drawn run of
// orders and frame times on its own Blackboard, holds TacticsFiring as FireStep does frame for frame, and an armed
// soldier's weapon trigger with it; and a Character soldier, at a drawn speed each frame, crouches as CrouchStep does
// (TacticsCrouching, and its movement's wish to crouch when it can crouch).
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"
#include "Domains/AI/Tactics/McpTacticsWorld.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "BehaviorTree/BlackboardComponent.h"
#include "Blueprint/AIBlueprintHelperLibrary.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Math/RandomStream.h"

namespace McpTactics {
void JudgeFire(FScene &Scene, const FSpec &Spec, int32 Frames, FMcpRuleJudge &Judge, FJsonObject &Out) {
  APawn &Soldier = *Scene.Members[0];
  UBlackboardComponent *Board = UAIBlueprintHelperLibrary::GetBlackboard(&Soldier);
  Judge(TEXT("fire"), Soldier.FindFunction(PlanGraph::FireAt) != nullptr && Board != nullptr, FString::Printf(TEXT("the soldier has no %s or no Blackboard"), PlanGraph::FireAt));
  if (!Board || !Soldier.FindFunction(PlanGraph::FireAt)) {
    return;
  }
  const int32 Was = Board->GetValueAsInt(OrderKey);
  // Orders held for a while and frame steps from a fast frame to a hitch, so bursts start, run, pause and are cut off.
  FRandomStream Rng(9127);
  FFire Model;
  double Now = 1.0 + Rng.FRandRange(0.f, 100.f);
  int32 Order = int32(EOrder::Hold), Agreed = 0, Firing = 0, Turned = 0, Crouched = 0;
  bool bArmed = false;
  ACharacter *Character = Cast<ACharacter>(&Soldier);
  UCharacterMovementComponent *Movement = Character ? Character->GetCharacterMovement() : nullptr;
  const bool bCanCrouch = Character && Character->CanCrouch();
  for (int32 F = 0; F < Frames; ++F) {
    if (Rng.FRand() < 0.04f) {
      const int32 Next = Rng.FRand() < 0.5f ? int32(EOrder::Suppress) : Rng.RandHelper(4);
      Turned += Next != Order && Next == int32(EOrder::Suppress) ? 1 : 0;
      Order = Next;
    }
    Now += Rng.FRand() < 0.05f ? Rng.FRandRange(0.1f, 2.0f) : Rng.FRandRange(1.f / 240.f, 1.f / 20.f);
    Board->SetValueAsInt(OrderKey, Order);
    // At rest about half the frames, else walking or running.
    const double Speed = Rng.FRand() < 0.5f ? Rng.FRandRange(0.f, 1.5f) * Spec.RestSpeed : Rng.FRandRange(0.f, 600.f);
    if (Movement) {
      Movement->Velocity = FVector(Speed, 0, 0);
    }
    FireStep(Spec, Order == int32(EOrder::Suppress), Now, Model);
    const bool bCrouch = Movement && CrouchStep(Spec, Order, Speed, Model.bFiring);
    bool bFiring = false, bTrigger = false, bCrouching = false, bWants = false;
    const bool bCalled = CallFireAt(Soldier, Now, bFiring, bTrigger, bArmed) && (!Movement || ReadCrouch(Soldier, bCrouching, bWants));
    Crouched += bCrouch ? 1 : 0;
    const bool bSame = bCalled && bFiring == Model.bFiring && (!bArmed || bTrigger == bFiring) && bCrouching == bCrouch && (!bCanCrouch || bWants == bCrouch);
    Agreed += bSame ? 1 : 0;
    Firing += Model.bFiring ? 1 : 0;
    Judge(TEXT("fire"), bSame,
          FString::Printf(TEXT("frame %d at %.4f s (%s since %.4f s, %.1f cm/s): TacticsFireAt fires %d, trigger %d (armed %d), crouches %d (wants %d), the model fires %d, crouches %d"), F, Now,
                          OrderName(Order), Model.Since, Speed, bFiring, bTrigger, bArmed, bCrouching, bWants, Model.bFiring, bCrouch));
  }
  Board->SetValueAsInt(OrderKey, Was);
  if (Movement) {
    Movement->Velocity = FVector::ZeroVector;
    Character->UnCrouch();
  }
  Out.SetNumberField(TEXT("crouchFrames"), Crouched);
  Out.SetBoolField(TEXT("canCrouch"), bCanCrouch);
  Out.SetNumberField(TEXT("fireFrames"), Frames);
  Out.SetNumberField(TEXT("fireAgreed"), Agreed);
  Out.SetNumberField(TEXT("fireFiring"), Firing);
  Out.SetNumberField(TEXT("fireBursts"), Turned);
  Out.SetBoolField(TEXT("armed"), bArmed);
}
} // namespace McpTactics
