// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

// Reflected reads of a Chaos vehicle's settings (the ChaosVehicles plugin is not linked): McpVehicleRead.cpp and
// McpVehicleSteer.cpp.
namespace McpVehicle::Reflect
{
inline double NumberOf(const void* Container, const UStruct* Type, const TCHAR* Name, double Default)
{
    const FProperty* Property = Type ? Type->FindPropertyByName(Name) : nullptr;
    const void* Value = Property ? Property->ContainerPtrToValuePtr<void>(Container) : nullptr;
    if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
    {
        return Numeric->IsFloatingPoint() ? Numeric->GetFloatingPointPropertyValue(Value) : static_cast<double>(Numeric->GetSignedIntPropertyValue(Value));
    }
    if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property))
    {
        return static_cast<double>(Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value));
    }
    if (const FBoolProperty* Flag = CastField<FBoolProperty>(Property))
    {
        return Flag->GetPropertyValue(Value) ? 1.0 : 0.0;
    }
    return Default;
}

template <typename T>
inline const T* StructOf(const void* Container, const UStruct* Type, const TCHAR* Name, const UScriptStruct* Expected)
{
    const FStructProperty* Property = CastField<FStructProperty>(Type ? Type->FindPropertyByName(Name) : nullptr);
    return Property && Property->Struct == Expected ? Property->ContainerPtrToValuePtr<T>(Container) : nullptr;
}

/** The struct-valued property Name and its type, for nested reads. */
inline const void* NestedOf(const void* Container, const UStruct* Type, const TCHAR* Name, const UScriptStruct*& OutType)
{
    const FStructProperty* Property = CastField<FStructProperty>(Type ? Type->FindPropertyByName(Name) : nullptr);
    OutType = Property ? Property->Struct.Get() : nullptr;
    return Property ? Property->ContainerPtrToValuePtr<void>(Container) : nullptr;
}
} // namespace McpVehicle::Reflect
