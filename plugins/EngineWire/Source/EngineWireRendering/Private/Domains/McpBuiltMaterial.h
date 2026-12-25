// McpBuiltMaterial.h — a material EngineWire builds for itself in the project: the glass's two, the look-dev slab's.
#pragma once

#include "CoreMinimal.h"

class UMaterial;

namespace McpBuiltMaterial {
/** The material Folder/Name with the graph Build makes, which marks itself with a scalar parameter named GraphVersion: built where it is
 *  missing or of another version, its shaders compiled, then saved. Null, with why, where that cannot be: what stands there is the
 *  user's (no GraphVersion, or edits not saved), it does not compile, or it cannot be saved. */
UMaterial *Get(const FString &Folder, const TCHAR *Name, float GraphVersion, TFunctionRef<void(UMaterial &)> Build, FString &OutWhy);
} // namespace McpBuiltMaterial
