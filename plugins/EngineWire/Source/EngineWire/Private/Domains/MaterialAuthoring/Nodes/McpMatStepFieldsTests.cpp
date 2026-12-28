// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/MaterialAuthoring/McpMatPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "LandscapeGrassType.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionLandscapeGrassOutput.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatStepFieldsTest, "EngineWire.MaterialAuthoring.StepFields",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a batch's step says of its node is on the node, or the batch says which field nobody reads and runs nothing: five
// parameters sent as parameterName were all named Param, and the instances made of that material had none of them.
bool FMcpMatStepFieldsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Folder = TEXT("/Temp/McpMatStep_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UMaterial* Material = NewObject<UMaterial>(CreatePackage(*(Folder / TEXT("M_Step"))), TEXT("M_Step"), RF_Public | RF_Standalone | RF_Transactional);
    UMaterialParameterCollection* Power = NewObject<UMaterialParameterCollection>(CreatePackage(*(Folder / TEXT("MPC_Power"))), TEXT("MPC_Power"), RF_Public | RF_Standalone);
    Power->ScalarParameters.AddDefaulted_GetRef().ParameterName = TEXT("Mains");
    ULandscapeGrassType* Grass = NewObject<ULandscapeGrassType>(CreatePackage(*(Folder / TEXT("GT_Moor"))), TEXT("GT_Moor"), RF_Public | RF_Standalone);
    const auto Batch = [&Folder](const FString& Steps)
    {
        const FString Id = TEXT("mat-step-fields");
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(
            TEXT(R"({"subAction": "build_material_graph", "assetPath": "%s/M_Step", "operations": [%s]})"), *Folder, *Steps)), Payload);
        return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
    };
    const auto Nodes = [Material]
    {
        TArray<FString> Out;
        for (UMaterialExpression* Each : MCP_GET_MATERIAL_EXPRESSIONS(Material))
        {
            const UMaterialExpressionCollectionParameter* Collection = Cast<UMaterialExpressionCollectionParameter>(Each);
            const UMaterialExpressionScalarParameter* Scalar = Cast<UMaterialExpressionScalarParameter>(Each);
            const UMaterialExpressionVectorParameter* Vector = Cast<UMaterialExpressionVectorParameter>(Each);
            const UMaterialExpressionStaticBoolParameter* Switch = Cast<UMaterialExpressionStaticBoolParameter>(Each);
            Out.Add(Collection ? FString::Printf(TEXT("%s of %s"), *Collection->ParameterName.ToString(), *GetNameSafe(Collection->Collection))
                : Scalar ? FString::Printf(TEXT("%s %.2f"), *Scalar->ParameterName.ToString(), Scalar->DefaultValue)
                : Vector ? FString::Printf(TEXT("%s %.0f %.0f %.0f"), *Vector->ParameterName.ToString(), Vector->DefaultValue.R, Vector->DefaultValue.G, Vector->DefaultValue.B)
                : Cast<UMaterialExpressionCustom>(Each) ? Cast<UMaterialExpressionCustom>(Each)->Code
                : Switch ? FString::Printf(TEXT("%s %s"), *Switch->ParameterName.ToString(), Switch->DefaultValue ? TEXT("on") : TEXT("off")) : GetNameSafe(Each));
        }
        return FString::Join(Out, TEXT(", "));
    };
    const FMcpCapturedResponse Refused = Batch(TEXT(R"({"edit": "add_material_node", "nodeType": "ScalarParameter", "parameterName": "Shade"}, {"edit": "add_material_node", "nodeType": "ScalarParameter", "paramLabel": "Gloss"})"));
    TestTrue(TEXT("a field no step reads is named: ") + Refused.Message, !Refused.bSuccess && Refused.Message.Contains(TEXT("does not read paramLabel")) && Refused.Message.Contains(TEXT("parameterName")));
    TestEqual(TEXT("and nothing ran"), Nodes(), FString());
    const FMcpCapturedResponse Made = Batch(FString::Printf(TEXT(R"({"edit": "add_material_node", "nodeType": "ScalarParameter", "parameterName": "Shade", "defaultValue": 0.25},)")
        TEXT(R"({"edit": "add_material_node", "nodeType": "VectorParameter", "name": "Tint", "defaultValue": [1, 0, 1]},)")
        TEXT(R"({"edit": "add_material_node", "nodeType": "StaticSwitchParameter", "parameterName": "Worn", "defaultValue": true},)")
        TEXT(R"({"edit": "add_material_node", "nodeType": "CollectionParameter", "collection": "%s/MPC_Power", "parameterName": "Mains"})"), *Folder));
    TestEqual(TEXT("each node has the name and the value its step gave it: ") + Made.Message, Nodes(), FString(TEXT("Shade 0.25, Tint 1 0 1, Worn on, Mains of MPC_Power")));
    const FMcpCapturedResponse Edited = Batch(TEXT(R"({"edit": "add_custom_expression", "code": "return 1.5;"}, {"edit": "add_custom_expression", "code": "return 2.5;"},)")
        TEXT(R"({"edit": "update_custom_expression", "edits": [{"find": "2.5", "replaceWith": "3.5"}]})"));
    TestTrue(TEXT("an edit finds the Custom node that holds its text: ") + Edited.Message + TEXT(" ") + Nodes(), Nodes().EndsWith(TEXT("return 1.5;, return 3.5;")));
    const FMcpCapturedResponse Which = Batch(TEXT(R"({"edit": "update_custom_expression", "edits": [{"find": "return", "replaceWith": "give"}]})"));
    TestTrue(TEXT("one that two of them hold is not guessed: ") + Which.Message, !Which.bSuccess && Which.Message.Contains(TEXT("2 of them hold")) && Nodes().EndsWith(TEXT("return 3.5;")));
    // The list of a node is JSON, each row an object, and what it names is loaded: a grass node took it as the editor's text alone.
    const FMcpCapturedResponse Grown = Batch(FString::Printf(TEXT(R"({"edit": "add_material_node", "nodeType": "LandscapeGrassOutput", "properties": {"GrassTypes": [{"Name": "Grass", "GrassType": "%s/GT_Moor"}, {"Name": "Heath"}]}})"), *Folder));
    const auto& All = MCP_GET_MATERIAL_EXPRESSIONS(Material);
    const UMaterialExpressionLandscapeGrassOutput* const Grows = All.Num() > 0 ? Cast<UMaterialExpressionLandscapeGrassOutput>(All.Last()) : nullptr;
    TestTrue(TEXT("a list of objects is written on a node: ") + Grown.Message, Grows && Grows->GrassTypes.Num() == 2 && Grows->GrassTypes[0].GrassType == Grass && Grows->GrassTypes[1].Name == TEXT("Heath"));
    for (UObject* Each : {static_cast<UObject*>(Material), static_cast<UObject*>(Power), static_cast<UObject*>(Grass)})
    {
        Each->ClearFlags(RF_Public | RF_Standalone);
        Each->GetPackage()->SetDirtyFlag(false);
        Each->MarkAsGarbage();
    }
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
