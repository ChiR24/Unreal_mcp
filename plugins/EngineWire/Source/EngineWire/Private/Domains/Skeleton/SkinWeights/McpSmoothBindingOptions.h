#pragma once

// Reads the optional `binding` object of skin_mesh_to_skeleton and
// auto_skin_weights into GeometryScript's smooth binding options. Include it
// after GeometryScript/MeshBoneWeightFunctions.h, inside the same gate.
//
// The default is geodesic: straight-line distance lets every bone reach the
// geometry nearest to it in space, so an arm hanging by the torso drags the
// hip with it and a chin above the chest bends with the spine. Measuring
// through a voxelized copy of the mesh keeps parts that touch but are not
// joined from sharing weight.

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

inline bool McpReadSmoothBindingOptions(const TSharedPtr<FJsonObject>& Payload,
                                        FGeometryScriptSmoothBoneWeightsOptions& Out,
                                        FString& OutError)
{
    Out = FGeometryScriptSmoothBoneWeightsOptions();
    Out.DistanceWeighingType = EGeometryScriptSmoothBoneWeightsType::GeodesicVoxel;
    const TSharedPtr<FJsonObject>* Binding = nullptr;
    if (!Payload.IsValid() || !Payload->TryGetObjectField(TEXT("binding"), Binding) || Binding == nullptr || !Binding->IsValid())
    {
        return true;
    }
    FString Method;
    if ((*Binding)->TryGetStringField(TEXT("method"), Method))
    {
        if (Method.Equals(TEXT("geodesic"), ESearchCase::IgnoreCase))
        {
            Out.DistanceWeighingType = EGeometryScriptSmoothBoneWeightsType::GeodesicVoxel;
        }
        else if (Method.Equals(TEXT("direct"), ESearchCase::IgnoreCase))
        {
            Out.DistanceWeighingType = EGeometryScriptSmoothBoneWeightsType::DirectDistance;
        }
        else
        {
            OutError = FString::Printf(TEXT("binding.method '%s' is not one of geodesic, direct"), *Method);
            return false;
        }
    }
    double Value = 0.0;
    if ((*Binding)->TryGetNumberField(TEXT("stiffness"), Value))
    {
        if (Value < 0.0 || Value > 1.0)
        {
            OutError = FString::Printf(TEXT("binding.stiffness %g is outside 0 to 1"), Value);
            return false;
        }
        Out.Stiffness = static_cast<float>(Value);
    }
    if ((*Binding)->TryGetNumberField(TEXT("maxInfluences"), Value))
    {
        if (Value < 1.0 || Value > 12.0 || Value != FMath::FloorToDouble(Value))
        {
            OutError = FString::Printf(TEXT("binding.maxInfluences %g is not a whole number from 1 to 12"), Value);
            return false;
        }
        Out.MaxInfluences = static_cast<int32>(Value);
    }
    if ((*Binding)->TryGetNumberField(TEXT("voxelResolution"), Value))
    {
        if (Value < 64.0 || Value > 1024.0 || Value != FMath::FloorToDouble(Value))
        {
            OutError = FString::Printf(TEXT("binding.voxelResolution %g is not a whole number from 64 to 1024"), Value);
            return false;
        }
        Out.VoxelResolution = static_cast<int32>(Value);
    }
    return true;
}

inline FString McpSmoothBindingLabel(const FGeometryScriptSmoothBoneWeightsOptions& Options)
{
    return Options.DistanceWeighingType == EGeometryScriptSmoothBoneWeightsType::GeodesicVoxel
               ? TEXT("smooth_geodesic") : TEXT("smooth_direct");
}
