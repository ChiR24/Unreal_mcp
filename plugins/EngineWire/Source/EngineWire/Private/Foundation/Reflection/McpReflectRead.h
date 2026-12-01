// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

// Typed reads and writes of reflected fields by name, for code that reaches an optional engine plugin's classes without
// linking it (the L3 domain packs: water bodies, lane graphs, destruction...). A field that is missing or of another
// type reads as the default given, so one call works across engine versions that renamed or retyped it; nothing here
// asserts. Header-only, so a pack module needs no export from the core module.
namespace McpReflect
{
/** A native class by its full path (/Script/Water.WaterBody), or null when its module is not loaded. */
inline UClass* FindClass(const TCHAR* Path)
{
	return Cast<UClass>(StaticFindObject(UClass::StaticClass(), nullptr, Path));
}

/** A reflected struct by its full path (/Script/Water.SphericalPontoon), or null. */
inline UScriptStruct* FindStruct(const TCHAR* Path)
{
	return Cast<UScriptStruct>(StaticFindObject(UScriptStruct::StaticClass(), nullptr, Path));
}

inline FProperty* Field(const UStruct* Struct, FName Name)
{
	return Struct ? Struct->FindPropertyByName(Name) : nullptr;
}

/** A number field (any int, float, double or byte, an enum's underlying value included). */
inline double Number(const void* Container, const UStruct* Struct, FName Name, double Default = 0.0)
{
	const FProperty* Property = Field(Struct, Name);
	if (!Container || !Property)
	{
		return Default;
	}
	const void* Value = Property->ContainerPtrToValuePtr<void>(Container);
	if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
	{
		return Numeric->IsFloatingPoint() ? Numeric->GetFloatingPointPropertyValue(Value) : static_cast<double>(Numeric->GetSignedIntPropertyValue(Value));
	}
	if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property))
	{
		return static_cast<double>(Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value));
	}
	if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
	{
		return Bool->GetPropertyValue(Value) ? 1.0 : 0.0;
	}
	return Default;
}

inline bool Bool(const void* Container, const UStruct* Struct, FName Name, bool bDefault = false)
{
	const FBoolProperty* Property = CastField<FBoolProperty>(Field(Struct, Name));
	return Container && Property ? Property->GetPropertyValue_InContainer(Container) : bDefault;
}

/** An object field: a hard, weak, lazy or soft reference (a soft one only if already loaded). */
inline UObject* Object(const void* Container, const UStruct* Struct, FName Name)
{
	const FProperty* Property = Field(Struct, Name);
	if (!Container || !Property)
	{
		return nullptr;
	}
	if (const FObjectPropertyBase* Ref = CastField<FObjectPropertyBase>(Property))
	{
		return Ref->GetObjectPropertyValue_InContainer(Container);
	}
	if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Property))
	{
		return Soft->GetPropertyValue_InContainer(Container).Get();
	}
	return nullptr;
}

/** A struct field's memory and type, or null (OutStruct too) when the field is missing or no struct. */
inline const void* Struct(const void* Container, const UStruct* Owner, FName Name, const UScriptStruct*& OutStruct)
{
	OutStruct = nullptr;
	const FStructProperty* Property = CastField<FStructProperty>(Field(Owner, Name));
	if (!Container || !Property)
	{
		return nullptr;
	}
	OutStruct = Property->Struct;
	return Property->ContainerPtrToValuePtr<void>(Container);
}

/** The reflected struct of a native core type (TBaseStructure). */
template <typename T>
const UScriptStruct* CoreStruct()
{
	return TBaseStructure<T>::Get();
}

/** FInterpCurveFloat by its reflected name: UE 5.0's TBaseStructure has no entry for it. */
template <>
inline const UScriptStruct* CoreStruct<FInterpCurveFloat>()
{
	static const UScriptStruct* Found = FindObject<UScriptStruct>(nullptr, TEXT("/Script/CoreUObject.InterpCurveFloat"));
	return Found;
}

/** A struct field of a known native type (FVector, FVector2D, FInterpCurveFloat...), or null on a mismatch. */
template <typename T>
const T* Typed(const void* Container, const UStruct* Owner, FName Name)
{
	const UScriptStruct* Type = nullptr;
	const void* Value = Struct(Container, Owner, Name, Type);
	return Value && Type && Type == CoreStruct<T>() ? static_cast<const T*>(Value) : nullptr;
}

/** An array field's elements: the helper to walk it and the element property, or false. */
inline bool Array(const void* Container, const UStruct* Owner, FName Name, FScriptArrayHelper*& OutHelper, FProperty*& OutInner,
	TOptional<FScriptArrayHelper>& Storage)
{
	const FArrayProperty* Property = CastField<FArrayProperty>(Field(Owner, Name));
	if (!Container || !Property)
	{
		return false;
	}
	Storage.Emplace(Property, Property->ContainerPtrToValuePtr<void>(Container));
	OutHelper = &Storage.GetValue();
	OutInner = Property->Inner;
	return true;
}

/** Sets a number field (int, float, double), returning false when it is missing or of another type. */
inline bool SetNumber(void* Container, const UStruct* Struct, FName Name, double Value)
{
	const FNumericProperty* Numeric = CastField<FNumericProperty>(Field(Struct, Name));
	if (!Container || !Numeric)
	{
		return false;
	}
	void* Address = Numeric->ContainerPtrToValuePtr<void>(Container);
	if (Numeric->IsFloatingPoint())
	{
		Numeric->SetFloatingPointPropertyValue(Address, Value);
	}
	else
	{
		Numeric->SetIntPropertyValue(Address, static_cast<int64>(FMath::RoundToDouble(Value)));
	}
	return true;
}

/** Calls a reflected function that takes no parameters and returns nothing; false when there is none such. */
inline bool Call(UObject* Target, FName Name)
{
	UFunction* Function = Target ? Target->FindFunction(Name) : nullptr;
	if (!Function || Function->ParmsSize != 0)
	{
		return false;
	}
	Target->ProcessEvent(Function, nullptr);
	return true;
}

inline bool SetBool(void* Container, const UStruct* Struct, FName Name, bool bValue)
{
	const FBoolProperty* Property = CastField<FBoolProperty>(Field(Struct, Name));
	if (!Container || !Property)
	{
		return false;
	}
	Property->SetPropertyValue_InContainer(Container, bValue);
	return true;
}
} // namespace McpReflect
