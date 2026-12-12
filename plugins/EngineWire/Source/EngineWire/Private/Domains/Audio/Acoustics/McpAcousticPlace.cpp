// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticPlace.h"

#include "Domains/Volume/McpVolumeGeometry.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Safety/McpSafeOperations.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/ITransaction.h"
#include "Sound/AudioVolume.h"

#include <cmath>

namespace McpAcousticPlace
{
bool SaveAll(const TArray<UObject*>& Assets, FString& OutError)
{
    TArray<FString> Saved;
    for (int32 I = 0; I < Assets.Num(); ++I)
    {
        if (!SaveLoadedAssetThrottled(Assets[I], true))
        {
            OutError = FString::Printf(TEXT("%s could not be saved to disk: it%s stays changed in this editor session, unsaved%s."), *Assets[I]->GetPathName(),
                                       I + 1 < Assets.Num() ? TEXT(", and every output after it,") : TEXT(""),
                                       Saved.Num() ? *FString::Printf(TEXT(" (saved before it: %s)"), *FString::Join(Saved, TEXT(", "))) : TEXT(""));
            return false;
        }
        Saved.Add(Assets[I]->GetPathName());
    }
    return true;
}

FString TakeBack(FMcpScopedEditorTransaction& Transaction, UObject& Asset, bool bCreated)
{
    const FString Path = Asset.GetPathName();
    // Undoing the step puts the asset back only when the step holds its state from before the write (FindOrCreate's
    // Modify reached it) and the step is in fact undone (not when it only closes inside a caller's open one).
    const bool bRecorded = Transaction.IsRecordingUndo() && GUndo && GUndo->ContainsObject(&Asset);
    UTransactor* Trans = GEditor ? GEditor->Trans.Get() : nullptr;
    const int32 UndoneBefore = Trans ? Trans->GetUndoCount() : 0;
    Transaction.TakeBack();
    if (!bCreated)
    {
        const bool bBack = bRecorded && Trans && Trans->GetUndoCount() > UndoneBefore;
        return bBack ? FString::Printf(TEXT(" %s was left as it was."), *Path)
                     : FString::Printf(TEXT(" %s may keep part of this write in this editor session, unsaved; its file on disk is unchanged."), *Path);
    }
    return McpSafeOperations::McpDeleteAssetAndFile(Path) ? FString(TEXT(" Nothing was created."))
                                                          : FString::Printf(TEXT(" %s, created by this call, stays in this editor session, unsaved."), *Path);
}

void DescribeUndo(const FMcpScopedEditorTransaction& Transaction, const TArray<UObject*>& Saved, const TSharedPtr<FJsonObject>& Response)
{
    Transaction.DescribeInto(Response);
    const TSharedPtr<FJsonObject>* Undo = nullptr;
    if (Saved.Num() == 0 || !Transaction.IsRecordingUndo() || !Response->TryGetObjectField(TEXT("undo"), Undo) || !Undo)
    {
        return;
    }
    TArray<FString> Paths;
    for (const UObject* Asset : Saved)
    {
        Paths.Add(Asset->GetPathName());
    }
    (*Undo)->SetArrayField(TEXT("assetsKept"), McpHandlerUtils::ToJsonStringArray(Paths));
    (*Undo)->SetStringField(TEXT("note"), TEXT("Undo takes back what this call changed in the level only: the assets in assetsKept were written and saved "
                                               "before its step opened, and stay as this call left them (no undo reverts a save)."));
}

bool OwnTagged(UWorld* World, UClass* Class, const FName& Tag, TArray<AActor*>& Out, FString& OutError)
{
    for (TActorIterator<AActor> It(World, Class); It; ++It)
    {
        if (!It->Tags.Contains(Tag))
        {
            continue;
        }
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            OutError = FString::Printf(TEXT("%s, placed by an earlier compile, is in a level outside this caller's paths. Nothing was changed."), *It->GetActorLabel());
            return false;
        }
        Out.Add(*It);
    }
    return true;
}

FReplacement::FReplacement(UWorld* InWorld, const TArray<AActor*>& InOld) : World(InWorld)
{
    for (AActor* Actor : InOld)
    {
        Old.Add(Actor);
    }
}

FReplacement::~FReplacement()
{
    if (!bCommitted)
    {
        Discard(TEXT("actors"));
    }
}

FString FReplacement::Discard(const TCHAR* Placed)
{
    TArray<FString> Kept;
    for (const TWeakObjectPtr<AActor>& Actor : New)
    {
        AActor* Each = Actor.Get();
        if (Each && !World->EditorDestroyActor(Each, true))
        {
            Kept.Add(Each->GetActorLabel());
        }
    }
    New.Reset();
    return Kept.Num() == 0 ? FString::Printf(TEXT(" The level's %s were not changed."), Placed)
                           : FString::Printf(TEXT(" The editor would not destroy %s, placed by this call: they stay in the level beside the %s it had."),
                                             *FString::Join(Kept, TEXT(", ")), Placed);
}

void FReplacement::Add(AActor* Actor)
{
    New.Add(Actor);
}

void FReplacement::Commit(const TSharedPtr<FJsonObject>& Response)
{
    bCommitted = true;
    int32 Removed = 0;
    TArray<FString> Kept;
    for (const TWeakObjectPtr<AActor>& Actor : Old)
    {
        AActor* Earlier = Actor.Get();
        if (!Earlier)
        {
            continue;
        }
        if (World->EditorDestroyActor(Earlier, true))
        {
            ++Removed;
        }
        else
        {
            Kept.Add(Earlier->GetActorLabel());
        }
    }
    Response->SetNumberField(TEXT("removed"), Removed);
    Response->SetArrayField(TEXT("notRemoved"), McpHandlerUtils::ToJsonStringArray(Kept));
}

TOptional<float> NextPriority(float Highest)
{
    if (!FMath::IsFinite(Highest) || Highest >= TNumericLimits<float>::Max())
    {
        return {};
    }
    const float Next = Highest + 1.0f;
    return Next > Highest ? Next : std::nextafter(Highest, TNumericLimits<float>::Max());
}

bool PriorityFor(UWorld* World, const McpAcousticAnalysis::FResult& Result, const FBox& Box, const TArray<FName>& Tags, float& OutPriority, FString& OutError)
{
    FVector Centre, Size;
    double Yaw = 0.0;
    McpAcousticAnalysis::BoxInWorld(Result, Box, Centre, Size, Yaw);
    const FBox Bounds = FBox(-Size * 0.5, Size * 0.5).TransformBy(FTransform(FRotator(0.0, Yaw, 0.0), Centre));
    // The engine applies only the highest priority volume a listener stands in, and leaves a tie to chance: the room is
    // placed over every volume it overlaps that another compile placed (one without all of Tags), so it is what plays.
    OutPriority = 1.0f;
    for (TActorIterator<AAudioVolume> It(World); It; ++It)
    {
        bool bOwn = true;
        for (const FName& Tag : Tags)
        {
            bOwn = bOwn && It->Tags.Contains(Tag);
        }
        if (bOwn || !It->GetEnabled() || !It->GetComponentsBoundingBox(true).Intersect(Bounds) || It->GetPriority() < OutPriority)
        {
            continue;
        }
        const TOptional<float> Over = NextPriority(It->GetPriority());
        if (!Over.IsSet())
        {
            OutError = FString::Printf(TEXT("%s overlaps this room at priority %g, past which no volume outranks it. Nothing was changed."),
                                       *It->GetActorLabel(), It->GetPriority());
            return false;
        }
        OutPriority = Over.GetValue();
    }
    return true;
}

AAudioVolume* PlaceVolume(UWorld* World, const McpAcousticAnalysis::FResult& Result, const McpAcousticAnalysis::FRoomResult& Room, const FBox& Box,
                          const FString& Label, const TArray<FName>& Tags, FString& OutError)
{
    float Priority = 1.0f;
    if (!PriorityFor(World, Result, Box, Tags, Priority, OutError))
    {
        return nullptr;
    }
    FVector Centre, Size;
    double Yaw = 0.0;
    McpAcousticAnalysis::BoxInWorld(Result, Box, Centre, Size, Yaw);
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transactional;
    AAudioVolume* Volume = World->SpawnActor<AAudioVolume>(Centre, FRotator(0.0, Yaw, 0.0), Spawn);
    if (!Volume)
    {
        OutError = FString::Printf(TEXT("The Audio Volume %s could not be spawned."), *Label);
        return nullptr;
    }
    Volume->SetActorLabel(Label);
    VolumeHelpers::CreateBoxBrushForVolume(Volume, Size * 0.5);
    FInteriorSettings Interior;
    Interior.ExteriorVolume = float(Room.ExteriorVolume);
    Interior.ExteriorLPF = float(Room.ExteriorLpfHz);
    Interior.InteriorVolume = float(Room.ExteriorVolume); // the walls let as much out as in
    Interior.InteriorLPF = float(Room.ExteriorLpfHz);
    Interior.ExteriorTime = Interior.ExteriorLPFTime = Interior.InteriorTime = Interior.InteriorLPFTime = 0.5f;
    Volume->SetInteriorSettings(Interior);
    Volume->SetPriority(Priority);
    Volume->Tags.Append(Tags);
    Volume->Tags.Add(FName(*FString::Printf(TEXT("EngineWireAcousticsRoom:%d"), Room.Index)));
    return Volume;
}

FString BoxLabel(const FString& Prefix, const McpAcousticAnalysis::FRoomResult& Room, int32 Box)
{
    return Room.Boxes.Num() == 1 ? FString::Printf(TEXT("%s_Room%d"), *Prefix, Room.Index) : FString::Printf(TEXT("%s_Room%d_%d"), *Prefix, Room.Index, Box);
}
} // namespace McpAcousticPlace
