// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

// A property's value from before a write, to put back when the write is refused half-way: a struct or an array stops at the
// member it cannot take, with the ones before it written.
// Never held across a Blueprint compile: that frees the property of a variable the Blueprint declares.
struct FMcpKeptValue
{
	FMcpKeptValue(const FProperty& InProperty, void* Container)
		: Property(InProperty)
		, Place(InProperty.ContainerPtrToValuePtr<void>(Container))
		, Value(FMemory::Malloc(InProperty.GetSize(), InProperty.GetMinAlignment()))
	{
		Property.InitializeValue(Value);
		Property.CopyCompleteValue(Value, Place);
	}
	~FMcpKeptValue()
	{
		Property.DestroyValue(Value);
		FMemory::Free(Value);
	}
	FMcpKeptValue(const FMcpKeptValue&) = delete;
	FMcpKeptValue& operator=(const FMcpKeptValue&) = delete;

	void PutBack() const
	{
		Property.CopyCompleteValue(Place, Value);
	}
	/** Whether what At holds (a value of the same property) is what was kept. */
	bool Is(const void* At) const
	{
		return Property.Identical(At, Value);
	}
	bool Unchanged() const
	{
		return Is(Place);
	}

private:
	const FProperty& Property;
	void* const Place;
	void* const Value;
};
