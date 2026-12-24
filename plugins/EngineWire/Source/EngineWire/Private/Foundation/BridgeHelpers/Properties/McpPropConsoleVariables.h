#pragma once

#include "CoreMinimal.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

// A Level Sequence's console variable track sets every variable its sections name while the sequence plays or renders.
// A variable is one setting for every caller, and some name the files, programs or hosts the editor then uses, so a
// caller held to paths, which sets none it names from the console (McpConsoleRefusal.h), adds no such track and gives
// no section of one a value, nor the preset asset a section reads its variables from. The engine's types are matched by
// name: a version without the track has none of them.
namespace McpPropConsoleVariables
{
// Whether Type is the track, its section, or a struct that holds the section's values (the variables by name, or a
// preset collection), or is made from one.
inline bool IsTrackType(const UStruct* Type)
{
	for (; Type; Type = Type->GetSuperStruct())
	{
		for (const TCHAR* Name : {TEXT("MovieSceneCVarTrack"), TEXT("MovieSceneCVarSection"), TEXT("MovieSceneCVarOverrides"),
		                          TEXT("MovieSceneConsoleVariableCollection")})
		{
			if (Type->GetFName() == FName(Name))
			{
				return true;
			}
		}
	}
	return false;
}

// Whether Property holds the variables of a preset (UConsoleVariablesAsset, which a section's collection points at): its
// saved list, or a field of one entry. A preset's description is not one.
inline bool IsPresetVariables(const FProperty& Property, const UStruct& Owner)
{
	return Owner.GetFName() == FName(TEXT("ConsoleVariablesEditorAssetSaveData")) ||
		(Owner.GetFName() == FName(TEXT("ConsoleVariablesAsset")) && Property.GetFName() == FName(TEXT("SavedCommands")));
}

// Whether a write of Property gives such a section its variables, itself or through a preset: it is a property one of
// those types declares, or an element of one. A property made for a single call has no owner.
inline bool Sets(const FProperty* Property)
{
	const UStruct* Owner = Property && Property->GetOwnerUObject() ? Property->GetOwnerStruct() : nullptr;
	return Owner && (IsTrackType(Owner) || IsPresetVariables(*Property, *Owner));
}

// Whether Object is such a track or section, or an object the engine's JSON import made for a struct's value (it puts
// those in the transient package, their own objects inside them) with one inside it.
inline bool Holds(const UObject* Object)
{
	bool bHolds = Object && IsTrackType(Object->GetClass());
	if (Object && !bHolds && Object->GetOuter() == GetTransientPackage())
	{
		ForEachObjectWithOuter(Object, [&bHolds](UObject* Inner) { bHolds = bHolds || IsTrackType(Inner->GetClass()); });
	}
	return bHolds;
}
} // namespace McpPropConsoleVariables
