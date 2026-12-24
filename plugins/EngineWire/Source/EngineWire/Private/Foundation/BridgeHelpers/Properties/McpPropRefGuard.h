#pragma once

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Properties/McpPropConsoleVariables.h"
#include "Foundation/BridgeHelpers/Security/McpRedirectChain.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

// A property write a path-restricted caller makes adds no reference to content it may not reach, however the value
// was written: export text or a JSON object for a struct ((Mesh=SM_Rock)), an array, set or map element, a soft path.
// The object branch of the property walk checks the one object it loads; a struct or container imports its nested
// references inside the engine's importer, which looks a short name up in memory wherever it lies. So the property's
// references are read before the write and after it, and a write that added one outside the caller's paths is put
// back and refused. A reference is counted per slot that holds it, so a second slot taking an object the property
// already held is judged too; one that only moves between slots is not. An unrestricted caller pays nothing.
namespace McpPropRefGuard
{
struct FRef
{
	TWeakObjectPtr<const UObject> Object; // a hard, weak or lazy reference's object
	FString Path;                         // its path, or a soft reference's
	int32 Slots = 0;                      // how many slots hold it
};

// One more slot holding Path.
inline void Note(TMap<FString, FRef>& Out, const FString& Path, const UObject* Object)
{
	FRef& Ref = Out.FindOrAdd(Path);
	Ref.Object = Object;
	Ref.Path = Path;
	++Ref.Slots;
}

inline void CollectValue(const FProperty* Property, const void* Value, TMap<FString, FRef>& Out);

// Every reference Container holds through Property, each element of a static array included.
inline void Collect(const FProperty* Property, const void* Container, TMap<FString, FRef>& Out)
{
	for (int32 Index = 0; Property && Container && Index < Property->ArrayDim; ++Index)
	{
		CollectValue(Property, Property->ContainerPtrToValuePtr<void>(Container, Index), Out);
	}
}

inline void CollectValue(const FProperty* Property, const void* Value, TMap<FString, FRef>& Out)
{
	if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Property))
	{
		const FString Path = static_cast<const FSoftObjectPtr*>(Value)->ToSoftObjectPath().ToString();
		if (!Path.IsEmpty())
		{
			Note(Out, Path, nullptr);
		}
	}
	else if (const FObjectPropertyBase* Hard = CastField<FObjectPropertyBase>(Property))
	{
		if (const UObject* Object = Hard->GetObjectPropertyValue(Value))
		{
			Note(Out, Object->GetPathName(), Object);
		}
	}
	else if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
	{
		// A soft path written as a struct (FSoftObjectPath, FSoftClassPath) keeps its path in names, not references.
		if (Struct->Struct && Struct->Struct->IsChildOf(TBaseStructure<FSoftObjectPath>::Get()))
		{
			const FString Path = static_cast<const FSoftObjectPath*>(Value)->ToString();
			if (!Path.IsEmpty())
			{
				Note(Out, Path, nullptr);
			}
			return;
		}
		for (TFieldIterator<FProperty> It(Struct->Struct); It; ++It)
		{
			Collect(*It, Value, Out);
		}
	}
	else if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
	{
		FScriptArrayHelper Helper(Array, Value);
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			CollectValue(Array->Inner, Helper.GetRawPtr(Index), Out);
		}
	}
	else if (const FSetProperty* Set = CastField<FSetProperty>(Property))
	{
		FScriptSetHelper Helper(Set, Value);
		for (int32 Index = 0; Index < Helper.GetMaxIndex(); ++Index)
		{
			if (Helper.IsValidIndex(Index))
			{
				CollectValue(Set->ElementProp, Helper.GetElementPtr(Index), Out);
			}
		}
	}
	else if (const FMapProperty* Map = CastField<FMapProperty>(Property))
	{
		FScriptMapHelper Helper(Map, Value);
		for (int32 Index = 0; Index < Helper.GetMaxIndex(); ++Index)
		{
			if (Helper.IsValidIndex(Index))
			{
				CollectValue(Map->KeyProp, Helper.GetKeyPtr(Index), Out);
				CollectValue(Map->ValueProp, Helper.GetValuePtr(Index), Out);
			}
		}
	}
}

// Taken before a write: the property's value and references, when the active caller is path-restricted.
struct FGuard
{
	FGuard(void* InContainer, FProperty* InProperty)
		: Container(InContainer), Property(InProperty)
	{
		if (!Container || !Property || !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
		{
			return;
		}
		Saved = FMemory::Malloc(Property->GetSize(), Property->GetMinAlignment());
		Property->InitializeValue(Saved);
		Property->CopyCompleteValue(Saved, Property->ContainerPtrToValuePtr<void>(Container));
		Collect(Property, Container, Before);
	}
	~FGuard()
	{
		if (Saved)
		{
			Property->DestroyValue(Saved);
			FMemory::Free(Saved);
		}
	}
	FGuard(const FGuard&) = delete;
	FGuard& operator=(const FGuard&) = delete;

	// After a write, whether it succeeded or not: false, with the property put back as it was and OutError naming the
	// reference, when the write added a reference the caller may not reach, or saying so when it gave a Level Sequence's
	// console variable section its variables, or a preset those it holds (McpPropConsoleVariables.h).
	bool Held(FString& OutError) const
	{
		if (!Saved)
		{
			return true;
		}
		if (McpPropConsoleVariables::Sets(Property))
		{
			return RefuseConsoleVariables(OutError);
		}
		TMap<FString, FRef> After;
		Collect(Property, Container, After);
		for (const TPair<FString, FRef>& Each : After)
		{
			const FRef* Had = Before.Find(Each.Key);
			if (Had && Had->Slots >= Each.Value.Slots)
			{
				continue;
			}
			const UObject* Object = Each.Value.Object.Get();
			if (McpPropConsoleVariables::Holds(Object))
			{
				return RefuseConsoleVariables(OutError);
			}
			// As the resolvers that read a name: inside the caller's paths (an actor by its level), or the engine's own
			// classes and content, which every team may name.
			const FString Package = Object ? Object->GetOutermost()->GetName() : FSoftObjectPath(Each.Value.Path).GetLongPackageName();
			const bool bPermitted = Object ? McpCapabilityPrincipal::ActiveRequestPermitsObject(Object) ||
					McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Object)
				: McpCapabilityPrincipal::ActiveRequestPermitsReference(Package);
			// A redirector stands for where it points (a soft path keeps it, a hard one may hold the redirector itself),
			// so each package on the way is held the same way.
			const McpRedirectChain::EVerdict Chain = bPermitted
				? McpRedirectChain::Follow(Package, [](const FString& Hop) { return McpCapabilityPrincipal::ActiveRequestPermitsReference(Hop); })
				: McpRedirectChain::EVerdict::Ends;
			if (!bPermitted || Chain != McpRedirectChain::EVerdict::Ends)
			{
				PutBack();
				const FString Why = !bPermitted ? FString(TEXT("outside the paths this caller may use"))
					: Chain == McpRedirectChain::EVerdict::LeavesPaths
					? FString(TEXT("a redirector to content outside the paths this caller may use"))
					: Chain == McpRedirectChain::EVerdict::Unread
					? FString(TEXT("a package the editor could not read yet, so where it leads is unknown"))
					: FString::Printf(TEXT("a redirector chain longer than %d hops"), McpRedirectChain::MaxHops);
				OutError = FString::Printf(TEXT("%s would reference %s, %s; it was left as it was."), *Property->GetName(), *Each.Key, *Why);
				return false;
			}
		}
		return true;
	}

	void PutBack() const
	{
		Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(Container), Saved);
	}

	bool RefuseConsoleVariables(FString& OutError) const
	{
		PutBack();
		OutError = FString::Printf(TEXT("%s would give a console variable track, or a preset one reads, the variables it sets while the sequence plays: ")
			TEXT("every caller's settings, which a caller held to paths reads but does not set. It was left as it was."), *Property->GetName());
		return false;
	}

	void* Container = nullptr;
	FProperty* Property = nullptr;
	void* Saved = nullptr;
	TMap<FString, FRef> Before;
};
} // namespace McpPropRefGuard
