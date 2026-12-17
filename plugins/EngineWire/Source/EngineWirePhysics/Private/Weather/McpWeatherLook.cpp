// Copyright (c) 2025 EngineWire Contributors
//
// The look of the weather (McpWeather.h): the baked maps shown on their meshes as an overlay, a translucent second
// pass over the mesh's own materials, so whatever the surface is made of it reads snowed on or wet. The overlay's
// material is authored through EngineWire's own material actions, one per UV channel the maps lie in:
//   snow cover = saturate(R * DepthScaleCm / FullCoverCm)
//   opacity    = lerp(G * WetOpacity, 1, cover)
//   base colour and roughness lerp from the wet film's (dark, glossy) to the snow's (white, matte) by cover.
// Each mesh gets an instance naming its own map and depth scale, set as its overlay by ShowLooks inside the compile's
// one undo step; an overlay material the mesh had before is reported as replaced (undo puts it back).

#include "Weather/McpWeather.h"

#include "McpPhysicsLook.h"

#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Texture/McpTextureShared.h"
#include "Engine/Texture2D.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "UObject/Package.h"

namespace McpWeather
{
namespace
{
const TCHAR* const MapParam = TEXT("WeatherMap");
const TCHAR* const DepthParam = TEXT("DepthScaleCm");
const TCHAR* const LookFailed = TEXT("WEATHER_LOOK_FAILED");

/** The overlay material for maps over UV channel Channel, made once in Folder (what it saves added to Saved). Null with
 *  Why, Code. */
UMaterial* LookBaseFor(UEngineWireSubsystem& Bridge, const FString& RequestId, int32 Channel, const FString& Folder, TArray<FString>& Saved, FString& Why,
                       FString& Code)
{
    const FString Name = LookMaterialName(Channel), Path = Folder / Name;
    if (UMaterial* Existing = LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet))
    {
        return Existing;
    }
    // the sampler needs a texture to compile against: a map with nothing on it
    const FString EmptyName = EmptyMapName;
    UTexture2D* Empty = McpTextureHandlers::CreateEmptyTexture(Folder, EmptyName, 4, 4, false);
    TArray<uint8> Black;
    Black.Init(0, 4 * 4 * 4);
    if (!Empty)
    {
        Why = FString::Printf(TEXT("the empty weather map %s/%s could not be made"), *Folder, *EmptyName), Code = LookFailed;
        return nullptr;
    }
    Empty->SRGB = false, Empty->CompressionSettings = TC_VectorDisplacementmap, Empty->MipGenSettings = TMGS_NoMipmaps;
    if (!McpTextureHandlers::UpdateTextureBGRA8(Empty, 4, 4, Black) || !McpTextureHandlers::SaveTextureAsset(Empty))
    {
        Why = TEXT("the empty weather map could not be written"), Code = LookFailed;
        return nullptr;
    }
    Saved.Add(Empty->GetOutermost()->GetName());
    const TSharedPtr<FJsonObject> Create = MakeShared<FJsonObject>();
    Create->SetStringField(TEXT("subAction"), TEXT("create_material"));
    Create->SetStringField(TEXT("name"), Name);
    Create->SetStringField(TEXT("path"), Folder);
    Create->SetStringField(TEXT("blendMode"), TEXT("Translucent"));
    Create->SetStringField(TEXT("shadingModel"), TEXT("DefaultLit"));
    // lit per pixel: the wet film's gloss is a specular highlight, which volumetric translucency lighting has none of
    Create->SetStringField(TEXT("translucencyLightingMode"), TEXT("SurfacePerPixelLighting"));
    Create->SetBoolField(TEXT("save"), true);
    if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#weather_material"), Create, LookFailed, Why, Code))
    {
        return nullptr;
    }
    Saved.Add(Path);
    TArray<TSharedPtr<FJsonValue>> Ops = {
        MakeShared<FJsonValueObject>(McpPhysicsLook::Edit(TEXT("add_texture_coordinate"), TEXT("uv"), [&](FJsonObject& O) { O.SetNumberField(TEXT("coordinateIndex"), Channel); })),
        MakeShared<FJsonValueObject>(McpPhysicsLook::Edit(TEXT("add_texture_sample"), TEXT("map"), [&](FJsonObject& O) {
            O.SetStringField(TEXT("parameterName"), MapParam), O.SetStringField(TEXT("texturePath"), Empty->GetPathName());
        })),
        McpPhysicsLook::Scalar(TEXT("depth"), DepthParam, 50.0), McpPhysicsLook::Scalar(TEXT("full"), TEXT("FullCoverCm"), 1.0), McpPhysicsLook::Scalar(TEXT("wetOpacity"), TEXT("WetOpacity"), 0.45),
        McpPhysicsLook::Scalar(TEXT("snowRough"), TEXT("SnowRoughness"), 0.85), McpPhysicsLook::Scalar(TEXT("wetRough"), TEXT("WetRoughness"), 0.06),
        McpPhysicsLook::Colour(TEXT("snowColour"), TEXT("SnowColour"), FVector(0.86, 0.9, 0.95)), McpPhysicsLook::Colour(TEXT("wetColour"), TEXT("WetColour"), FVector(0.01, 0.012, 0.015)),
        McpPhysicsLook::Math(TEXT("cm"), TEXT("Multiply")), McpPhysicsLook::Math(TEXT("ratio"), TEXT("Divide")), McpPhysicsLook::Math(TEXT("cover"), TEXT("Clamp")),
        McpPhysicsLook::Math(TEXT("film"), TEXT("Multiply")), McpPhysicsLook::Math(TEXT("opacity"), TEXT("Lerp"), 1.0), McpPhysicsLook::Math(TEXT("colour"), TEXT("Lerp")), McpPhysicsLook::Math(TEXT("rough"), TEXT("Lerp")),
        McpPhysicsLook::Link(TEXT("$uv"), TEXT("$map.Coordinates")),
        McpPhysicsLook::Link(TEXT("$map.R"), TEXT("$cm.A")), McpPhysicsLook::Link(TEXT("$depth"), TEXT("$cm.B")),
        McpPhysicsLook::Link(TEXT("$cm"), TEXT("$ratio.A")), McpPhysicsLook::Link(TEXT("$full"), TEXT("$ratio.B")),
        McpPhysicsLook::Link(TEXT("$ratio"), TEXT("$cover.Input")),
        McpPhysicsLook::Link(TEXT("$map.G"), TEXT("$film.A")), McpPhysicsLook::Link(TEXT("$wetOpacity"), TEXT("$film.B")),
        McpPhysicsLook::Link(TEXT("$film"), TEXT("$opacity.A")), McpPhysicsLook::Link(TEXT("$cover"), TEXT("$opacity.Alpha")),
        McpPhysicsLook::Link(TEXT("$wetColour.RGB"), TEXT("$colour.A")), McpPhysicsLook::Link(TEXT("$snowColour.RGB"), TEXT("$colour.B")), McpPhysicsLook::Link(TEXT("$cover"), TEXT("$colour.Alpha")),
        McpPhysicsLook::Link(TEXT("$wetRough"), TEXT("$rough.A")), McpPhysicsLook::Link(TEXT("$snowRough"), TEXT("$rough.B")), McpPhysicsLook::Link(TEXT("$cover"), TEXT("$rough.Alpha")),
        McpPhysicsLook::Link(TEXT("$colour"), TEXT("Main.BaseColor")), McpPhysicsLook::Link(TEXT("$rough"), TEXT("Main.Roughness")), McpPhysicsLook::Link(TEXT("$opacity"), TEXT("Main.Opacity"))};
    const TSharedPtr<FJsonObject> Build = MakeShared<FJsonObject>();
    Build->SetStringField(TEXT("subAction"), TEXT("build_material_graph"));
    Build->SetStringField(TEXT("materialPath"), Path);
    Build->SetArrayField(TEXT("operations"), Ops);
    Build->SetBoolField(TEXT("save"), true);
    if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#weather_graph"), Build, LookFailed, Why, Code))
    {
        Why = FString::Printf(TEXT("the weather material %s was not built: %s"), *Path, *Why);
        return nullptr;
    }
    UMaterial* Made = LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Made)
    {
        Why = FString::Printf(TEXT("the weather material %s was built but does not load"), *Path), Code = LookFailed;
    }
    return Made;
}

} // namespace

bool ApplyLook(UEngineWireSubsystem& Bridge, const FString& RequestId, TArray<FBaked>& Baked, double DepthScaleCm, const FString& Folder,
               TArray<TSharedPtr<FJsonValue>>& Rows, TArray<FString>& Saved, FString& Why, FString& Code)
{
    TMap<int32, UMaterial*> Bases;
    for (int32 I = 0; I < Baked.Num(); ++I)
    {
        FBaked& B = Baked[I];
        UMaterial*& Base = Bases.FindOrAdd(B.Channel);
        Base = Base ? Base : LookBaseFor(Bridge, RequestId, B.Channel, Folder, Saved, Why, Code);
        if (!Base)
        {
            return false;
        }
        AActor* Owner = B.Mesh->GetOwner();
        const FString Name = LookName(*B.Mesh);
        const FString Path = Folder / Name;
        UMaterialInstanceConstant* Instance = LoadObject<UMaterialInstanceConstant>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        TArray<TSharedPtr<FJsonValue>> Params;
        for (const bool bMap : {true, false})
        {
            const TSharedPtr<FJsonObject> P = MakeShared<FJsonObject>();
            P->SetStringField(TEXT("parameterName"), bMap ? MapParam : DepthParam);
            P->SetStringField(TEXT("parameterType"), bMap ? TEXT("texture") : TEXT("scalar"));
            bMap ? P->SetStringField(TEXT("texturePath"), B.Map->GetPathName()) : P->SetNumberField(TEXT("value"), DepthScaleCm);
            Params.Add(MakeShared<FJsonValueObject>(P));
        }
        // a new instance of the channel's material, or the one this mesh already has given its new map
        const TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
        Call->SetStringField(TEXT("subAction"), Instance ? TEXT("set_material_parameter") : TEXT("create_material_instance"));
        Call->SetStringField(Instance ? TEXT("assetPath") : TEXT("name"), Instance ? Path : Name);
        if (!Instance)
        {
            Call->SetStringField(TEXT("parentMaterial"), Base->GetPathName());
            Call->SetStringField(TEXT("savePath"), Folder);
        }
        Call->SetArrayField(TEXT("parameters"), Params);
        Call->SetBoolField(TEXT("save"), true);
        if (!McpPhysicsLook::Run(Bridge, FString::Printf(TEXT("%s#weather_instance%d"), *RequestId, I), Call, LookFailed, Why, Code))
        {
            Why = FString::Printf(TEXT("the weather instance %s was not written: %s"), *Path, *Why);
            return false;
        }
        Saved.Add(Path);
        Instance = Instance ? Instance : LoadObject<UMaterialInstanceConstant>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Instance)
        {
            Why = FString::Printf(TEXT("the weather instance %s was made but does not load"), *Path), Code = LookFailed;
            return false;
        }
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actor"), Owner ? Owner->GetActorLabel() : FString());
        Row->SetStringField(TEXT("component"), B.Mesh->GetName());
        Row->SetStringField(TEXT("map"), B.Map->GetPathName());
        Row->SetNumberField(TEXT("mapSize"), B.Size);
        Row->SetNumberField(TEXT("uvChannel"), B.Channel);
        Row->SetStringField(TEXT("material"), Instance->GetPathName());
        Row->SetNumberField(B.bSnow ? TEXT("maxSnowCm") : TEXT("maxWetness"), McpFindings::Round(B.Most, 1e-3));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        B.Look = Instance;
    }
    return true;
}

void ShowLooks(const TArray<FBaked>& Baked, const TArray<TSharedPtr<FJsonValue>>& Rows)
{
    for (int32 I = 0; I < Baked.Num() && I < Rows.Num(); ++I)
    {
#if MCP_HAS_MESH_OVERLAY_MATERIAL
        UStaticMeshComponent& Mesh = *Baked[I].Mesh;
        const TSharedPtr<FJsonObject> Row = Rows[I]->AsObject();
        // an overlay the mesh already had (not this look, which a recompile sets again) is replaced: say which, or that
        // it lies outside the caller's paths
        const UMaterialInterface* Before = Mesh.GetOverlayMaterial();
        if (Before && Before != Baked[I].Look)
        {
            Row->SetStringField(TEXT("replacedOverlay"), McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Before) ? Before->GetPathName()
                                                                                                                      : FString(TEXT("an overlay material outside the paths this caller may see")));
        }
        if (AActor* Owner = Mesh.GetOwner())
        {
            Owner->Modify();
        }
        Mesh.Modify();
        Mesh.SetOverlayMaterial(Baked[I].Look);
        Mesh.MarkPackageDirty();
        Row->SetBoolField(TEXT("overlay"), Mesh.GetOverlayMaterial() == Baked[I].Look);
#else
        // 5.0 has no overlay pass: the maps and materials are written for the mesh's own material to sample
        Rows[I]->AsObject()->SetBoolField(TEXT("overlay"), false);
#endif
    }
}

void LooksTakenBack(const TArray<FBaked>& Baked, const TArray<TSharedPtr<FJsonValue>>& Rows)
{
    for (int32 I = 0; I < Baked.Num() && I < Rows.Num(); ++I)
    {
        const TSharedPtr<FJsonObject> Row = Rows[I]->AsObject();
        // undo put each mesh's overlay back: nothing was replaced, and the mesh shows this look only if it did before
        Row->RemoveField(TEXT("replacedOverlay"));
#if MCP_HAS_MESH_OVERLAY_MATERIAL
        Row->SetBoolField(TEXT("overlay"), Baked[I].Mesh && Baked[I].Mesh->GetOverlayMaterial() == Baked[I].Look);
#else
        Row->SetBoolField(TEXT("overlay"), false);
#endif
    }
}
} // namespace McpWeather
