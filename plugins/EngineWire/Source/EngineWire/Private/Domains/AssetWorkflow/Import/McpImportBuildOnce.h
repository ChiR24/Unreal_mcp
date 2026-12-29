// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class UStaticMesh;

/**
 * An import builds each of its meshes once. Interchange (UE 5.7 to 5.9) builds a mesh, waits for that, and builds it again as its last
 * step calls PostEditChange: the second build waits for the distance field the first has just begun, throws it away, reads the mesh back
 * from the cache and begins the field anew. With a model of 500,000 triangles that was 1.4 of the ten seconds an import held the editor.
 * The engine builds no template: a mesh watched here is one from the end of its first build until that last step tells of it.
 */
class FMcpImportBuildOnce
{
public:
    FMcpImportBuildOnce() = default;
    FMcpImportBuildOnce(const FMcpImportBuildOnce&) = delete;
    FMcpImportBuildOnce& operator=(const FMcpImportBuildOnce&) = delete;
    ~FMcpImportBuildOnce() { End(); }

    /** Before the first build of Mesh, with its materials in their slots. */
    void Watch(UStaticMesh& Mesh);

    /** The import is over, or stopped on its way: every mesh of it is an asset as any other. */
    void End();

private:
    struct FBefore
    {
        FDelegateHandle Built;
        uint32 Worn = 0;
        bool bNoticeDue = false; // the engine's own word that a build is over, which looks as the importer's last step does
    };

    /** Mesh is an asset again; what it was before its first build, unless it is none of these. */
    TOptional<FBefore> Release(UStaticMesh* Mesh);

    TMap<TWeakObjectPtr<UStaticMesh>, FBefore> Watched;
    FDelegateHandle Told;
};
