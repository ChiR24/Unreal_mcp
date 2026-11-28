// Copyright (c) 2025 EngineWire Contributors
//
// The look of the weather (McpWeather.h): the baked maps shown on their meshes as an overlay, a translucent second
// pass over the mesh's own materials, so whatever the surface is made of it reads snowed on or wet. The overlay's
// material is authored through EngineWire's own material actions, one per UV channel the maps lie in:
//   snow cover = saturate(R * DepthScaleCm / FullCoverCm)
//   opacity    = lerp(G * WetOpacity, 1, cover)
//   base colour and roughness lerp from the wet film's (dark, glossy) to the snow's (white, matte) by cover.
// Each mesh gets an instance naming its own map and depth scale.

#include "Weather/McpWeather.h"

#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Texture/McpTextureShared.h"
#include "Engine/Texture2D.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "ScopedTransaction.h"

namespace McpWeather
{
namespace
{
const TCHAR* const MapParam = TEXT("WeatherMap");
const TCHAR* const DepthParam = TEXT("DepthScaleCm");

TSharedPtr<FJsonObject> LookEdit(const TCHAR* Kind, const TCHAR* Id, TFunctionRef<void(FJsonObject&)> Fill)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("edit"), Kind);
    if (Id)
    {
        Out->SetStringField(TEXT("id"), Id);
    }
    Fill(*Out);
    return Out;
}

TSharedPtr<FJsonValue> LookLink(const FString& From, const FString& To)
{
    return MakeShared<FJsonValueObject>(LookEdit(TEXT("connect_nodes"), nullptr, [&](FJsonObject& O) { O.SetStringField(TEXT("from"), From), O.SetStringField(TEXT("to"), To); }));
}

TSharedPtr<FJsonValue> LookScalar(const TCHAR* Id, const TCHAR* Name, double Default)
{
    return MakeShared<FJsonValueObject>(LookEdit(TEXT("add_scalar_parameter"), Id, [&](FJsonObject& O) { O.SetStringField(TEXT("parameterName"), Name), O.SetNumberField(TEXT("defaultValue"), Default); }));
}

TSharedPtr<FJsonValue> LookColour(const TCHAR* Id, const TCHAR* Name, const FVector& Default)
{
    return MakeShared<FJsonValueObject>(LookEdit(TEXT("add_vector_parameter"), Id, [&](FJsonObject& O) {
        O.SetStringField(TEXT("parameterName"), Name);
        O.SetArrayField(TEXT("defaultValue"), {MakeShared<FJsonValueNumber>(Default.X), MakeShared<FJsonValueNumber>(Default.Y), MakeShared<FJsonValueNumber>(Default.Z)});
    }));
}

TSharedPtr<FJsonValue> LookMath(const TCHAR* Id, const TCHAR* Operation, double ConstB = -1.0)
{
    return MakeShared<FJsonValueObject>(LookEdit(TEXT("add_math_node"), Id, [&](FJsonObject& O) {
        O.SetStringField(TEXT("operation"), Operation);
        if (ConstB >= 0.0)
        {
            O.SetNumberField(TEXT("constB"), ConstB);
        }
    }));
}

/** One material action run in-process, its reply taken as data. False with Why, Code when it failed. */
bool LookRun(UEngineWireSubsystem& Bridge, const FString& Id, const TSharedPtr<FJsonObject>& Payload, FString& Why, FString& Code)
{
    // the material actions live under manage_asset, routed by subAction as a call's are
    bool bTaken = false;
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { bTaken = Bridge.RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
    if (Reply.bSuccess)
    {
        return true;
    }
    Why = Reply.bCaptured ? Reply.Message : bTaken ? FString(TEXT("the material action gave no answer")) : FString(TEXT("no handler took the material action"));
    Code = Reply.ErrorCode.IsEmpty() ? TEXT("WEATHER_LOOK_FAILED") : Reply.ErrorCode;
    return false;
}

/** The overlay material for maps over UV channel Channel, made once in Folder. Null with Why, Code. */
UMaterial* LookBaseFor(UEngineWireSubsystem& Bridge, const FString& RequestId, int32 Channel, const FString& Folder, FString& Why, FString& Code)
{
    const FString Name = FString::Printf(TEXT("M_EngineWireWeather_UV%d"), Channel), Path = Folder / Name;
    if (UMaterial* Existing = LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet))
    {
        return Existing;
    }
    // the sampler needs a texture to compile against: a map with nothing on it
    const FString EmptyName = TEXT("T_EngineWireWeather_None");
    UTexture2D* Empty = McpTextureHandlers::CreateEmptyTexture(Folder, EmptyName, 4, 4, false);
    TArray<uint8> Black;
    Black.Init(0, 4 * 4 * 4);
    if (!Empty)
    {
        Why = FString::Printf(TEXT("the empty weather map %s/%s could not be made"), *Folder, *EmptyName), Code = TEXT("WEATHER_LOOK_FAILED");
        return nullptr;
    }
    Empty->SRGB = false, Empty->CompressionSettings = TC_VectorDisplacementmap, Empty->MipGenSettings = TMGS_NoMipmaps;
    if (!McpTextureHandlers::UpdateTextureBGRA8(Empty, 4, 4, Black) || !McpTextureHandlers::SaveTextureAsset(Empty))
    {
        Why = TEXT("the empty weather map could not be written"), Code = TEXT("WEATHER_LOOK_FAILED");
        return nullptr;
    }
    const TSharedPtr<FJsonObject> Create = MakeShared<FJsonObject>();
    Create->SetStringField(TEXT("subAction"), TEXT("create_material"));
    Create->SetStringField(TEXT("name"), Name);
    Create->SetStringField(TEXT("path"), Folder);
    Create->SetStringField(TEXT("blendMode"), TEXT("Translucent"));
    Create->SetStringField(TEXT("shadingModel"), TEXT("DefaultLit"));
    // lit per pixel: the wet film's gloss is a specular highlight, which volumetric translucency lighting has none of
    Create->SetStringField(TEXT("translucencyLightingMode"), TEXT("SurfacePerPixelLighting"));
    Create->SetBoolField(TEXT("save"), true);
    if (!LookRun(Bridge, RequestId + TEXT("#weather_material"), Create, Why, Code))
    {
        return nullptr;
    }
    TArray<TSharedPtr<FJsonValue>> Ops = {
        MakeShared<FJsonValueObject>(LookEdit(TEXT("add_texture_coordinate"), TEXT("uv"), [&](FJsonObject& O) { O.SetNumberField(TEXT("coordinateIndex"), Channel); })),
        MakeShared<FJsonValueObject>(LookEdit(TEXT("add_texture_sample"), TEXT("map"), [&](FJsonObject& O) {
            O.SetStringField(TEXT("parameterName"), MapParam), O.SetStringField(TEXT("texturePath"), Empty->GetPathName());
        })),
        LookScalar(TEXT("depth"), DepthParam, 50.0), LookScalar(TEXT("full"), TEXT("FullCoverCm"), 1.0), LookScalar(TEXT("wetOpacity"), TEXT("WetOpacity"), 0.45),
        LookScalar(TEXT("snowRough"), TEXT("SnowRoughness"), 0.85), LookScalar(TEXT("wetRough"), TEXT("WetRoughness"), 0.06),
        LookColour(TEXT("snowColour"), TEXT("SnowColour"), FVector(0.86, 0.9, 0.95)), LookColour(TEXT("wetColour"), TEXT("WetColour"), FVector(0.01, 0.012, 0.015)),
        LookMath(TEXT("cm"), TEXT("Multiply")), LookMath(TEXT("ratio"), TEXT("Divide")), LookMath(TEXT("cover"), TEXT("Clamp")),
        LookMath(TEXT("film"), TEXT("Multiply")), LookMath(TEXT("opacity"), TEXT("Lerp"), 1.0), LookMath(TEXT("colour"), TEXT("Lerp")), LookMath(TEXT("rough"), TEXT("Lerp")),
        LookLink(TEXT("$uv"), TEXT("$map.Coordinates")),
        LookLink(TEXT("$map.R"), TEXT("$cm.A")), LookLink(TEXT("$depth"), TEXT("$cm.B")),
        LookLink(TEXT("$cm"), TEXT("$ratio.A")), LookLink(TEXT("$full"), TEXT("$ratio.B")),
        LookLink(TEXT("$ratio"), TEXT("$cover.Input")),
        LookLink(TEXT("$map.G"), TEXT("$film.A")), LookLink(TEXT("$wetOpacity"), TEXT("$film.B")),
        LookLink(TEXT("$film"), TEXT("$opacity.A")), LookLink(TEXT("$cover"), TEXT("$opacity.Alpha")),
        LookLink(TEXT("$wetColour.RGB"), TEXT("$colour.A")), LookLink(TEXT("$snowColour.RGB"), TEXT("$colour.B")), LookLink(TEXT("$cover"), TEXT("$colour.Alpha")),
        LookLink(TEXT("$wetRough"), TEXT("$rough.A")), LookLink(TEXT("$snowRough"), TEXT("$rough.B")), LookLink(TEXT("$cover"), TEXT("$rough.Alpha")),
        LookLink(TEXT("$colour"), TEXT("Main.BaseColor")), LookLink(TEXT("$rough"), TEXT("Main.Roughness")), LookLink(TEXT("$opacity"), TEXT("Main.Opacity"))};
    const TSharedPtr<FJsonObject> Build = MakeShared<FJsonObject>();
    Build->SetStringField(TEXT("subAction"), TEXT("build_material_graph"));
    Build->SetStringField(TEXT("materialPath"), Path);
    Build->SetArrayField(TEXT("operations"), Ops);
    Build->SetBoolField(TEXT("save"), true);
    if (!LookRun(Bridge, RequestId + TEXT("#weather_graph"), Build, Why, Code))
    {
        Why = FString::Printf(TEXT("the weather material %s was not built: %s"), *Path, *Why);
        return nullptr;
    }
    UMaterial* Made = LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Made)
    {
        Why = FString::Printf(TEXT("the weather material %s was built but does not load"), *Path), Code = TEXT("WEATHER_LOOK_FAILED");
    }
    return Made;
}

FString AssetSafeName(const FString& In)
{
    FString Out;
    for (const TCHAR C : In)
    {
        Out.AppendChar(FChar::IsAlnum(C) ? C : TEXT('_'));
    }
    return Out;
}
} // namespace

bool ApplyLook(UEngineWireSubsystem& Bridge, const FString& RequestId, const TArray<FBaked>& Baked, double DepthScaleCm, const FString& Folder,
               TArray<TSharedPtr<FJsonValue>>& Rows, FString& Why, FString& Code)
{
    TMap<int32, UMaterial*> Bases;
    for (int32 I = 0; I < Baked.Num(); ++I)
    {
        const FBaked& B = Baked[I];
        UMaterial*& Base = Bases.FindOrAdd(B.Channel);
        Base = Base ? Base : LookBaseFor(Bridge, RequestId, B.Channel, Folder, Why, Code);
        if (!Base)
        {
            return false;
        }
        AActor* Owner = B.Mesh->GetOwner();
        const FString Name = FString::Printf(TEXT("MI_Weather_%s_%s"), *AssetSafeName(Owner ? Owner->GetActorLabel() : FString()), *AssetSafeName(B.Mesh->GetName()));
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
        if (!LookRun(Bridge, FString::Printf(TEXT("%s#weather_instance%d"), *RequestId, I), Call, Why, Code))
        {
            Why = FString::Printf(TEXT("the weather instance %s was not written: %s"), *Path, *Why);
            return false;
        }
        Instance = Instance ? Instance : LoadObject<UMaterialInstanceConstant>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Instance)
        {
            Why = FString::Printf(TEXT("the weather instance %s was made but does not load"), *Path), Code = TEXT("WEATHER_LOOK_FAILED");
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
#if !MCP_HAS_MESH_OVERLAY_MATERIAL
        // 5.0 has no overlay pass: the maps and materials are written for the mesh's own material to sample
        Row->SetBoolField(TEXT("overlay"), false);
#else
        {
            const FScopedTransaction Transaction(FText::FromString(TEXT("Apply Weather Look")));
            B.Mesh->Modify();
            B.Mesh->SetOverlayMaterial(Instance);
            B.Mesh->MarkPackageDirty();
        }
        Row->SetBoolField(TEXT("overlay"), B.Mesh->GetOverlayMaterial() == Instance);
#endif
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return true;
}
} // namespace McpWeather
