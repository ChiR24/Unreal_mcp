#pragma once

// Whether a package file is the one the editor's package was last saved to: the hash the save gave the package is the
// one in the file's header (UE 5.5 on, where the header holds that hash in place of a Guid). Before 5.5 no such proof
// is made, and a file is never taken for a save's own.
#include "CoreMinimal.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Serialization/MemoryReader.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"

namespace McpCompat
{
// UPackage::MarkAsUnloaded, from UE 5.2 on; before it the engine's own Unload set the field it sets.
template <typename TPackage>
auto MarkAsUnloaded(TPackage& Package, int) -> decltype(Package.MarkAsUnloaded())
{
	Package.MarkAsUnloaded();
}

template <typename TPackage>
void MarkAsUnloaded(TPackage& Package, long)
{
	Package.bHasBeenFullyLoaded = false;
}
}

/** True when Head, the start of a package file, is the file Package's last save wrote; false when it is not, or when
 *  that cannot be shown (no save gave the package a hash, the header does not read, or the engine keeps no such hash). */
inline bool McpPackageFileIsLastSave(const TArray<uint8>& Head, UPackage& Package)
{
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 5
	// UE 5.5 exposes GetSavedHash only on mutable packages.
	const auto SavedHash = Package.GetSavedHash();
	if (SavedHash.IsZero()) return false;
	FMemoryReader Reader(Head);
	FPackageFileSummary Summary;
	Reader << Summary;
	return !Reader.IsError() && Summary.GetSavedHash() == SavedHash;
#else
	return false;
#endif
}
