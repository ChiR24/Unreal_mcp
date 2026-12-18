// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Animation/Physics/McpSurfaceType.h"

#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/PhysicsSettings.h"

namespace McpSurfaceTypes {
namespace {
// An index as written: one or two digits and nothing else. FString::IsNumeric also takes a sign and a fraction, and
// Atoi wraps a number past int32, so "1.5", "+5" or "4294967297" would each have named surface 1 or 5.
bool IsIndex(const FString &Key) {
  if (Key.IsEmpty() || Key.Len() > 2) {
    return false;
  }
  for (const TCHAR Char : Key) {
    if (Char < TEXT('0') || Char > TEXT('9')) {
      return false;
    }
  }
  return true;
}
} // namespace

int32 Index(const FString &Key) {
  const int32 Max = static_cast<int32>(EPhysicalSurface::SurfaceType_Max); // one past SurfaceType62
  if (IsIndex(Key)) {
    const int32 N = FCString::Atoi(*Key);
    return N < Max ? N : INDEX_NONE;
  }
  if (Key == TEXT("Default") || Key == TEXT("SurfaceType_Default")) {
    return 0;
  }
  if (Key.StartsWith(TEXT("SurfaceType")) && IsIndex(Key.Mid(11))) {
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
