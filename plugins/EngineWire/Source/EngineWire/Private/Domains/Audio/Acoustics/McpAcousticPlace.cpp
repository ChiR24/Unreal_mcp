// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticPlace.h"

#include "Domains/Volume/McpVolumeGeometry.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Sound/AudioVolume.h"

namespace McpAcousticPlace
{
int32 RemoveTagged(UWorld* World, const FName& Tag)
{
    TArray<AActor*> Old;
    for (TActorIterator<AAudioVolume> It(World); It; ++It)
    {
        if (It->Tags.Contains(Tag))
        {
            Old.Add(*It);
        }
    }
    for (AActor* Actor : Old)
    {
        World->EditorDestroyActor(Actor, true);
    }
    return Old.Num();
}

AAudioVolume* PlaceVolume(UWorld* World, const McpAcousticAnalysis::FResult& Result, const McpAcousticAnalysis::FRoomResult& Room, const FBox& Box,
                          const FString& Label, const TArray<FName>& Tags)
{
    FVector Centre, Size;
    double Yaw = 0.0;
    McpAcousticAnalysis::BoxInWorld(Result, Box, Centre, Size, Yaw);
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transactional;
    AAudioVolume* Volume = World->SpawnActor<AAudioVolume>(Centre, FRotator(0.0, Yaw, 0.0), Spawn);
    if (!Volume)
    {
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
    Volume->SetPriority(1.0f);
    Volume->Tags.Append(Tags);
    Volume->Tags.Add(FName(*FString::Printf(TEXT("EngineWireAcousticsRoom:%d"), Room.Index)));
    return Volume;
}

FString BoxLabel(const FString& Prefix, const McpAcousticAnalysis::FRoomResult& Room, int32 Box)
{
    return Room.Boxes.Num() == 1 ? FString::Printf(TEXT("%s_Room%d"), *Prefix, Room.Index) : FString::Printf(TEXT("%s_Room%d_%d"), *Prefix, Room.Index, Box);
}
} // namespace McpAcousticPlace
