// Copyright (c) 2025 EngineWire Contributors
//
// A write that asks for no consent is one a caller can take back; tests/unit/capability-records/asking-writes.test.ts
// lists the ones that ask. Here each kind of edit in place that asks for nothing is made on a real asset and undone
// once, and what it changed is as it was. And none of them reaches engine content, which every project shares.

#include "Testing/McpIsolatedTest.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EditorAssetLibrary.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/UserDefinedEnum.h"
#include "EngineWireSubsystem.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "PhysicsEngine/BodySetup.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetFreeWritesTest, "EngineWire.AssetWorkflow.FreeWritesUndo",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetFreeWritesEngineTest, "EngineWire.AssetWorkflow.FreeWritesKeepEngine",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpAssetFreeWritesTest
{
struct FEdit
{
    const TCHAR* Action;
    FString Fields;
    const UObject* Asset;
    TFunction<FString()> Look; // what the edit changes, as text
};

// Object's property Name.
TFunction<FString()> Of(const UObject* Object, const TCHAR* Name)
{
    return [Object, Name]
    {
        FString Text;
        const FProperty* Property = Object->GetClass()->FindPropertyByName(Name);
        if (Property)
        {
            Property->ExportText_InContainer(0, Text, Object, Object, const_cast<UObject*>(Object), PPF_None);
        }
        return Property ? Text : FString::Printf(TEXT("no property %s"), Name);
    };
}

FMcpCapturedResponse Run(const TCHAR* Action, const FString& Fields, const UObject& Asset)
{
    TSharedPtr<FJsonObject> Payload;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Fields), Payload);
    Payload->SetStringField(TEXT("subAction"), Action);
    for (const TCHAR* Key : {TEXT("assetPath"), TEXT("materialPath"), TEXT("enumPath")})
    {
        Payload->SetStringField(Key, Asset.GetPathName());
    }
    Payload->SetBoolField(TEXT("save"), false);
    const FString Id = TEXT("asset-free-writes-test");
    return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
}
} // namespace McpAssetFreeWritesTest

bool FMcpAssetFreeWritesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpAssetFreeWritesTest;
    // Under /Temp, which nothing saves: an action that always saves then answers that it could not, its edit made.
    const FString Folder = TEXT("/Temp/McpFreeWrites_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
    const auto Package = [&Folder](const TCHAR* Name) { return CreatePackage(*(Folder / Name)); };
    UMaterial* Material = NewObject<UMaterial>(Package(TEXT("M_Free")), TEXT("M_Free"), Flags);
    UMaterialInstanceConstant* Instance = NewObject<UMaterialInstanceConstant>(Package(TEXT("MI_Free")), TEXT("MI_Free"), Flags);
    UMaterialFunction* Function = NewObject<UMaterialFunction>(Package(TEXT("MF_Free")), TEXT("MF_Free"), Flags);
    UMaterialParameterCollection* Collection = NewObject<UMaterialParameterCollection>(Package(TEXT("MPC_Free")), TEXT("MPC_Free"), Flags);
    UTexture2D* Texture = NewObject<UTexture2D>(Package(TEXT("T_Free")), TEXT("T_Free"), Flags);
    UUserDefinedEnum* Enum = Cast<UUserDefinedEnum>(FEnumEditorUtils::CreateUserDefinedEnum(Package(TEXT("E_Free")), TEXT("E_Free"), Flags));
    const UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    UStaticMesh* Mesh = Cube ? DuplicateObject<UStaticMesh>(Cube, Package(TEXT("SM_Free")), TEXT("SM_Free")) : nullptr;
    if (!TestTrue(TEXT("the assets"), Material && Instance && Function && Collection && Texture && Enum && Mesh && Mesh->GetBodySetup()))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        GEditor->Trans->Reset(FText::FromString(TEXT("Mcp free writes test")));
        for (UObject* Made : TArray<UObject*>{Instance, Material, Function, Collection, Texture, Enum, Mesh})
        {
            Made->ClearFlags(RF_Public | RF_Standalone);
            Made->GetPackage()->SetDirtyFlag(false);
            Made->MarkAsGarbage();
        }
    };
    Run(TEXT("add_scalar_parameter"), TEXT(R"({"parameterName": "Wear", "defaultValue": 0.5})"), *Material);
    Instance->SetParentEditorOnly(Material);
    Mesh->SetMaterial(0, Material);
    Texture->Source.Init(8, 8, 1, 1, TSF_BGRA8);
    Texture->PostEditChange();
    Run(TEXT("add_enum_value"), TEXT(R"({"valueName": "Melee"})"), *Enum);
    UEditorAssetLibrary::SetMetadataTag(Material, TEXT("State"), TEXT("old"));

    const auto State = [Material] { return UEditorAssetLibrary::GetMetadataTag(Material, TEXT("State")); };
    const auto Values = [Enum]
    {
        FString Text;
        for (int32 Index = 0; Index < Enum->NumEnums(); ++Index)
        {
            Text += Enum->GetDisplayNameTextByIndex(Index).ToString() + TEXT(" ");
        }
        return Text;
    };
    const TArray<FEdit> Edits = {
        {TEXT("set_metadata"), TEXT(R"({"metadata": {"State": "new"}})"), Material, State},
        {TEXT("set_tags"), TEXT(R"({"tags": ["State"]})"), Material, State},
        {TEXT("set_blend_mode"), TEXT(R"({"blendMode": "Masked"})"), Material, Of(Material, TEXT("BlendMode"))},
        {TEXT("set_two_sided"), TEXT(R"({"value": true})"), Material, Of(Material, TEXT("TwoSided"))},
        {TEXT("set_shading_model"), TEXT(R"({"shadingModel": "Unlit"})"), Material, Of(Material, TEXT("ShadingModel"))},
        {TEXT("set_material_usage"), TEXT(R"({"usage": "SkeletalMesh", "value": true})"), Material, Of(Material, TEXT("bUsedWithSkeletalMesh"))},
        {TEXT("add_custom_expression"), TEXT(R"({"code": "return 1;"})"), Material, [Material] { return FString::FromInt(MCP_GET_MATERIAL_EXPRESSIONS(Material).Num()); }},
        {TEXT("add_function_input"), TEXT(R"({"inputName": "Tint"})"), Function, [Function] { return FString::FromInt(MCP_GET_FUNCTION_EXPRESSIONS(Function).Num()); }},
        {TEXT("set_scalar_parameter_value"), TEXT(R"({"parameterName": "Wear", "value": 0.9})"), Instance, Of(Instance, TEXT("ScalarParameterValues"))},
        {TEXT("create_parameter_collection"), FString::Printf(TEXT(R"({"name": "MPC_Free", "path": "%s", "scalars": [{"name": "Wetness", "default": 0.8}]})"), *Folder),
            Collection, Of(Collection, TEXT("ScalarParameters"))},
        {TEXT("set_compression_settings"), TEXT(R"({"compressionSettings": "TC_Grayscale"})"), Texture, Of(Texture, TEXT("CompressionSettings"))},
        {TEXT("set_texture_group"), TEXT(R"({"textureGroup": "TEXTUREGROUP_UI"})"), Texture, Of(Texture, TEXT("LODGroup"))},
        {TEXT("set_lod_bias"), TEXT(R"({"lodBias": 1})"), Texture, Of(Texture, TEXT("LODBias"))},
        {TEXT("set_streaming_priority"), TEXT(R"({"neverStream": true})"), Texture, Of(Texture, TEXT("NeverStream"))},
        {TEXT("set_mesh_materials"), TEXT(R"({"materials": [{"slot": 0, "materialPath": "/Engine/EngineMaterials/WorldGridMaterial"}]})"), Mesh, Of(Mesh, TEXT("StaticMaterials"))},
        {TEXT("set_mesh_build_settings"), TEXT(R"({"buildSettings": {"DistanceFieldResolutionScale": 3}})"), Mesh, Of(Mesh, TEXT("SourceModels"))},
        {TEXT("set_mesh_collision"), TEXT(R"({"collisionType": "sphere"})"), Mesh, Of(Mesh->GetBodySetup(), TEXT("AggGeom"))},
        {TEXT("nanite_rebuild_mesh"), TEXT(R"({"enabled": true, "trianglePercent": 37})"), Mesh, Of(Mesh, TEXT("NaniteSettings"))},
        {TEXT("add_enum_value"), TEXT(R"({"valueName": "Ranged"})"), Enum, Values},
        {TEXT("rename_enum_value"), TEXT(R"({"valueName": "Melee", "newValueName": "Sword"})"), Enum, Values},
    };
    for (const FEdit& Edit : Edits)
    {
        const FString Before = Edit.Look();
        const FMcpCapturedResponse Reply = Run(Edit.Action, Edit.Fields, *Edit.Asset);
        if (TestTrue(*FString::Printf(TEXT("%s changes what it says (%s)"), Edit.Action, *Reply.Message), Edit.Look() != Before))
        {
            TestTrue(*FString::Printf(TEXT("%s leaves an undo step"), Edit.Action), GEditor->UndoTransaction());
            TestEqual(*FString::Printf(TEXT("one undo of %s gives it back"), Edit.Action), Edit.Look(), Before);
        }
    }
    return true;
}

bool FMcpAssetFreeWritesEngineTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpAssetFreeWritesTest;
    const UObject* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    const UObject* Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
    const UObject* Material = LoadObject<UMaterial>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
    if (!TestTrue(TEXT("the engine's assets"), Mesh && Texture && Material))
    {
        return false;
    }
    const TArray<FEdit> Edits = {
        {TEXT("set_mesh_materials"), TEXT(R"({"materials": [{"slot": 0, "materialPath": "/Engine/EngineMaterials/DefaultMaterial"}]})"), Mesh, Of(Mesh, TEXT("StaticMaterials"))},
        {TEXT("set_mesh_collision"), TEXT(R"({"collisionType": "sphere"})"), Mesh, Of(Mesh, TEXT("BodySetup"))},
        {TEXT("set_mesh_build_settings"), TEXT(R"({"buildSettings": {"DistanceFieldResolutionScale": 3}})"), Mesh, Of(Mesh, TEXT("SourceModels"))},
        {TEXT("nanite_rebuild_mesh"), TEXT(R"({"enabled": true, "trianglePercent": 37})"), Mesh, Of(Mesh, TEXT("NaniteSettings"))},
        {TEXT("generate_lods"), TEXT(R"({"lodCount": 3})"), Mesh, Of(Mesh, TEXT("SourceModels"))},
        {TEXT("set_metadata"), TEXT(R"({"metadata": {"McpState": "new"}})"), Mesh, Of(Mesh, TEXT("StaticMaterials"))},
        {TEXT("set_tags"), TEXT(R"({"tags": ["McpState"]})"), Mesh, Of(Mesh, TEXT("StaticMaterials"))},
        {TEXT("set_compression_settings"), TEXT(R"({"compressionSettings": "TC_Grayscale"})"), Texture, Of(Texture, TEXT("CompressionSettings"))},
        {TEXT("set_blend_mode"), TEXT(R"({"blendMode": "Additive"})"), Material, Of(Material, TEXT("BlendMode"))},
        {TEXT("create_folder"), TEXT(R"({"path": "/Engine/McpNoSuchFolder"})"), Mesh, [] { return FString(UEditorAssetLibrary::DoesDirectoryExist(TEXT("/Engine/McpNoSuchFolder")) ? TEXT("there") : TEXT("none")); }},
        {TEXT("import"), TEXT(R"({"sourcePath": "Config/DefaultEngine.ini", "destinationPath": "/Engine/McpNoSuchFolder/T_None"})"), Mesh, Of(Mesh, TEXT("StaticMaterials"))},
    };
    for (const FEdit& Edit : Edits)
    {
        const FString Before = Edit.Look();
        const bool bWasDirty = Edit.Asset->GetPackage()->IsDirty();
        const FMcpCapturedResponse Reply = Run(Edit.Action, Edit.Fields, *Edit.Asset);
        TestTrue(*FString::Printf(TEXT("%s refuses engine content (%s, %s)"), Edit.Action, *Reply.ErrorCode, *Reply.Message),
                 !Reply.bSuccess && Reply.ErrorCode == TEXT("ENGINE_CONTENT"));
        TestTrue(*FString::Printf(TEXT("%s leaves it as it was"), Edit.Action), Edit.Look() == Before && Edit.Asset->GetPackage()->IsDirty() == bWasDirty);
    }
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
