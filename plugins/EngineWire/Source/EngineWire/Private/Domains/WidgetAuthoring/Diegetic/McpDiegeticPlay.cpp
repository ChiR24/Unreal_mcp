// Copyright (c) 2025 EngineWire Contributors
// compile_diegetic_hud's Play test (keepPlayTest, McpPlayTests::KeepCompiled): what the model says of each placed HUD in
// the running game, seen from the player at the level's one Player Start. Inside its read distance the panel is shown;
// past its fade distance it is hidden (each from the instance's own values). The player's camera stands somewhere about
// the start (its eye height, a boom behind), so a HUD within Margin of either edge of the band is left unjudged.
#include "Domains/WidgetAuthoring/Diegetic/McpDiegetic.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "UObject/UnrealType.h"

namespace McpDiegetic {
namespace {
double Read(const AActor &Actor, const FString &Name, double Default) {
  const FDoubleProperty *Property = CastField<FDoubleProperty>(Actor.GetClass()->FindPropertyByName(*Name));
  return Property ? Property->GetPropertyValue_InContainer(&Actor) : Default;
}
} // namespace

TArray<FString> PlayFacts(UWorld &World, const UClass &Class, const FSpec &Spec) {
  TArray<FString> Out;
  const APlayerStart *Start = nullptr;
  int32 Starts = 0;
  for (TActorIterator<APlayerStart> It(&World); It; ++It, ++Starts) {
    Start = *It;
  }
  if (Starts != 1) {
    return Out;
  }
  const double Margin = 400.0;
  for (TActorIterator<AActor> It(&World, const_cast<UClass *>(&Class)); It; ++It) {
    const FString Name = It->GetActorLabel();
    if (Name.Contains(TEXT(" "))) {
      continue; // a label the expect language cannot name
    }
    const double ReadAt = Read(**It, Var(Spec.Component, TEXT("ReadDistance")), Spec.ReadDistance);
    const double FadeAt = Read(**It, Var(Spec.Component, TEXT("FadeDistance")), Spec.ReadDistance * (1.0 + Spec.FadeBand));
    const double Away = FVector::Dist(Start->GetActorLocation(), It->GetActorLocation());
    if (Away + Margin < ReadAt) {
      Out.Add(FString::Printf(TEXT("inPlay %s.%s.bVisible == true"), *Name, *Spec.Component));
    } else if (Away - Margin > FadeAt) {
      Out.Add(FString::Printf(TEXT("inPlay %s.%s.bVisible == false"), *Name, *Spec.Component));
    }
  }
  return Out;
}
} // namespace McpDiegetic
