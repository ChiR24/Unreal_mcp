// The undo step of an edit of a mesh asset.

#pragma once

#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpMeshBuild.h"
#include "Foundation/McpOwnTransaction.h"
#include "PhysicsEngine/BodySetup.h"

/**
 * Hands one undo step over, "Mesh: <Edit>", for what is done to a static or skeletal mesh while this lives. These edits
 * call Modify() as the mesh editor does, but with no transaction open it recorded nothing. The mesh and its collision
 * are recorded; not its source geometry, which would copy every triangle into the history: what changes that records it
 * itself (UStaticMesh::ModifyMeshDescription).
 */
struct FMcpMeshHandOver : FMcpOwnTransaction::FHandOver
{
    FMcpMeshHandOver(UObject* Mesh, const TCHAR* Edit)
        : FHandOver(FText::FromString(FString(TEXT("Mesh: ")) + Edit), TFunction<void()>([Subject = TWeakObjectPtr<UObject>(Mesh)]()
        {
            UObject* Asset = Subject.Get();
            const UStaticMesh* Static = Cast<UStaticMesh>(Asset);
            for (UObject* Object : {Asset, Static ? static_cast<UObject*>(Static->GetBodySetup()) : nullptr})
            {
                FMcpOwnTransaction::Record(Object);
            }
        }))
    {
    }
    const FMcpMeshBuild Building;
};
