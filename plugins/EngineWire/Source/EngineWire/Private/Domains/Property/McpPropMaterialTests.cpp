// Copyright (c) 2025 EngineWire Contributors

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "MaterialEditingLibrary.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPropMaterialInstancesTest, "EngineWire.Property.MaterialInstances", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A property written on a material reaches its instances that have shaders of their own, and so does the undo of it: the engine tells the
// material alone. And one made masked gives them the shaders a mask needs. UE 5.9 plans by those an instance still has, whose mask cut
// nothing out: a landscape's copies went without the pixel shader of its shadow, and the first drawing after that ended the editor.
bool FMcpPropMaterialInstancesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!FApp::CanEverRender())
    {
        AddInfo(TEXT("No renderer, so no shader is made."));
        return true;
    }
    const FString Folder = TEXT("/Temp/McpPropMaterial_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UMaterial* const Material = NewObject<UMaterial>(CreatePackage(*(Folder / TEXT("M_Ground"))), TEXT("M_Ground"), RF_Public | RF_Standalone | RF_Transactional);
    UMaterialEditingLibrary::ConnectMaterialProperty(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionScalarParameter::StaticClass(), -300, 0), FString(), MP_OpacityMask);
    Material->PostEditChange();
    UMaterialInstanceConstant* const Child = NewObject<UMaterialInstanceConstant>(CreatePackage(*(Folder / TEXT("MI_Ground"))), TEXT("MI_Ground"), RF_Public | RF_Standalone);
    Child->SetParentEditorOnly(Material);
    Child->BasePropertyOverrides.bOverride_TwoSided = true;
    Child->BasePropertyOverrides.TwoSided = true;
    Child->PostEditChange();
    // Its shaders are planned for the material as it is now, by the id the material gets with each change.
    const auto Knows = [Material, Child]
    {
        const FMaterialResource* const Own = MCP_GET_MATERIAL_RESOURCE(Child);
        const FMaterialShaderMap* const Shaders = Own ? Own->GetGameThreadShaderMap() : nullptr;
        return Child->bHasStaticPermutationResource && Shaders && Shaders->GetShaderMapId().BaseMaterialId == Material->StateId;
    };
    // Only a mask has a pixel shader for its shadow.
    const auto CutsShadow = [Child]
    {
        const FMaterialResource* const Own = MCP_GET_MATERIAL_RESOURCE(Child);
        const FMaterialShaderMap* const Shaders = Own ? Own->GetGameThreadShaderMap() : nullptr;
        for (TLinkedList<FShaderType*>::TIterator It(FShaderType::GetTypeList()); Shaders && It; It.Next())
        {
            const FHashedName Name = (*It)->GetHashedName();
            if (FString((*It)->GetName()).StartsWith(TEXT("TShadowDepthPS")) &&
                Shaders->GetShaderMapId().ShaderTypeDependencies.ContainsByPredicate([&Name](const FShaderTypeDependency& Each) { return Each.ShaderTypeName == Name; }))
            {
                return true;
            }
        }
        return false;
    };
    TestTrue(TEXT("an instance with shaders of its own, and none for a mask"), Knows() && !CutsShadow());
    const FGuid Solid = Material->StateId;
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("action"), TEXT("set_property"));
    Payload->SetStringField(TEXT("objectPath"), Material->GetPathName());
    Payload->SetStringField(TEXT("propertyName"), TEXT("BlendMode"));
    Payload->SetStringField(TEXT("value"), TEXT("BLEND_Masked"));
    Payload->SetBoolField(TEXT("markDirty"), false);
    const FMcpCapturedResponse Made = McpCaptureResponse(TEXT("prop-material"), [&]
    {
        GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(TEXT("prop-material"), TEXT("inspect"), Payload, nullptr);
    }, false);
    TestTrue(TEXT("the material is masked: ") + Made.Message, Made.bSuccess && Material->BlendMode == BLEND_Masked && Material->StateId != Solid);
    TestTrue(TEXT("and its instance has shaders for that"), Knows());
    TestTrue(TEXT("the one of a mask's shadow among them"), CutsShadow());
    const FGuid Masked = Material->StateId;
    TestTrue(TEXT("undone"), GEditor->UndoTransaction() && Material->BlendMode == BLEND_Opaque && Material->StateId != Masked);
    TestTrue(TEXT("the instance has those of a solid one again"), Knows() && !CutsShadow());
    Material->BlendMode = BLEND_Masked;
    {
        FMaterialUpdateContext Apply; // what the material editor's Apply does, for the log: this is how the engine plans by itself
        Apply.AddMaterial(Material);
        Material->PostEditChange();
    }
    AddInfo(CutsShadow() ? TEXT("This engine plans a new mask's shadow by itself.") : TEXT("This engine leaves a new mask's shadow out of its plan."));
    for (UObject* Each : {static_cast<UObject*>(Child), static_cast<UObject*>(Material)})
    {
        Each->ClearFlags(RF_Public | RF_Standalone);
        Each->GetPackage()->SetDirtyFlag(false);
        Each->MarkAsGarbage();
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("property material test")));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
