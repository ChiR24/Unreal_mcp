// Copyright (c) 2025 EngineWire Contributors
#pragma once

// What manage_asset import is asked of a figure that moves: the skeleton its animation takes or its mesh go onto, its physics
// asset, its morph targets. An FBX gets it through the FBX factory (McpMakeFbxFactory), any other file, a glTF above all, through
// the switches of the engine's newer importer (FMcpImportIntoFolder), from UE 5.7, where an import can bring its own pipelines.

#include "Animation/Skeleton.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "PhysicsEngine/PhysicsAsset.h"

struct FMcpImportRig {
  // Asked for or turned down; left out, the importer decides (a glTF brings its takes).
  TOptional<bool> Animations;
  FString SkeletonPath;
  // With SkeletonPath: the skeletal mesh bound to that skeleton, not the takes alone.
  bool bImportMesh = false;
  TOptional<bool> CreatePhysicsAsset;
  FString PhysicsAssetPath;
  TOptional<bool> ImportMorphTargets;
  // What the two paths name, found by Load.
  USkeleton *Skeleton = nullptr;
  UPhysicsAsset *Physics = nullptr;

  bool Any() const {
    return Animations.Get(false) || !SkeletonPath.IsEmpty() || bImportMesh || CreatePhysicsAsset.IsSet() ||
           !PhysicsAssetPath.IsEmpty() || ImportMorphTargets.IsSet();
  }
  bool TakesAlone() const { return !SkeletonPath.IsEmpty() && !bImportMesh; }

  // False with the reason where a path names nothing of its kind. Falling back to a mesh import there would answer a request to
  // bring a take onto a named rig with an unrelated asset, and call it success.
  bool Load(FString &OutError, FString &OutErrorCode) {
    Skeleton = SkeletonPath.IsEmpty() ? nullptr : LoadObject<USkeleton>(nullptr, *SkeletonPath);
    Physics = PhysicsAssetPath.IsEmpty() ? nullptr : LoadObject<UPhysicsAsset>(nullptr, *PhysicsAssetPath);
    if (!Skeleton && !SkeletonPath.IsEmpty()) {
      OutError = FString::Printf(TEXT("No Skeleton at %s"), *SkeletonPath);
      OutErrorCode = TEXT("SKELETON_NOT_FOUND");
    } else if (!Physics && !PhysicsAssetPath.IsEmpty()) {
      OutError = FString::Printf(TEXT("No Physics Asset at %s"), *PhysicsAssetPath);
      OutErrorCode = TEXT("PHYSICS_ASSET_NOT_FOUND");
    }
    return OutError.IsEmpty();
  }
};

inline FMcpImportRig McpReadImportRig(const TSharedPtr<FJsonObject> &Payload) {
  FMcpImportRig Rig;
  Rig.SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
  Rig.bImportMesh = GetJsonBoolField(Payload, TEXT("importMesh"), false);
  Rig.PhysicsAssetPath = GetJsonStringField(Payload, TEXT("physicsAssetPath"));
  const auto Asked = [&Payload](const TCHAR *Field) {
    bool bValue = false;
    return Payload.IsValid() && Payload->TryGetBoolField(Field, bValue) ? TOptional<bool>(bValue) : TOptional<bool>();
  };
  Rig.Animations = Asked(TEXT("importAnimations"));
  Rig.CreatePhysicsAsset = Asked(TEXT("createPhysicsAsset"));
  Rig.ImportMorphTargets = Asked(TEXT("importMorphTargets"));
  return Rig;
}
