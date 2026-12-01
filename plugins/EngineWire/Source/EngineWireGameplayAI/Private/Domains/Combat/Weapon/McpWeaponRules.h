// Copyright (c) 2025 EngineWire Contributors
// The weapon judged as numbers (McpWeaponRules.cpp): its model played, its flight and its damage.
#pragma once

#include "Domains/Combat/Weapon/McpWeapon.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

namespace McpWeapon {
struct FBars {
  double MaxKick = 3.0, MaxClimb = 30.0, RecoverSeconds = 4.0, TargetRadius = 30.0;
};
FBars BarsOf(const TSharedPtr<FJsonObject> &Payload);

// rate, burst, recoil, recovery, spread, falloff, kill, zero and reach; Out gets the numbers they were judged on.
void JudgeData(const FSpec &Spec, const FBars &Bars, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Out);
} // namespace McpWeapon
