// Copyright (c) 2025 EngineWire Contributors
// compile_stealth's Play test (keepPlayTest, McpPlayTests::KeepCompiled): what the model says of each placed guard in
// the running game, whatever the player does. Its StealthTick timer runs (StealthTime counts up from BeginPlay), its
// alertness stays in 0..AlertAt and its state is one of the four, and it keeps to its patrol: within its route's
// bounds (or at its post, for one that stands) at its ground offset, give or take its turning and a capsule.
#include "Domains/AI/Stealth/McpStealth.h"
#include "Domains/AI/Stealth/McpStealthVars.h"
#include "Domains/Play/Tests/McpPlayTests.h"

#include "Engine/World.h"
#include "EngineUtils.h"

namespace McpStealth {
TArray<FString> PlayFacts(UWorld &World, const UClass &Class) {
  TArray<FString> Out;
  for (TActorIterator<AActor> It(&World, const_cast<UClass *>(&Class)); It; ++It) {
    FSpec Spec;
    if (!ReadObject(Class, *It, Spec)) {
      continue;
    }
    const FString Name = It->GetActorLabel();
    FBox Bounds(ForceInit);
    for (const FVector &P : Spec.Route) {
      Bounds += P + FVector(0, 0, Spec.GroundOffset);
    }
    if (Spec.Route.Num() < 2) {
      Bounds = FBox(It->GetActorLocation(), It->GetActorLocation()); // a guard that stands keeps its post
    }
    const double Pad = 60.0; // a capsule's radius and the step a 0.1 s tick takes between samples
    Out.Add(FString::Printf(TEXT("inPlay %s.%s > 0"), *Name, Vars::Time));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in 0..%g"), *Name, Vars::Alertness, Spec.AlertAt));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in 0..3"), *Name, Vars::State));
    const TCHAR *const Axes[] = {TEXT("x"), TEXT("y"), TEXT("z")};
    for (int32 A = 0; A < 3; ++A) {
      Out.Add(FString::Printf(TEXT("inPlay %s.location.%s in %.0f..%.0f"), *Name, Axes[A], Bounds.Min[A] - Pad, Bounds.Max[A] + Pad));
    }
  }
  return Out;
}
} // namespace McpStealth
