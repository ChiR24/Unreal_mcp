// Copyright (c) 2025 EngineWire Contributors
// A compile request's tuning, checked, and the names of the assets written beside the soldier.
#include "Domains/AI/Tactics/McpTactics.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

#include "Engine/Blueprint.h"
#include "Misc/PackageName.h"

namespace McpTactics {
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  struct FField {
    const TCHAR *Name;
    double *Value;
    double Min, Max;
  };
  const FField Fields[] = {
      {TEXT("gridSize"), &Out.GridHalf, 100, 5000},         {TEXT("gridSpacing"), &Out.Space, 25, 2000},
      {TEXT("maxMove"), &Out.MaxMove, 50, 20000},           {TEXT("minThreatDistance"), &Out.MinThreat, 0, 50000},
      {TEXT("maxThreatDistance"), &Out.MaxThreat, 50, 100000}, {TEXT("spacing"), &Out.Spacing, 0, 5000},
      {TEXT("crouchHeight"), &Out.CrouchHeight, 0, 500},    {TEXT("peekHeight"), &Out.PeekHeight, 0, 500},
      {TEXT("threatEyeHeight"), &Out.ThreatEye, -200, 500}, {TEXT("moveWeight"), &Out.MoveWeight, 0, 10},
      {TEXT("peekWeight"), &Out.PeekWeight, 0, 10},         {TEXT("flankWeight"), &Out.FlankWeight, 0, 10},
      {TEXT("holdSeconds"), &Out.Hold, 0.1, 60},            {TEXT("holdJitter"), &Out.HoldJitter, 0, 30},
      {TEXT("acceptRadius"), &Out.Accept, 5, 1000},
  };
  for (const FField &F : Fields) {
    double V = 0;
    if (!Payload.IsValid() || !Payload->TryGetNumberField(F.Name, V)) {
      continue;
    }
    if (!FMath::IsFinite(V) || V < F.Min || V > F.Max) {
      OutWhy = FString::Printf(TEXT("%s %g is outside [%g, %g]"), F.Name, V, F.Min, F.Max);
      return false;
    }
    *F.Value = V;
  }
  const int32 Across = FMath::TruncToInt(Out.GridHalf * 2 / Out.Space) + 1;
  if (Across > 61) {
    OutWhy = FString::Printf(TEXT("gridSize %g at gridSpacing %g makes %d points a side; keep it to 61"), Out.GridHalf, Out.Space, Across);
    return false;
  }
  if (Out.MinThreat >= Out.MaxThreat) {
    OutWhy = FString::Printf(TEXT("minThreatDistance %g must be below maxThreatDistance %g"), Out.MinThreat, Out.MaxThreat);
    return false;
  }
  if (Out.PeekHeight <= Out.CrouchHeight) {
    OutWhy = FString::Printf(TEXT("peekHeight %g must be above crouchHeight %g: the soldier stands up to fire"), Out.PeekHeight, Out.CrouchHeight);
    return false;
  }
  if (Out.HoldJitter >= Out.Hold) {
    OutWhy = FString::Printf(TEXT("holdJitter %g must be below holdSeconds %g"), Out.HoldJitter, Out.Hold);
    return false;
  }
  return true;
}

FNames NamesFor(const UBlueprint &Soldier) {
  const FString Path = Soldier.GetOutermost()->GetName();
  const FString Folder = FPackageName::GetLongPackagePath(Path);
  const FString Name = FPackageName::GetShortName(Path);
  const auto At = [&](const FString &Asset) { return Folder / Asset + TEXT(".") + Asset; };
  return {Folder, At(TEXT("BB_") + Name), At(TEXT("BT_") + Name), At(TEXT("EQ_") + Name + TEXT("_Cover")),
          At(TEXT("EQC_") + Name + TEXT("_Threat")), At(TEXT("EQC_") + Name + TEXT("_Claims"))};
}
} // namespace McpTactics
