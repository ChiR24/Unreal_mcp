#pragma once

#include "CoreMinimal.h"

class UStaticMesh;

namespace McpHandlerUtils
{
// The first LOD after LOD 0 that has geometry of its own (imported or modelled, the artist's work, not reduced from
// LOD 0), or INDEX_NONE. Whoever generates LODs (ApplyProgressiveLods) asks this first: generating drops such geometry.
int32 FirstLodWithOwnGeometry(const UStaticMesh& Mesh);
}
