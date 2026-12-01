// Copyright (c) 2025 EngineWire Contributors
//
// What a hit proxy id in the level viewport's id map stands for: an actor the game draws, the sky, or something only the
// editor draws (McpInspectViewIds.h).

#include "Domains/Inspect/View/McpInspectViewIds.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "HitProxies.h"
#include "Materials/Material.h"

namespace McpInspectHandlers {
FMcpViewProxy McpViewProxyOf(const FColor &Id)
{
    HHitProxy *Proxy = GetHitProxyById(FHitProxyId(Id));
    if (!Proxy)
    {
        return {};
    }
    AActor *Actor = nullptr;
    const UPrimitiveComponent *Component = nullptr;
    if (HActor *ActorProxy = HitProxyCast<HActor>(Proxy))
    {
        Actor = ActorProxy->Actor;
        Component = ActorProxy->PrimComponent;
    }
    else if (HInstancedStaticMeshInstance *Instance = HitProxyCast<HInstancedStaticMeshInstance>(Proxy))
    {
        Component = Instance->Component;
        Actor = Component ? Component->GetOwner() : nullptr;
    }
    const bool bGameDraws = Actor && !(Component && (Component->IsEditorOnly() || Component->bHiddenInGame));
    if (bGameDraws && Component && McpDrawsSky(*Component))
    {
        return {}; // the sky, drawn as a mesh: what a player sees there is sky, not a thing in the level
    }
    return {bGameDraws ? EMcpViewKind::Actor : EMcpViewKind::Other, bGameDraws ? Actor : nullptr};
}

bool McpDrawsSky(const UPrimitiveComponent &Component)
{
    const int32 Slots = Component.GetNumMaterials();
    for (int32 Slot = 0; Slot < Slots; ++Slot)
    {
        const UMaterialInterface *Material = Component.GetMaterial(Slot);
        const UMaterial *Base = Material ? Material->GetMaterial_Concurrent() : nullptr;
        if (!Base || !Base->bIsSky)
        {
            return false;
        }
    }
    return Slots > 0;
}
} // namespace McpInspectHandlers
