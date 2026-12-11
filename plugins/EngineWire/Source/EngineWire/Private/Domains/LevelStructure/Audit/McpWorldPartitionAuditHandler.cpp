// Copyright (c) 2025 EngineWire Contributors
//
// manage_level_structure audit_world_partition (McpWorldPartitionAudit.h): the editor world's runtime grids and actors
// read into McpWorldPartitionAudit. Grids come from the spatial hash's Grids, or the hash set's runtime partitions with a
// cell size (a partition without one, persistent or level streaming, loads its actors with the level). Actors come from
// the actor descriptors (5.4+, every actor whether loaded or not), else from the actors loaded in the editor.

#include "Domains/LevelStructure/Audit/McpWorldPartitionAudit.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/PlatformTime.h"
#include "WorldPartition/HLOD/HLODActor.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeHash.h"
#if MCP_HAS_WP_ACTOR_DESC_INSTANCE
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#endif

namespace McpWorldPartitionAudit
{
namespace
{
// The first of Names that Type has as a number, read from Container; Default when none.
double Number(const UStruct* Type, const void* Container, std::initializer_list<const TCHAR*> Names, double Default)
{
    for (const TCHAR* Name : Names)
    {
        if (const FNumericProperty* Property = CastField<FNumericProperty>(Type ? Type->FindPropertyByName(Name) : nullptr))
        {
            const void* Value = Property->ContainerPtrToValuePtr<void>(Container);
            return Property->IsFloatingPoint() ? Property->GetFloatingPointPropertyValue(Value) : double(Property->GetSignedIntPropertyValue(Value));
        }
    }
    return Default;
}

bool Flag(const UStruct* Type, const void* Container, const TCHAR* Name)
{
    const FBoolProperty* Property = CastField<FBoolProperty>(Type ? Type->FindPropertyByName(Name) : nullptr);
    return Property && Property->GetPropertyValue_InContainer(Container);
}

FString Text(const UStruct* Type, const void* Container, const TCHAR* Name)
{
    const FNameProperty* Property = CastField<FNameProperty>(Type ? Type->FindPropertyByName(Name) : nullptr);
    return Property ? Property->GetPropertyValue_InContainer(Container).ToString() : FString();
}

// Each row of the hash's grid array, as a grid; a row with no cell size gets CellSize 0 (not spatial).
void ReadGrids(const UObject* Hash, TArray<FGrid>& Out)
{
    const FArrayProperty* Rows = CastField<FArrayProperty>(Hash->GetClass()->FindPropertyByName(TEXT("Grids")));
    const bool bSet = Rows == nullptr;
    Rows = Rows ? Rows : CastField<FArrayProperty>(Hash->GetClass()->FindPropertyByName(TEXT("RuntimePartitions")));
    const FStructProperty* Inner = Rows ? CastField<FStructProperty>(Rows->Inner) : nullptr;
    if (!Inner)
    {
        return;
    }
    FScriptArrayHelper Array(Rows, Rows->ContainerPtrToValuePtr<void>(Hash));
    for (int32 Index = 0; Index < Array.Num(); ++Index)
    {
        const void* Row = Array.GetRawPtr(Index);
        FGrid& Grid = Out.AddDefaulted_GetRef();
        Grid.Name = Text(Inner->Struct, Row, bSet ? TEXT("Name") : TEXT("GridName"));
        const UStruct* Type = Inner->Struct;
        const void* Holder = Row;
        if (bSet)
        {
            const FObjectPropertyBase* Layer = CastField<FObjectPropertyBase>(Inner->Struct->FindPropertyByName(TEXT("MainLayer")));
            const UObject* Main = Layer ? Layer->GetObjectPropertyValue_InContainer(Row) : nullptr;
            Type = Main ? Main->GetClass() : nullptr;
            Holder = Main;
        }
        Grid.CellSize = Holder ? Number(Type, Holder, {TEXT("CellSize")}, 0.0) : 0.0;
        Grid.LoadingRange = Holder ? Number(Type, Holder, {TEXT("LoadingRange")}, 0.0) : 0.0;
        Grid.bBlockOnSlowStreaming = Holder && Flag(Type, Holder, TEXT("bBlockOnSlowStreaming"));
    }
}

struct FReader
{
    FProblem& Problem;
    bool bDefaultHlod = false;

    void Add(const FString& Name, FName GridName, const FBox& Bounds, bool bSpatial, bool bRelevant, bool bLayer)
    {
        FActor& Actor = Problem.Actors.AddDefaulted_GetRef();
        Actor.Name = Name;
        Actor.GridName = GridName.ToString();
        // No grid named: the first one. A hash set partition may be named with its layer after a dot.
        FString Partition = Actor.GridName;
        Partition.Split(TEXT("."), &Partition, nullptr);
        Actor.Grid = GridName.IsNone() ? 0 : Problem.Grids.IndexOfByPredicate([&](const FGrid& Grid) { return Grid.Name == Actor.GridName || Grid.Name == Partition; });
        Actor.Grid = Problem.Grids.IsValidIndex(Actor.Grid) || !GridName.IsNone() ? Actor.Grid : INDEX_NONE;
        Actor.bSpatial = bSpatial && (!Problem.Grids.IsValidIndex(Actor.Grid) || Problem.Grids[Actor.Grid].CellSize > 0.0);
        Actor.Bounds = Bounds.IsValid ? FBox2D(FVector2D(Bounds.Min), FVector2D(Bounds.Max)) : FBox2D(ForceInit);
        Actor.bHlodRelevant = bRelevant;
        Actor.bHlodLayer = bLayer || bDefaultHlod;
    }
};
} // namespace

bool Handle(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Began = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    UWorldPartition* Partition = World ? World->GetWorldPartition() : nullptr;
    if (!Partition || !Partition->RuntimeHash)
    {
        Bridge->SendAutomationError(Socket, RequestId, World ? TEXT("This level does not use World Partition.") : TEXT("No editor world."),
            World ? TEXT("WORLD_PARTITION_NOT_ENABLED") : TEXT("NO_WORLD"));
        return true;
    }
    // Every World Partition actor belongs to the open level: a path-restricted caller outside it is not shown its actors.
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(World->PersistentLevel))
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("The open level is outside the paths this caller may use."), TEXT("PATH_NOT_PERMITTED"));
        return true;
    }
    FProblem Problem;
    Problem.Speed = FMath::Max(GetJsonNumberField(Payload, TEXT("speed"), 0.0), 0.0);
    Problem.StreamSeconds = FMath::Max(GetJsonNumberField(Payload, TEXT("streamSeconds"), 0.0), 0.0);
    Problem.HotspotFactor = FMath::Max(GetJsonNumberField(Payload, TEXT("hotspotFactor"), 4.0), 1.0);
    Problem.HotspotMin = FMath::Max(int32(GetJsonNumberField(Payload, TEXT("hotspotMin"), 50.0)), 1);
    Problem.MaxAlwaysLoaded = FMath::Max(int32(GetJsonNumberField(Payload, TEXT("maxAlwaysLoaded"), 200.0)), 0);
    ReadGrids(Partition->RuntimeHash, Problem.Grids);
    FReader Reader{Problem};
    const FObjectPropertyBase* Default = CastField<FObjectPropertyBase>(UWorldPartition::StaticClass()->FindPropertyByName(TEXT("DefaultHLODLayer")));
    Reader.bDefaultHlod = Default && Default->GetObjectPropertyValue_InContainer(Partition) != nullptr;
#if MCP_HAS_WP_ACTOR_DESC_INSTANCE
    const TCHAR* Source = TEXT("actor descriptors");
    FWorldPartitionHelpers::ForEachActorDescInstance(Partition, [&](const FWorldPartitionActorDescInstance* Desc)
    {
        const UClass* Class = Desc->GetActorNativeClass();
        if (Class && Class->IsChildOf(AWorldPartitionHLOD::StaticClass()))
        {
            ++Problem.HlodActors;
            return true;
        }
        const FName Label = Desc->GetActorLabel();
        Reader.Add(Label.IsNone() ? Desc->GetActorName().ToString() : Label.ToString(), Desc->GetRuntimeGrid(), Desc->GetRuntimeBounds(),
                   Desc->GetIsSpatiallyLoaded(), Desc->GetActorIsHLODRelevant(), Desc->GetHLODLayer().IsValid());
        return true;
    });
#else
    const TCHAR* Source = TEXT("loaded actors");
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->IsA<AWorldPartitionHLOD>())
        {
            ++Problem.HlodActors;
            continue;
        }
        Reader.Add(It->GetActorLabel(), It->GetRuntimeGrid(), It->GetStreamingBounds(), It->GetIsSpatiallyLoaded(), It->IsHLODRelevant(), It->GetHLODLayer() != nullptr);
    }
#endif
    FString AuditError;
    const FResult Result = Audit(Problem, &AuditError);
    if (!AuditError.IsEmpty())
    {
        Bridge->SendAutomationError(Socket, RequestId, AuditError, TEXT("INTERNAL_ERROR"));
        return true;
    }

    TArray<TSharedPtr<FJsonValue>> Grids;
    for (int32 Index = 0; Index < Problem.Grids.Num(); ++Index)
    {
        const FGrid& Grid = Problem.Grids[Index];
        const FGridStats& Stats = Result.Grids[Index];
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Grid.Name);
        Row->SetNumberField(TEXT("cellSize"), Grid.CellSize);
        Row->SetNumberField(TEXT("loadingRange"), Grid.LoadingRange);
        Row->SetBoolField(TEXT("blockOnSlowStreaming"), Grid.bBlockOnSlowStreaming);
        Row->SetNumberField(TEXT("actors"), Stats.Actors);
        Row->SetNumberField(TEXT("occupiedCells"), Stats.OccupiedCells);
        Row->SetNumberField(TEXT("maxCellActors"), Stats.MaxCellActors);
        Row->SetNumberField(TEXT("meanCellActors"), FMath::RoundToDouble(Stats.MeanCellActors * 10.0) / 10.0);
        Row->SetNumberField(TEXT("loadedCells"), Stats.LoadedCells);
        Row->SetNumberField(TEXT("loadedAreaRatio"), FMath::RoundToDouble(Stats.LoadedAreaRatio * 100.0) / 100.0);
        Row->SetNumberField(TEXT("peakLoadedActors"), Stats.PeakLoadedActors);
        Row->SetNumberField(TEXT("promotedActors"), Stats.Promoted);
        Row->SetNumberField(TEXT("hlodRelevant"), Stats.HlodRelevant);
        Row->SetNumberField(TEXT("withoutHlod"), Stats.WithoutHlod);
        if (Problem.Speed > 0.0)
        {
            Row->SetNumberField(TEXT("cellsPerSecond"), FMath::RoundToDouble(Stats.CellsPerSecond * 100.0) / 100.0);
            Row->SetNumberField(TEXT("actorsPerSecond"), FMath::RoundToDouble(Stats.ActorsPerSecond * 100.0) / 100.0);
            Row->SetNumberField(TEXT("secondsToReach"), FMath::RoundToDouble(Stats.SecondsToReach * 1000.0) / 1000.0);
        }
        Grids.Add(MakeShared<FJsonValueObject>(Row));
    }
    TArray<TSharedPtr<FJsonValue>> Issues;
    int32 Defects = 0;
    for (const FIssue& Issue : Result.Issues)
    {
        Defects += Issue.bDefect ? 1 : 0;
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), Issue.Kind);
        Row->SetBoolField(TEXT("defect"), Issue.bDefect);
        Row->SetStringField(TEXT("subject"), Issue.Subject);
        Row->SetStringField(TEXT("detail"), Issue.Detail);
        Issues.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    Out->SetStringField(TEXT("verdict"), Defects > 0 ? TEXT("issues") : TEXT("clean"));
    Out->SetStringField(TEXT("hashType"), Partition->RuntimeHash->GetClass()->GetName());
    Out->SetArrayField(TEXT("grids"), Grids);
    Out->SetArrayField(TEXT("issues"), Issues);
    Out->SetNumberField(TEXT("defects"), Defects);
    Out->SetNumberField(TEXT("actorsRead"), Problem.Actors.Num());
    Out->SetStringField(TEXT("actorSource"), Source);
    Out->SetNumberField(TEXT("alwaysLoaded"), Result.AlwaysLoaded);
    Out->SetNumberField(TEXT("hlodActors"), Problem.HlodActors);
    Out->SetBoolField(TEXT("defaultHlodLayer"), Reader.bDefaultHlod);
    Out->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    Bridge->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%d defect(s) and %d note(s) over %d grid(s) and %d actor(s) (%s)."), Defects, Result.Issues.Num() - Defects, Problem.Grids.Num(), Problem.Actors.Num(), Source), Out);
    return true;
}
} // namespace McpWorldPartitionAudit
