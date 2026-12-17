// Copyright (c) 2025 EngineWire Contributors
//
// What a compile writes (McpWeather.h): each mesh's map and look named by a key of its own, and each of them, with each
// UV channel's overlay material and the empty map it compiles against, checked before the first write, so a folder the
// caller may not write, engine content, a bad name or another kind of asset in the way refuses the compile with
// nothing written instead of half way through.

#include "Weather/McpWeather.h"
#include "McpPhysicsLook.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "StaticMeshResources.h"

namespace McpWeather
{
namespace
{
/** Whether an asset of Kind may be written as Folder/Name: room for a new one, or one of that kind there (bThere), which
 *  is rewritten. False with Why and Code. */
bool WritableAs(const FString& Folder, const FString& Name, const UClass* Kind, const TCHAR* What, bool& bThere, FString& Why, FString& Code)
{
    const FString Package = Folder / Name;
    FString NewWhy, NewCode;
    bThere = !McpCheckNewAssetPath(Package, NewWhy, NewCode);
    if (bThere && NewCode != TEXT("ASSET_ALREADY_EXISTS"))
    {
        Why = NewWhy, Code = NewCode;
        return false;
    }
    if (!bThere)
    {
        return true;
    }
    // something is there, at a path the caller may write (McpCheckNewAssetPath judged that first), so it may be loaded
    const UObject* There = LoadObject<UObject>(nullptr, *(Package + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (There && There->IsA(Kind))
    {
        return true;
    }
    Why = FString::Printf(TEXT("%s holds %s, not the %s this compile writes there: name another weatherFolder"), *Package,
                          There ? *FString::Printf(TEXT("a %s"), *There->GetClass()->GetName()) : TEXT("an asset that does not load"), What);
    Code = TEXT("ASSET_ALREADY_EXISTS");
    return false;
}
} // namespace

FString AssetKey(const FString& Label, const FString& Component, const FString& PathName)
{
    return FString::Printf(TEXT("%s_%s_%08x"), *Label, *Component, FCrc::StrCrc32(*PathName));
}

FString AssetKey(const UStaticMeshComponent& Mesh)
{
    const AActor* Owner = Mesh.GetOwner();
    return AssetKey(Owner ? Owner->GetActorLabel() : FString(), Mesh.GetName(), Mesh.GetPathName());
}

FString MapName(const UStaticMeshComponent& Mesh) { return McpPhysicsLook::AssetName(TEXT("T_Weather_") + AssetKey(Mesh)); }

FString LookName(const UStaticMeshComponent& Mesh) { return McpPhysicsLook::AssetName(TEXT("MI_Weather_") + AssetKey(Mesh)); }

FString LookMaterialName(int32 Channel) { return FString::Printf(TEXT("M_EngineWireWeather_UV%d"), Channel); }

int32 MapChannel(const UStaticMeshComponent& Mesh)
{
    UStaticMesh* Static = Mesh.GetStaticMesh();
    const FStaticMeshRenderData* Render = Static ? Static->GetRenderData() : nullptr;
    if (!Render || Render->LODResources.Num() == 0)
    {
        return -1;
    }
    const int32 Light = Static->GetLightMapCoordinateIndex();
    return Light > 0 && Light < static_cast<int32>(Render->LODResources[0].GetNumTexCoords()) ? Light : 0;
}

bool CheckWrites(const FField& Field, const FString& Folder, FString& Why, FString& Code)
{
    TSet<int32> Channels;
    bool bThere = false;
    for (const UStaticMeshComponent* Mesh : Field.Components)
    {
        const int32 Channel = MapChannel(*Mesh);
        if (Channel < 0)
        {
            continue; // no render data: no map is baked for it
        }
        Channels.Add(Channel);
        if (!WritableAs(Folder, MapName(*Mesh), UTexture2D::StaticClass(), TEXT("weather map"), bThere, Why, Code)
            || !WritableAs(Folder, LookName(*Mesh), UMaterialInstanceConstant::StaticClass(), TEXT("weather look"), bThere, Why, Code))
        {
            return false;
        }
    }
    // a channel's overlay material is made once, compiled against an empty map made with it
    bool bAnyNew = false;
    for (const int32 Channel : Channels)
    {
        if (!WritableAs(Folder, LookMaterialName(Channel), UMaterial::StaticClass(), TEXT("weather overlay material"), bThere, Why, Code))
        {
            return false;
        }
        bAnyNew |= !bThere;
    }
    return !bAnyNew || WritableAs(Folder, EmptyMapName, UTexture2D::StaticClass(), TEXT("empty weather map"), bThere, Why, Code);
}
} // namespace McpWeather
