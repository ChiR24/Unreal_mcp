// Copyright (c) 2025 EngineWire Contributors
#include "Domains/ControlActor/Instances/McpComponentInstances.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"

namespace McpComponentInstances
{
namespace
{
constexpr int32 MaxInstancesPerCall = 100000;

// [x, y, z] or {x, y, z}; Fallback when absent. False for a value of another shape.
bool ReadTriple(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field, const FVector& Fallback, FVector& Out)
{
    Out = Fallback;
    const TSharedPtr<FJsonValue> Value = Row->TryGetField(Field);
    if (!Value.IsValid())
    {
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
    const TSharedPtr<FJsonObject>* Object = nullptr;
    // Each part a number: a missing or non-numeric one is refused, not read as 0 with an engine error logged.
    if (Value->TryGetArray(Array))
    {
        return Array->Num() == 3 && (*Array)[0]->TryGetNumber(Out.X) && (*Array)[1]->TryGetNumber(Out.Y) && (*Array)[2]->TryGetNumber(Out.Z);
    }
    if (Value->TryGetObject(Object))
    {
        return (*Object)->TryGetNumberField(TEXT("x"), Out.X) && (*Object)->TryGetNumberField(TEXT("y"), Out.Y)
            && (*Object)->TryGetNumberField(TEXT("z"), Out.Z);
    }
    return false;
}
}

bool Handle(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const FString ComponentName = GetJsonStringField(Payload, TEXT("componentName"));
    const bool bWorld = GetJsonBoolField(Payload, TEXT("worldSpace"), false);
    const bool bClear = GetJsonBoolField(Payload, TEXT("clear"), false);
    AActor* Actor = ActorName.IsEmpty() ? nullptr : Find(ActorName);
    if (!Actor)
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("Actor not found"), TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    TArray<UInstancedStaticMeshComponent*> Parts;
    Actor->GetComponents<UInstancedStaticMeshComponent>(Parts);
    Parts.RemoveAll([&ComponentName](const UInstancedStaticMeshComponent* Part)
                    { return !ComponentName.IsEmpty() && !Part->GetName().Equals(ComponentName, ESearchCase::IgnoreCase); });
    if (Parts.Num() != 1)
    {
        Bridge->SendAutomationError(Socket, RequestId,
            Parts.Num() == 0 ? FString::Printf(TEXT("%s has no instanced static mesh component%s"), *ActorName,
                                               ComponentName.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" named %s"), *ComponentName))
                             : FString::Printf(TEXT("%s has %d instanced static mesh components: name one with componentName"), *ActorName, Parts.Num()),
            Parts.Num() == 0 ? TEXT("COMPONENT_NOT_FOUND") : TEXT("AMBIGUOUS_COMPONENT"));
        return true;
    }
    UInstancedStaticMeshComponent* Part = Parts[0];
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    Payload->TryGetArrayField(TEXT("transforms"), Rows);
    if ((!Rows || Rows->Num() == 0) && !bClear)
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("instances needs transforms (each {location, rotation, scale}) or clear true"),
                                    TEXT("INVALID_ARGUMENT"));
        return true;
    }
    TArray<FTransform> Transforms;
    for (int32 Index = 0; Rows && Index < Rows->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Row = nullptr;
        FVector Location, Rotation, Scale;
        if (Transforms.Num() >= MaxInstancesPerCall || !(*Rows)[Index]->TryGetObject(Row) || !ReadTriple(*Row, TEXT("location"), FVector::ZeroVector, Location)
            || !ReadTriple(*Row, TEXT("rotation"), FVector::ZeroVector, Rotation) || !ReadTriple(*Row, TEXT("scale"), FVector::OneVector, Scale))
        {
            Bridge->SendAutomationError(Socket, RequestId,
                Transforms.Num() >= MaxInstancesPerCall ? FString::Printf(TEXT("At most %d instances in one call"), MaxInstancesPerCall)
                    : FString::Printf(TEXT("transforms[%d] must be {location, rotation, scale}, each [x, y, z] (rotation pitch, yaw, roll)"), Index),
                TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Transforms.Add(FTransform(FRotator(Rotation.X, Rotation.Y, Rotation.Z), Location, Scale));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    const int32 Before = Part->GetInstanceCount();
    {
        Part->SetFlags(RF_Transactional);
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Edit Instances")), EMcpMutationDurability::EditorStateOnly, {Actor, Part});
        Part->Modify();
        if (bClear)
        {
            Part->ClearInstances();
        }
        Part->AddInstances(Transforms, false, bWorld);
        Transaction.DescribeInto(Result);
    }
    Actor->MarkPackageDirty();
    // Instances draw only with their materials' instanced mesh usage, which the editor sets as it draws them and never
    // saves: set and saved here, as for foliage (Result's materialUsageSet / materialUsageMissing).
    if (Part->GetInstanceCount() > 0)
    {
        const UInstancedStaticMeshComponent* Drawn = Part;
        McpMaterialUsage::EnsureForInstances(MakeArrayView(&Drawn, 1), true, *Result);
    }
    Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
    Result->SetStringField(TEXT("componentName"), Part->GetName());
    Result->SetNumberField(TEXT("added"), Transforms.Num());
    Result->SetNumberField(TEXT("removed"), bClear ? Before : 0);
    Result->SetNumberField(TEXT("instanceCount"), Part->GetInstanceCount());
    Bridge->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%s now has %d instance(s)"), *Part->GetName(), Part->GetInstanceCount()), Result);
    return true;
}
} // namespace McpComponentInstances
