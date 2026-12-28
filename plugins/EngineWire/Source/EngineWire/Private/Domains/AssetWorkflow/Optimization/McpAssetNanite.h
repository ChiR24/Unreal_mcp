#pragma once

#include "CoreMinimal.h"

#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"

struct FMeshNaniteSettings;

/** Nanite on a mesh asset: a static mesh, and from UE 5.5 a skeletal one. */
namespace McpAssetNanite
{
/** The Nanite settings of Mesh; nullptr when it is no mesh, or one this engine's Nanite does not draw (a skeletal one before 5.5). */
FMeshNaniteSettings* SettingsOf(UObject* Mesh);

/** Whether the mesh was built with data Nanite draws it from: a mesh with the switch on and none is drawn as without it. */
bool HasData(const UObject* Mesh);

/** The triangles Mesh is drawn with at its best: with Nanite its own count, as a static mesh's LOD 0 is the fallback then. */
int32 Triangles(const UObject* Mesh);

/** Whether the project is built for a shader format Nanite draws with (SM6). Without one no skeletal mesh is built with data for it. */
bool IsTargeted();

/** Gives the Nanite usage to the materials Mesh draws with (its slots, and what its placed copies in the open level the caller may
 *  see override them with). Before the build, after which the editor gives each instance a missing one by itself. */
McpMaterialUsage::FEnsured GiveUsage(UObject* Mesh);

/** The slot of Mesh that Nanite does not draw as it is, in a sentence: one with a translucent material. Empty when there is none. */
FString Undrawn(UObject* Mesh);

/** Undrawn's, as the reason why Mesh was left without Nanite. */
FString WhyNot(UObject* Mesh);

/** An import's nanite: INDEX_NONE as the importer leaves it, 0 off, 1 on, and this one on with the area of leaves kept (preserveArea). */
inline constexpr int32 KeepingArea = 2;

/** Sets the switch alone, on a mesh that is still to be built (an import's); off where WhyNot has a reason. Not a mesh: nothing. */
void Switch(UObject* Mesh, int32 Wanted);

/** Writes the switch, and the share of the triangles Nanite keeps (0 to 1) when it is set, and builds the mesh again:
 *  before that they do nothing. Not saved. */
void Build(UObject* Mesh, bool bOn, const TOptional<float>& Keep);

/** Warns on Told of a mesh with Nanite on that was built without data for it, and of what stands still on a moving one. */
void Warn(const UObject* Mesh, const TSharedPtr<FJsonObject>& Told);

/** Saves the materials GiveUsage gave the flag: the packages saved. */
TArray<TSharedPtr<FJsonValue>> SaveUsage(const McpMaterialUsage::FEnsured& Usage);

/** asset.import's nanite for each mesh of Imported (Wanted as above); of one left as it came, a dense mesh without it is told.
 *  One the import's pipeline has not set before the mesh was built (UMcpImportNamesPipeline) is built again. */
void ForImport(const TArray<UObject*>& Imported, int32 Wanted, const TSharedPtr<FJsonObject>& Result);
} // namespace McpAssetNanite
