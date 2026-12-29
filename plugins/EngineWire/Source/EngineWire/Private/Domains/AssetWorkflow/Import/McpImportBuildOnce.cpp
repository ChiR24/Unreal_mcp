// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Import/McpImportBuildOnce.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectGlobals.h"

namespace
{
// What the distance field of a mesh takes from its materials: it leaves out what one sees through, and gives a sheet two sides.
uint32 McpWornForField(const UStaticMesh& Mesh)
{
    uint32 Worn = 0;
    for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
    {
        const UMaterialInterface* const Material = Slot.MaterialInterface;
        Worn = HashCombine(Worn, Material ? 1 + 2 * static_cast<uint32>(Material->GetBlendMode()) + (Material->IsTwoSided() ? 256 : 0) : 0);
    }
    return Worn;
}
} // namespace

void FMcpImportBuildOnce::Watch(UStaticMesh& Mesh)
{
    if (Watched.Contains(&Mesh))
    {
        return;
    }
    const FDelegateHandle Over = Mesh.OnPostMeshBuild().AddLambda([this](UStaticMesh* Built)
    {
        if (FBefore* const Before = Watched.Find(Built))
        {
            Before->bNoticeDue = true;
            Built->SetFlags(RF_ArchetypeObject);
        }
    });
    Watched.Add(&Mesh, {Over, McpWornForField(Mesh)});
    if (!Told.IsValid())
    {
        // Who listens last is told first: to everybody else the mesh is an asset again.
        Told = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda([this](UObject* Object, FPropertyChangedEvent&)
        {
            UStaticMesh* const Of = Cast<UStaticMesh>(Object);
            FBefore* const Waiting = Of ? Watched.Find(Of) : nullptr;
            if (Waiting && Waiting->bNoticeDue)
            {
                // A build in the background ends with an empty change of its own, for the asset registry (FStaticMeshCompilingManager).
                Waiting->bNoticeDue = false;
                return;
            }
            const TOptional<FBefore> Before = Release(Of);
            if (Before && Before->Worn != McpWornForField(*Of))
            {
                Of->Build(true); // a material out of the same file became see-through or two-sided only after the first build had read it
            }
        });
    }
}

TOptional<FMcpImportBuildOnce::FBefore> FMcpImportBuildOnce::Release(UStaticMesh* Mesh)
{
    FBefore Before;
    if (!Mesh || !Watched.RemoveAndCopyValue(Mesh, Before))
    {
        return {};
    }
    Mesh->OnPostMeshBuild().Remove(Before.Built);
    Mesh->ClearFlags(RF_ArchetypeObject);
    return Before;
}

void FMcpImportBuildOnce::End()
{
    TArray<TWeakObjectPtr<UStaticMesh>> Left;
    Watched.GetKeys(Left);
    for (const TWeakObjectPtr<UStaticMesh>& Mesh : Left)
    {
        Release(Mesh.Get());
    }
    Watched.Reset();
    FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(Told);
    Told.Reset();
}
