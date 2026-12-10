// Copyright (c) 2025 EngineWire Contributors
//
// The StateTree and entity config populate_lanes makes (McpLaneAgentsAssets.cpp), and the engine's check of the config.

#pragma once

#include "Agents/McpLaneAgents.h"

class FJsonObject;
class UMassEntityConfigAsset;
class UMassEntityTraitBase;
class UStateTree;
class UStaticMesh;
class UWorld;

namespace McpLaneAgents
{
// The wander tree at PackageName (made, or rebuilt in place), compiled; null with Errors when it is not.
UStateTree* MakeTree(const FString& PackageName, TArray<FString>& Errors);

// The lane agent config at PackageName (made, or its traits replaced) running Tree, sized and drawn as Profile.
UMassEntityConfigAsset* MakeConfig(const FString& PackageName, UStateTree* Tree, const FProfile& Profile, TArray<FString>& Errors);

// How the visualization trait draws an agent: an instance of Mesh, placed and scaled as Profile says, at every detail
// level that is drawn at all (McpLaneAgentsLook.cpp).
void SetLook(UMassEntityTraitBase& Trait, UStaticMesh& Mesh, const FProfile& Profile);

// The instanced mesh usage for the materials Profile's mesh is drawn with, saved; Out gets materialUsageSet and
// materialUsageMissing. Returns how many materials are still without it.
int32 EnsureLookUsage(const FProfile& Profile, FJsonObject& Out);

// The engine builds the config's entity template for World; false with its messages when a trait lacks what it needs.
bool Validate(UMassEntityConfigAsset& Config, const UWorld& World, TArray<FString>& Messages);
} // namespace McpLaneAgents
