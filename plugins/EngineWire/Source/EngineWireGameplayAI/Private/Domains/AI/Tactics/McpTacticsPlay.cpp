// Copyright (c) 2025 EngineWire Contributors
// compile_squad_tactics's Play test (keepPlayTest, McpPlayTests::KeepCompiled): what the model says of each placed
// soldier in the running game. Every cover its query answers lies inside the squad's fighting range of the threat (its
// TacticsThreat, else the player at the level's one Player Start), so a soldier only ever starts where it was placed or
// walks between covers: it stays within that range, or the distance it was placed at when farther, of the threat. The
// pad takes a navmesh path's bend around what lies between two covers, and a capsule.
#include "Domains/AI/Tactics/McpTactics.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "UObject/UnrealType.h"

namespace McpTactics {
TArray<FString> PlayFacts(UWorld &World, const UClass &Class, const FSpec &Spec) {
  TArray<FString> Out;
  const APlayerStart *Start = nullptr;
  int32 Starts = 0;
  for (TActorIterator<APlayerStart> It(&World); It; ++It, ++Starts) {
    Start = *It;
  }
  Start = Starts == 1 ? Start : nullptr;
  const FObjectProperty *ThreatVar = CastField<FObjectProperty>(Class.FindPropertyByName(ThreatKey));
  const double Pad = 300.0;
  for (TActorIterator<AActor> It(&World, const_cast<UClass *>(&Class)); It; ++It) {
    const AActor *Threat = ThreatVar ? Cast<AActor>(ThreatVar->GetObjectPropertyValue_InContainer(*It)) : nullptr;
    const FString Of = Threat ? Threat->GetActorLabel() : TEXT("player");
    const AActor *From = Threat ? Threat : Start;
    if (!From || Of.Contains(TEXT(" "))) {
      continue; // no threat the editor can place, or a label the expect language cannot name
    }
    const double Placed = FVector::Dist(From->GetActorLocation(), It->GetActorLocation());
    Out.Add(FString::Printf(TEXT("inPlay %s near %s within %.0f"), *It->GetActorLabel(), *Of, FMath::Max(Placed, Spec.MaxThreat) + Pad));
  }
  return Out;
}
} // namespace McpTactics
