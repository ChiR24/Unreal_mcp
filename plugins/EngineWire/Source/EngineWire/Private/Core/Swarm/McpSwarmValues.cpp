// Copyright (c) 2025 EngineWire Contributors
//
// An object's editable properties as text, and setting them back (McpSwarm.h).

#include "Core/Swarm/McpSwarm.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "UObject/UnrealType.h"

namespace McpSwarm
{
FValues Snapshot(const UObject& Object)
{
	FValues Out;
	for (TFieldIterator<FProperty> It(Object.GetClass()); It; ++It)
	{
		const FProperty* Property = *It;
		// What the details panel edits; an instanced subobject is followed as an object of its own.
		if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_Transient | CPF_EditConst) || Property->ContainsInstancedObjectProperty())
		{
			continue;
		}
		FString Text;
		Property->ExportText_InContainer(0, Text, &Object, &Object, const_cast<UObject*>(&Object), PPF_None);
		Out.Add(Property->GetFName(), MoveTemp(Text));
	}
	return Out;
}

bool Matches(const UObject* Object, const FValues& Values)
{
    if (!IsValid(Object)) return false;
    const FValues Now = Snapshot(*Object);
    for (const auto& Pair : Values)
    {
        const FString* Value = Now.Find(Pair.Key);
        if (!Value || *Value != Pair.Value) return false;
    }
    return true;
}

int32 Restore(UObject& Object, const FValues& Values, const TSet<FName>* Only)
{
	const FValues Now = Snapshot(Object);
	int32 Set = 0;
	for (const TPair<FName, FString>& Value : Values)
	{
		const FString* Current = Now.Find(Value.Key);
		FProperty* Property = FindFProperty<FProperty>(Object.GetClass(), Value.Key);
		if (!Property || !Current || *Current == Value.Value || (Only && !Only->Contains(Value.Key)))
		{
			continue;
		}
		Object.PreEditChange(Property);
		if (MCP_PROPERTY_IMPORT_TEXT_IN_CONTAINER(Property, *Value.Value, &Object, &Object, PPF_None))
		{
			++Set;
		}
		FPropertyChangedEvent Changed(Property, EPropertyChangeType::ValueSet);
		Object.PostEditChangeProperty(Changed);
	}
	return Set;
}
} // namespace McpSwarm
