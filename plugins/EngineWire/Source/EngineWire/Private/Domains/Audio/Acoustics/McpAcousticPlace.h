// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"

class AActor;
class AAudioVolume;
class FJsonObject;
class FMcpScopedEditorTransaction;
class UWorld;

// Placing what a room compiles to: an asset a prefix owns (kept and refilled on a rerun) and an Audio Volume over one
// of the room's boxes, its interior settings from the room's walls and openings, tagged so a rerun replaces it.
namespace McpAcousticPlace
{
/** Whether a compile may write the asset Folder/Name of class T: McpCheckOwnOutputPath (engine content, the caller's
 *  paths, a name the engine stops on, another kind of asset there), asked of every output before anything changes. */
template <typename T>
bool CheckOutput(const FString& Folder, const FString& Name, FString& OutError, FString& OutCode)
{
    UObject* Existing = nullptr;
    return McpCheckOwnOutputPath(Folder / Name, T::StaticClass(), nullptr, Existing, OutError, OutCode);
}

/** The asset Folder/Name of class T once CheckOutput allows it: the one an earlier compile left there (made
 *  transactional, as the transaction gate makes an asset it records, and Modify'd, so an open step records it before its
 *  values are replaced) or a new one; null with OutError and OutCode when it may not be written. */
template <typename T>
T* FindOrCreate(const FString& Folder, const FString& Name, FString& OutError, FString& OutCode)
{
    const FString PackagePath = Folder / Name;
    UObject* Existing = nullptr;
    if (!McpCheckOwnOutputPath(PackagePath, T::StaticClass(), nullptr, Existing, OutError, OutCode))
    {
        return nullptr;
    }
    if (T* Own = Cast<T>(Existing))
    {
        Own->SetFlags(RF_Transactional);
        Own->Modify();
        return Own;
    }
    UPackage* Package = McpCreatePackageForNewAsset(PackagePath, OutError, OutCode);
    return Package ? NewObject<T>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
}

/** Each of Assets saved in turn (SaveLoadedAssetThrottled, forced); false at the first that could not be written, with
 *  OutError naming it and those saved before it (it and the rest stay changed in this editor session, unsaved). */
bool SaveAll(const TArray<UObject*>& Assets, FString& OutError);

/** After a write into Asset stopped part way: the step is taken back (FMcpScopedEditorTransaction::TakeBack), and one the
 *  call created (bCreated) is deleted. What the reply says of it: an asset that was there is said to be as it was only
 *  when the step recorded it and was undone; otherwise it may keep part of the write in this editor session, unsaved. */
FString TakeBack(FMcpScopedEditorTransaction& Transaction, UObject& Asset, bool bCreated);

/** The undo block of a compile that saved Saved before its step opened: the step's own (DescribeInto) and, while it
 *  records undo, the saved assets it leaves out (assetsKept, with a note): no undo reverts a save. */
void DescribeUndo(const FMcpScopedEditorTransaction& Transaction, const TArray<UObject*>& Saved, const TSharedPtr<FJsonObject>& Response);

/** The actors of Class carrying Tag (what an earlier compile placed); false with OutError when one is in a level outside
 *  a path-restricted caller's paths. */
bool OwnTagged(UWorld* World, UClass* Class, const FName& Tag, TArray<AActor*>& Out, FString& OutError);

/** A rerun's replacement of the actors an earlier compile placed: each new one is Added as it is placed, and the old ones
 *  are destroyed only by Commit, once every new one stands. Left without Commit (a refusal part way), it destroys the new
 *  ones instead, so the level keeps what it had. An actor counts as gone only when the editor destroyed it. */
class FReplacement
{
public:
    FReplacement(UWorld* InWorld, const TArray<AActor*>& InOld);
    ~FReplacement();
    FReplacement(const FReplacement&) = delete;
    FReplacement& operator=(const FReplacement&) = delete;
    void Add(AActor* Actor);
    /** Destroys the old actors: Response's removed counts those the editor destroyed, and notRemoved names (by label)
     *  each it kept, which stays in the level beside what replaced it. */
    void Commit(const TSharedPtr<FJsonObject>& Response);
    /** Destroys the new actors now (a refusal part way, before what they use is put back); the old ones stay. What the
     *  reply says of the level, starting with a space: that its Placed (volumes, emitters) were not changed, or which
     *  of the new ones the editor would not destroy. */
    FString Discard(const TCHAR* Placed);

private:
    UWorld* World;
    TArray<TWeakObjectPtr<AActor>> Old, New;
    bool bCommitted = false;
};

/** The lowest priority over Highest: one more, or the next float where one more rounds back to it (from 2^24 on);
 *  unset when Highest is the last finite float (or not finite), past which no volume outranks it. */
TOptional<float> NextPriority(float Highest);

/** The priority an Audio Volume over Box (in the room grid's frame) needs to be what plays there: 1, or NextPriority of
 *  the highest enabled volume it overlaps that does not carry all of Tags (another compile's); false with OutError when
 *  none is high enough. Asked of every box before anything changes. */
bool PriorityFor(UWorld* World, const McpAcousticAnalysis::FResult& Result, const FBox& Box, const TArray<FName>& Tags, float& OutPriority, FString& OutError);

/** An Audio Volume over Box (in the room grid's frame) with the room's interior settings and Tags, at PriorityFor's
 *  priority, so it is what plays; null with OutError (nothing spawned) when no priority is high enough or the spawn
 *  failed. */
AAudioVolume* PlaceVolume(UWorld* World, const McpAcousticAnalysis::FResult& Result, const McpAcousticAnalysis::FRoomResult& Room, const FBox& Box,
                          const FString& Label, const TArray<FName>& Tags, FString& OutError);

/** Label for box B of a room, Prefix_Room<i> when it has one box, Prefix_Room<i>_<b> when more. */
FString BoxLabel(const FString& Prefix, const McpAcousticAnalysis::FRoomResult& Room, int32 Box);
} // namespace McpAcousticPlace
