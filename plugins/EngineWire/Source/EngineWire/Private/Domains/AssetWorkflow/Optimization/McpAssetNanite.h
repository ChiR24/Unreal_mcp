#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class UStaticMesh;

namespace McpAssetNanite
{
/** The materials StaticMesh draws with (its slots, and what its placed copies in the open level the caller may see override
 *  them with) whose Nanite usage flag owner lacks the flag: those set_nanite gives the flag after the build. */
TArray<UMaterialInterface*> UnflaggedMaterials(const UStaticMesh* StaticMesh);

/** The slot of Mesh that Nanite does not draw as it is, in a sentence: one with a translucent material. Empty when there is none. */
FString Undrawn(const UStaticMesh& Mesh);

/** Undrawn's, as the reason why Mesh was left without Nanite. */
FString WhyNot(const UStaticMesh& Mesh);

/** asset.import's nanite for each static mesh of Imported: 1 on, 0 off, INDEX_NONE as the importer left it, of which a dense mesh
 *  without it is told. One the import's pipeline has not set before the mesh was built (UMcpImportNamesPipeline) is built again. */
void ForImport(const TArray<UObject*>& Imported, int32 Wanted, const TSharedPtr<FJsonObject>& Result);
} // namespace McpAssetNanite
