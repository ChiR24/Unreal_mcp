// Copyright (c) 2025 EngineWire Contributors
// compile_weapon_handling's Play test (keepPlayTest, McpPlayTests::KeepCompiled): what the model says of each pawn with
// the weapon in the running game, the player's own among them when the level's game mode gives one, whatever is
// pressed: the magazine holds 0..Magazine rounds, a reload is at most its frames long, the spread stays within its cone,
// base to max, and the cooldown never runs below 0.
#include "Domains/Combat/Weapon/McpWeapon.h"
#include "Domains/Combat/Weapon/McpWeaponVars.h"
#include "Domains/Play/Tests/McpPlayTests.h"

namespace McpWeapon {
TArray<FString> PlayFacts(UWorld &World, const UClass &Class) {
  TArray<FString> Out;
  FSpec Spec;
  if (!ReadClass(Class, Spec)) {
    return Out;
  }
  for (const FString &Name : McpPlayTests::Subjects(World, Class)) {
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in 0..%d"), *Name, Vars::Ammo, Spec.Magazine));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in 0..%d"), *Name, Vars::Reload, Spec.ReloadFrames));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in %g..%g"), *Name, Vars::Spread, Spec.SpreadBase - 1e-3, Spec.SpreadMax + 1e-3));
    Out.Add(FString::Printf(TEXT("inPlay %s.%s >= 0"), *Name, Vars::Cooldown));
  }
  return Out;
}
} // namespace McpWeapon
