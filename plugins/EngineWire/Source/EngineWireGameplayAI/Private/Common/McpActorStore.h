// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

class AActor;
class UBlueprint;
class UClass;
class UWorld;

// What the GameplayAI generators share for putting a solved result in the game: an actor of a Blueprint whose behaviour
// recipe (Resources/Recipes/AI) declares the variables, written and read back by reflection; the Blueprint made when
// missing, and the level's actor of it found again by its tag and label, so a rerun replaces rather than adds.
namespace McpActorStore
{
/** Whether the caller may make or change a Blueprint at Path: a valid asset path, no engine content, inside a
 *  path-restricted caller's prefixes. What sits at Path is not read. PackageName is Path's package; false with Error. */
bool MayCarry(const FString& Path, const TCHAR* What, FString& PackageName, FString& Error);

/** The Actor Blueprint at Path, made when there is none; null with Error when Path is not a /Game path or holds
 *  something else. What names the result for the error ("a flow field"). */
UBlueprint* ActorBlueprint(const FString& Path, const TCHAR* What, FString& Error);

/** The Blueprint already at Path (an asset path or object path), loaded when on disk; null when there is none yet. */
UBlueprint* FindBlueprint(const FString& Path);

/** The level's actor tagged Tag with this label: kept when it is of Class, else replaced by a new one of Class. */
AActor* Place(UWorld* World, UClass* Class, FName Tag, const FString& Label);

/** A reflected array variable read into Out or written from In, of FVector, double (float or double), int32 or FName
 *  elements; false when the object has no such array. */
template <typename T>
bool Array(UObject* Object, const TCHAR* Name, TArray<T>* Out, const TArray<T>* In)
{
	const FArrayProperty* Property = Object ? FindFProperty<FArrayProperty>(Object->GetClass(), Name) : nullptr;
	if (!Property)
	{
		return false;
	}
	FScriptArrayHelper Helper(Property, Property->ContainerPtrToValuePtr<void>(Object));
	const auto Each = [&](auto&& Get, auto&& Set)
	{
		if (In)
		{
			Helper.Resize(In->Num());
			for (int32 Index = 0; Index < In->Num(); ++Index)
			{
				Set(Helper.GetRawPtr(Index), (*In)[Index]);
			}
		}
		else
		{
			Out->SetNum(Helper.Num());
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				(*Out)[Index] = Get(Helper.GetRawPtr(Index));
			}
		}
		return true;
	};
	if constexpr (std::is_same_v<T, FVector>)
	{
		const FStructProperty* Inner = CastField<FStructProperty>(Property->Inner);
		return Inner && Inner->Struct == TBaseStructure<FVector>::Get() &&
			Each([](const uint8* At) { return *reinterpret_cast<const FVector*>(At); }, [](uint8* At, const FVector& V) { *reinterpret_cast<FVector*>(At) = V; });
	}
	else if constexpr (std::is_same_v<T, FName>)
	{
		const FNameProperty* Inner = CastField<FNameProperty>(Property->Inner);
		return Inner && Each([Inner](const uint8* At) { return Inner->GetPropertyValue(At); }, [Inner](uint8* At, const FName& V) { Inner->SetPropertyValue(At, V); });
	}
	else if constexpr (std::is_same_v<T, int32>)
	{
		const FNumericProperty* Inner = CastField<FNumericProperty>(Property->Inner);
		return Inner && Inner->IsInteger() &&
			Each([Inner](const uint8* At) { return static_cast<int32>(Inner->GetSignedIntPropertyValue(At)); }, [Inner](uint8* At, int32 V) { Inner->SetIntPropertyValue(At, static_cast<int64>(V)); });
	}
	else
	{
		static_assert(std::is_same_v<T, double>, "FVector, FName, int32 or double");
		const FNumericProperty* Inner = CastField<FNumericProperty>(Property->Inner);
		return Inner && Inner->IsFloatingPoint() &&
			Each([Inner](const uint8* At) { return Inner->GetFloatingPointPropertyValue(At); }, [Inner](uint8* At, double V) { Inner->SetFloatingPointPropertyValue(At, V); });
	}
}

/** A reflected number variable (int or float); false when there is none. */
bool Number(const UObject* Object, const TCHAR* Name, double& Out);
bool SetNumber(UObject* Object, const TCHAR* Name, double Value);

/** Sets a reflected object reference variable; false when there is none, or Value is not of its class. */
bool SetObject(UObject* Object, const TCHAR* Name, UObject* Value);
} // namespace McpActorStore
