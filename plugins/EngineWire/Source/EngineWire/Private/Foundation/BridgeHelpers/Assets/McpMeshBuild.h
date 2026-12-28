// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"

/** While one lives, the running call builds a static mesh again. The engine then has every component that wears the mesh modified,
 *  for the baked light it may hold (UStaticMeshComponent::InvalidateLightingCacheDetailed), which marks the Blueprint a component is
 *  part of as changed. A Blueprint's part holds none, so the change journal takes that mark back (OnMarkedDirty). Heard in the
 *  core module alone. */
struct FMcpMeshBuild
{
    FMcpMeshBuild() { ++Living; }
    ~FMcpMeshBuild() { --Living; }
    FMcpMeshBuild(const FMcpMeshBuild&) = delete;
    FMcpMeshBuild& operator=(const FMcpMeshBuild&) = delete;
    inline static int32 Living = 0;
};
