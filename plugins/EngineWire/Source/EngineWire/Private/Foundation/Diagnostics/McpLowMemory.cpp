// Copyright (c) 2025 EngineWire Contributors
#include "Foundation/Diagnostics/McpLowMemory.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/StaticMesh.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "MeshDescription.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtr.h"

namespace McpLowMemory
{
namespace
{
TMap<TWeakObjectPtr<const UObject>, int64> Kept; // the bytes of each mesh's source; read again it is another object. Game thread.
} // namespace

void NoteSaved(const UPackage& Package)
{
    UStaticMesh* const Mesh = Cast<UStaticMesh>(Package.FindAssetInPackage());
    int64 Bytes = 0;
    const auto Count = [&Bytes](const FStaticMeshSourceModel& Model)
    {
        FMeshDescriptionBulkData* const Source = Model.GetMeshDescriptionBulkData();
        Bytes += Source ? Source->GetBulkDataSize() : 0;
    };
    for (int32 Lod = 0; Mesh && Lod < Mesh->GetNumSourceModels(); ++Lod)
    {
        Count(Mesh->GetSourceModel(Lod));
    }
#if MCP_HAS_STATICMESH_HIRES_SOURCE_MODEL
    if (Mesh) Count(Mesh->GetHiResSourceModel());
#endif
    if (Bytes > 0) NoteKept(*Mesh, Bytes);
}

int32 Unsaved()
{
    int32 Levels = 0;
    return McpHandlerUtils::IsPlaySessionRunning() ? 0 : McpSafeOperations::McpToldBlockingDirtyPackages(Levels).Num();
}

void NoteKept(const UObject& Mesh, int64 Bytes)
{
    Kept.Add(&Mesh, Bytes);
}

FString WayOut()
{
    struct FHeld
    {
        int32 Models = 0;
        int64 Bytes = 0;
    };
    TMap<FString, FHeld> Folders;
    for (auto Each = Kept.CreateIterator(); Each; ++Each)
    {
        const UObject* const Mesh = Each->Key.Get();
        if (!Mesh)
        {
            Each.RemoveCurrent();
        }
        else if (McpCapabilityPrincipal::ActiveRequestPermitsObject(Mesh))
        {
            FHeld& Held = Folders.FindOrAdd(FPackageName::GetLongPackagePath(Mesh->GetPackage()->GetName()));
            ++Held.Models;
            Held.Bytes += Each->Value;
        }
    }
    Folders.ValueSort([](const FHeld& A, const FHeld& B) { return A.Bytes > B.Bytes; });
    const auto Most = Folders.CreateConstIterator();
    const double Gigabytes = Most ? double(Most->Value.Bytes) / GB : 0.0;
    const FString Reload = Gigabytes < 0.5 ? FString(TEXT("and the folderPath of what was imported gives about half of it back"))
        : FString::Printf(TEXT("and folderPath %s gives back about %.1f GB, the source of %d model(s) saved there since the editor started"), *Most->Key, Gigabytes, Most->Value.Models);
    return FString::Printf(TEXT("Save everything (control_editor save_all). Then asset process_asset with process reload %s (it closes the saved level and opens it again, and clears the undo history); control_editor restart_editor gives back all."), *Reload);
}
} // namespace McpLowMemory
