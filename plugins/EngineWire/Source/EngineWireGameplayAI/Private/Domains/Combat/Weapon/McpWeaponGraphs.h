// Copyright (c) 2025 EngineWire Contributors
// The weapon's graphs, written with McpRecipeSteps::FWriter (McpWeaponStep.cpp, McpWeaponShoot.cpp).
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/Combat/Weapon/McpWeapon.h"

namespace McpWeapon {
// WeaponStep(Fire, Reload): McpWeapon::Step in nodes.
McpRecipeSteps::FSteps StepFunction();
// WeaponFire: the state a shot changes, then WeaponShoot unless dry.
McpRecipeSteps::FSteps FireFunction();
// WeaponShoot: the round leaves Muzzle (a component variable; none: the eyes) zeroed by WeaponZero, inside the spread.
McpRecipeSteps::FSteps ShootFunction(const FString &Muzzle);
// BeginPlay starts a 1/60 s looping timer on WeaponTick: WeaponStep with the keys, then the view turned by the change
// in recoil.
TArray<TSharedPtr<FJsonValue>> EventGraph();
} // namespace McpWeapon
