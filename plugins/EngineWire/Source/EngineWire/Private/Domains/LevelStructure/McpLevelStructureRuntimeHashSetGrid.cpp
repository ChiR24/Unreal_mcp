#include "Domains/LevelStructure/McpLevelStructureActions.h"
#include "Domains/LevelStructure/McpLevelStructureEditorWorld.h"

#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "UObject/UnrealType.h"
#if MCP_HAS_WP_RUNTIME_HASH_SET
#include "WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSet.h"
#endif

#if MCP_HAS_WP_RUNTIME_HASH_SET
namespace McpLevelStructure
{

bool HandleConfigureRuntimeHashSetGrid(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket,
    const TSharedPtr<FJsonObject>& Payload,
    UWorld* World,
    UWorldPartitionRuntimeHashSet* HashSet,
    const FString& GridName,
    int32 GridCellSize,
    float LoadingRange,
    bool bCreateIfMissing)
{
    // For HashSet, we use the RuntimePartitions API instead of Grids
    // RuntimePartitions is an array of FWorldPartitionRuntimePartition
    FProperty* PartitionsProperty = HashSet->GetClass()->FindPropertyByName(TEXT("RuntimePartitions"));
    if (!PartitionsProperty)
    {
        Subsystem->SendAutomationError(Socket, RequestId,
            TEXT("Could not find RuntimePartitions property on RuntimeHashSet"), TEXT("REFLECTION_FAILED"));
        return true;
    }

    FArrayProperty* ArrayProp = CastField<FArrayProperty>(PartitionsProperty);
    if (!ArrayProp)
    {
        Subsystem->SendAutomationError(Socket, RequestId,
            TEXT("RuntimePartitions property is not an array"), TEXT("REFLECTION_FAILED"));
        return true;
    }

    void* PartitionsArrayPtr = PartitionsProperty->ContainerPtrToValuePtr<void>(HashSet);
    FScriptArrayHelper ArrayHelper(ArrayProp, PartitionsArrayPtr);

    FName TargetPartitionName = GridName.IsEmpty() ? FName(TEXT("MainPartition")) : FName(*GridName);

    FStructProperty* StructProp = CastField<FStructProperty>(ArrayProp->Inner);
    if (!StructProp)
    {
        Subsystem->SendAutomationError(Socket, RequestId,
            TEXT("RuntimePartitions array element is not a struct"), TEXT("REFLECTION_FAILED"));
        return true;
    }
    UStruct* PartitionStruct = StructProp->Struct;

    FNameProperty* NameProp = CastField<FNameProperty>(PartitionStruct->FindPropertyByName(TEXT("Name")));
    // Without a Name field no row can be matched, and a created row could never be found again.
    if (!NameProp)
    {
        Subsystem->SendAutomationError(Socket, RequestId,
            TEXT("RuntimePartitions rows have no Name field on this engine version"), TEXT("INVALID_PARTITION_STRUCTURE"));
        return true;
    }
    int32 Index = INDEX_NONE;
    for (int32 i = 0; i < ArrayHelper.Num(); ++i)
    {
        if (NameProp->GetPropertyValue_InContainer(ArrayHelper.GetRawPtr(i)) == TargetPartitionName)
        {
            Index = i;
            break;
        }
    }
    // No grid named: the level's first runtime partition, as on a grid hash. The engine's OpenWorld template names its
    // row otherwise, so MainPartition alone missed it; MainPartition stays the name of a row made on an empty hash set.
    if (Index == INDEX_NONE && GridName.IsEmpty() && ArrayHelper.Num() > 0)
    {
        Index = 0;
        TargetPartitionName = NameProp->GetPropertyValue_InContainer(ArrayHelper.GetRawPtr(0));
    }
    if (Index == INDEX_NONE && !bCreateIfMissing)
    {
        Subsystem->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("Grid '%s' not found in RuntimeHashSet; pass createIfMissing true to add it"), *TargetPartitionName.ToString()),
            TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // An existing row changes only in what was sent: the defaults of the fields left out overwrote its own values.
    const bool bSetRange = Index == INDEX_NONE || Payload->HasField(TEXT("loadingRange"));
    const bool bSetCellSize = Index == INDEX_NONE || Payload->HasField(TEXT("gridCellSize"));
    if (!bSetRange && !bSetCellSize)
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Partition '%s' found; pass "
            "gridCellSize or loadingRange to change it. Nothing was changed."), *TargetPartitionName.ToString()),
            TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // One undo step for the row and its grid layer, closed before the level is saved.
    TUniquePtr<FMcpScopedEditorTransaction> PartitionStep = MakeUnique<FMcpScopedEditorTransaction>(
        FText::FromString(TEXT("Configure World Partition Grid")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>{HashSet});
    HashSet->Modify();
    const bool bCreated = Index == INDEX_NONE;
    if (bCreated)
    {
        Index = ArrayHelper.AddValue();
        NameProp->SetPropertyValue_InContainer(ArrayHelper.GetRawPtr(Index), TargetPartitionName);
    }

    // The first of Names that Owner has as a numeric property, set on Container to Value.
    auto SetNumber = [](const UStruct* Owner, void* Container, std::initializer_list<const TCHAR*> Names, double Value)
    {
        for (const TCHAR* Name : Names)
        {
            if (FNumericProperty* Prop = CastField<FNumericProperty>(Owner->FindPropertyByName(Name)))
            {
                void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Container);
                if (Prop->IsFloatingPoint())
                {
                    Prop->SetFloatingPointPropertyValue(ValuePtr, Value);
                }
                else
                {
                    Prop->SetIntPropertyValue(ValuePtr, static_cast<int64>(Value));
                }
                return true;
            }
        }
        return false;
    };
    bool bLoadingRangeApplied = false;
    bool bCellSizeApplied = false;
    // The grid settings live on the row's MainLayer partition object (a new row has none yet).
    void* Row = ArrayHelper.GetRawPtr(Index);
    FObjectPropertyBase* LayerProp = CastField<FObjectPropertyBase>(PartitionStruct->FindPropertyByName(TEXT("MainLayer")));
    UObject* MainLayer = LayerProp ? LayerProp->GetObjectPropertyValue_InContainer(Row) : nullptr;
    // A row made here gets the grid layer the editor gives a new partition (World Settings' default row is an
    // RuntimePartitionLHGrid named like it): without one it holds no cell size or range, and nothing streams by it.
    UClass* GridClass = FindObject<UClass>(nullptr, TEXT("/Script/Engine.RuntimePartitionLHGrid"));
    if (bCreated && !MainLayer && LayerProp && GridClass && GridClass->IsChildOf(LayerProp->PropertyClass))
    {
        MainLayer = NewObject<UObject>(HashSet, GridClass, NAME_None, RF_Transactional);
        if (FNameProperty* LayerName = CastField<FNameProperty>(GridClass->FindPropertyByName(TEXT("Name"))))
        {
            LayerName->SetPropertyValue_InContainer(MainLayer, TargetPartitionName);
        }
        LayerProp->SetObjectPropertyValue_InContainer(Row, MainLayer);
    }
    if (MainLayer)
    {
        // The hash set makes a row's layer without RF_Transactional; given it, undo restores the layer's values too.
        MainLayer->SetFlags(RF_Transactional);
        MainLayer->Modify();
    }
    auto SetField = [&](std::initializer_list<const TCHAR*> Names, double Value)
    {
        return SetNumber(PartitionStruct, Row, Names, Value) ||
               (MainLayer && SetNumber(MainLayer->GetClass(), MainLayer, Names, Value));
    };
    bLoadingRangeApplied = bSetRange && SetField({TEXT("LoadingRange")}, LoadingRange);
    bCellSizeApplied = bSetCellSize && SetField({TEXT("CellSize"), TEXT("GridSize")}, GridCellSize);
    // A row with no grid layer holds neither value: it answered success with both flags false, and a created row
    // stayed in the hash set with nothing to stream by.
    if (!bLoadingRangeApplied && !bCellSizeApplied)
    {
        if (bCreated)
        {
            ArrayHelper.RemoveValues(Index);
        }
        PartitionStep->Cancel(); // nothing was set
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Partition '%s' has no grid layer to hold a "
            "cell size or loading range%s. Give it a Main Layer under World Settings > World Partition > Runtime Partitions, then "
            "retry."), *TargetPartitionName.ToString(), bCreated ? TEXT(" (a new row is made without one, so it was taken back)") : TEXT("")),
            TEXT("PARTITION_HAS_NO_LAYER"));
        return true;
    }

    HashSet->MarkPackageDirty();

    TSharedPtr<FJsonObject> ResponseJson = McpHandlerUtils::CreateResultObject();
    McpHandlerUtils::AddVerification(ResponseJson, World);
    ResponseJson->SetBoolField(TEXT("success"), true);
    ResponseJson->SetStringField(TEXT("hashType"), TEXT("RuntimeHashSet"));
    ResponseJson->SetStringField(TEXT("partitionName"), TargetPartitionName.ToString());
    if (bLoadingRangeApplied)
    {
        ResponseJson->SetNumberField(TEXT("loadingRange"), LoadingRange);
    }
    if (bCellSizeApplied)
    {
        ResponseJson->SetNumberField(TEXT("cellSize"), GridCellSize);
    }
    ResponseJson->SetBoolField(TEXT("created"), bCreated);
    ResponseJson->SetBoolField(TEXT("modified"), true);
    ResponseJson->SetBoolField(TEXT("loadingRangeApplied"), bLoadingRangeApplied);
    ResponseJson->SetBoolField(TEXT("cellSizeApplied"), bCellSizeApplied);

    FString Message = bCreated
        ? FString::Printf(TEXT("Created new partition '%s' in RuntimeHashSet"), *TargetPartitionName.ToString())
        : FString::Printf(TEXT("Updated partition '%s' in RuntimeHashSet"), *TargetPartitionName.ToString());

    PartitionStep.Reset();
    LevelStructureHelpers::SendLevelEditResult(Subsystem, RequestId, Socket, Payload, World->PersistentLevel, Message, ResponseJson);
    return true;
}

}
#endif
