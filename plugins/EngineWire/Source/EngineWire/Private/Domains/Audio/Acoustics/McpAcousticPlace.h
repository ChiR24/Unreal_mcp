// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

class AAudioVolume;
class UWorld;

// Placing what a room compiles to: an asset a prefix owns (kept and refilled on a rerun) and an Audio Volume over one
// of the room's boxes, its interior settings from the room's walls and openings, tagged so a rerun replaces it.
namespace McpAcousticPlace
{
/** The asset Folder/Name of class T: the one already there (Modify'd, for its values to be replaced) or a new one. */
template <typename T>
T* FindOrCreate(const FString& Folder, const FString& Name, FString& OutError, FString& OutCode)
{
    const FString PackagePath = Folder / Name;
    if (T* Existing = LoadObject<T>(nullptr, *(PackagePath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet))
    {
        Existing->Modify();
        return Existing;
    }
    UPackage* Package = McpCreatePackageForNewAsset(PackagePath, OutError, OutCode);
    return Package ? NewObject<T>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
}

/** Destroys the Audio Volumes carrying Tag; how many. */
int32 RemoveTagged(UWorld* World, const FName& Tag);

/** An Audio Volume over Box (in the room grid's frame) with the room's interior settings and Tags, its priority 1 or
 *  one over the highest volume it overlaps that does not carry all of Tags (another compile's), so it is what plays. */
AAudioVolume* PlaceVolume(UWorld* World, const McpAcousticAnalysis::FResult& Result, const McpAcousticAnalysis::FRoomResult& Room, const FBox& Box,
                          const FString& Label, const TArray<FName>& Tags);

/** Label for box B of a room, Prefix_Room<i> when it has one box, Prefix_Room<i>_<b> when more. */
FString BoxLabel(const FString& Prefix, const McpAcousticAnalysis::FRoomResult& Room, int32 Box);
} // namespace McpAcousticPlace
