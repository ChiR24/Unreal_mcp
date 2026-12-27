#pragma once

#include "CoreMinimal.h"

class UPackage;

namespace McpHandlerUtils
{
// Lets go of saved packages nothing uses, as Content Browser > Unload does, but keeps the undo history, which
// UPackageTools::UnloadPackages clears: a read has no business with it. One with unsaved changes stays, and one something
// still uses (the level, an open editor, the undo history) stays loaded as it was. True when any of them did.
bool UnloadUnused(TArrayView<UPackage* const> Packages);

// While one of these lives a read loads what it looks at (a level, with every mesh and texture it names); what came into
// memory that way goes again with it, as far as nothing uses it. A package that holds a class (a Blueprint) stays, a
// level's own class excepted.
struct FMcpLoadedToRead : FNoncopyable
{
	FMcpLoadedToRead();
	~FMcpLoadedToRead();
	// Only these packages and their newly loaded hard dependencies belong to this read.
	UPackage* Load(const FString& PackageName);

private:
	TSet<FName> Before;
	TArray<FName> Roots;
};
} // namespace McpHandlerUtils
