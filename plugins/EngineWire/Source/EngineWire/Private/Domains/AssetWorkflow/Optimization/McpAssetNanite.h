#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class UStaticMesh;

namespace McpAssetNanite
{
/** The materials StaticMesh draws with (its slots, and what its placed copies in the open level the caller may see override
 *  them with) whose Nanite usage flag owner lacks the flag: those set_nanite gives the flag after the build. */
TArray<UMaterialInterface*> UnflaggedMaterials(const UStaticMesh* StaticMesh);
} // namespace McpAssetNanite
