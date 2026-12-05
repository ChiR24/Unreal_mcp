// Copyright (c) 2025 EngineWire Contributors
// compile_companion's Play test (keepPlayTest, McpPlayTests::KeepCompiled): what the model says of each placed
// companion in the running game. Its mode is one of the six and its speed at most its run speed; no rider is near, so
// it is not mounted; and, following the player (no leader set) from within its leash of the level's Player Start, it
// keeps within its leash of the player: a companion beyond it and unseen is teleported behind, one in sight runs.
#include "Domains/AI/Companion/McpCompanion.h"
#include "Domains/AI/Companion/McpCompanionVars.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"

namespace McpCompanion {
TArray<FString> PlayFacts(UWorld &World, const UClass &Class) {
  TArray<FString> Out;
  // The player begins at the level's one Player Start (with several the game mode picks, so none is assumed).
  const APlayerStart *Start = nullptr;
  int32 Starts = 0;
  for (TActorIterator<APlayerStart> It(&World); It; ++It, ++Starts) {
    Start = *It;
  }
  Start = Starts == 1 ? Start : nullptr;
  for (TActorIterator<AActor> It(&World, const_cast<UClass *>(&Class)); It; ++It) {
    FSpec Spec;
    if (!ReadObject(Class, *It, Spec)) {
      continue;
    }
    const FString Name = It->GetActorLabel();
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in 0..5"), *Name, Vars::Mode));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s <= %g"), *Name, Vars::Speed, Spec.Run + 1.0));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s == false"), *Name, Vars::Mounted));
    const FObjectProperty *Leader = CastField<FObjectProperty>(Class.FindPropertyByName(Vars::Leader));
    const bool bFollowsPlayer = !Leader || !Leader->GetObjectPropertyValue_InContainer(*It);
    if (bFollowsPlayer && Start && FVector::Dist2D(Start->GetActorLocation(), It->GetActorLocation()) < Spec.Leash) {
      Out.Add(FString::Printf(TEXT("inPlay %s near player within %.0f"), *Name, Spec.Leash + Spec.Arrive));
    }
  }
  return Out;
}
} // namespace McpCompanion
