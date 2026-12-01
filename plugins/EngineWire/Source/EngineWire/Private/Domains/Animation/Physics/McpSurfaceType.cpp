// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Animation/Physics/McpSurfaceType.h"

#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/PhysicsSettings.h"

namespace McpSurfaceTypes {
int32 Index(const FString &Key) {
  const int32 Max = static_cast<int32>(EPhysicalSurface::SurfaceType_Max); // one past SurfaceType62
  if (Key.IsNumeric()) {
    const int32 N = FCString::Atoi(*Key);
    return N >= 0 && N < Max ? N : INDEX_NONE;
  }
  if (Key == TEXT("Default") || Key == TEXT("SurfaceType_Default")) {
    return 0;
  }
  if (Key.StartsWith(TEXT("SurfaceType")) && Key.Mid(11).IsNumeric()) {
    return Index(Key.Mid(11));
  }
  for (const FPhysicalSurfaceName &Named : GetDefault<UPhysicsSettings>()->PhysicalSurfaces) {
    if (Named.Name.ToString() == Key) {
      return static_cast<int32>(Named.Type.GetValue());
    }
  }
  return INDEX_NONE;
}

FString Name(int32 Index) {
  for (const FPhysicalSurfaceName &Named : GetDefault<UPhysicsSettings>()->PhysicalSurfaces) {
    if (static_cast<int32>(Named.Type.GetValue()) == Index && !Named.Name.IsNone()) {
      return Named.Name.ToString();
    }
  }
  return Index == 0 ? FString(TEXT("Default")) : FString::Printf(TEXT("SurfaceType%d"), Index);
}
} // namespace McpSurfaceTypes
