// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

class AActor;
class AAudioVolume;
class FJsonObject;
class FMcpScopedEditorTransaction;
class UWorld;

namespace McpAudioOutputs
{
class FOutputs;
}

// Placing what a room compiles to: an Audio Volume over one of the room's boxes, its interior settings from the room's
// walls and openings, tagged so a rerun replaces it; and, for every audio compiler, a write's outputs taken back.
namespace McpAcousticPlace
{
/** After a write into the outputs stopped part way: the step is taken back (FMcpScopedEditorTransaction::TakeBack, an undo
 *  of the call's own step), then every output put back from the state kept when it was taken (FOutputs::Restore), which
 *  does not depend on undo: inside a caller's open transaction, or with undo off, each is as it was all the same. What
 *  the reply says of them. */
FString TakeBack(FMcpScopedEditorTransaction& Transaction, McpAudioOutputs::FOutputs& Outputs);

/** The undo block of a compile that wrote and saved Saved outside its step: the step's own (DescribeInto) and, while it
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

/** The indoor rooms of Result it could not read (no reverb fitted) that an earlier compile's volumes play a reverb over
 *  today (Covered: whether one of them does at a point), tested on each room's coverage samples: a rerun that replaces
 *  those volumes would leave these rooms without the reverb they have. A room that never had one is not among them
 *  (it is reported unchecked, as on a first compile). A room's boxes hold only its own cells, so no new volume of
 *  another room covers its air again. */
TArray<const McpAcousticAnalysis::FRoomResult*> LosingReverb(const McpAcousticAnalysis::FResult& Result, TFunctionRef<bool(const FVector&)> Covered);

/** Whether one of Old (Audio Volumes an earlier compile placed) is enabled and applies a reverb at At. */
bool PlaysReverbAt(const TArray<AActor*>& Old, const FVector& At);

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
