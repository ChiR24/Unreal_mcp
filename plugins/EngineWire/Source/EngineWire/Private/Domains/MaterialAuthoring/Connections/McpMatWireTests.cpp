// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/MaterialAuthoring/McpMatPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatWireTest, "EngineWire.MaterialAuthoring.WireChannels",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The channel a wire carries is said, is the source's own output where it has one, and stays when a Custom node's inputs are
// listed anew: a plant material read vertex alpha as height, and nobody could tell whether a longer list had lost the mask.
bool FMcpMatWireTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Path = TEXT("/Temp/McpMatWire_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/M_Wire");
    UMaterial* Material = NewObject<UMaterial>(CreatePackage(*Path), TEXT("M_Wire"), RF_Public | RF_Standalone | RF_Transactional);
    const auto Call = [&Path](const TCHAR* Action, const FString& Fields)
    {
        const FString Id = TEXT("mat-wire-test");
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(TEXT(R"({"subAction": "%s", "assetPath": "%s", "save": false, %s})"), Action, *Path, *Fields)), Payload);
        return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
    };
    const auto Node = [&Call](const TCHAR* Action, const FString& Fields)
    {
        const FMcpCapturedResponse Reply = Call(Action, Fields);
        return Reply.Result.IsValid() ? GetJsonStringField(Reply.Result, TEXT("nodeId")) : FString();
    };
    const FString Color = Node(TEXT("add_material_node"), TEXT(R"("nodeType": "VertexColor")"));
    const FString Uv = Node(TEXT("add_material_node"), TEXT(R"("nodeType": "TextureCoordinate")"));
    const FString Wind = Node(TEXT("add_custom_expression"), TEXT(R"("code": "return VA + T + Tint.x;", "outputType": "Float1", "inputs": [{"name": "VA"}, {"name": "T"}, {"name": "Tint"}])"));
    UMaterialExpressionCustom* Custom = nullptr;
    for (UMaterialExpression* Expression : MCP_GET_MATERIAL_EXPRESSIONS(Material))
    {
        Custom = Expression && Expression->GetName() == Wind ? Cast<UMaterialExpressionCustom>(Expression) : Custom;
    }
    if (TestTrue(TEXT("the nodes"), Custom && !Color.IsEmpty() && !Uv.IsEmpty()))
    {
        const auto Connect = [&](const FString& From, const TCHAR* Pin, const TCHAR* To)
        {
            const FMcpCapturedResponse Reply = Call(TEXT("connect_nodes"), FString::Printf(TEXT(R"("sourceNodeId": "%s", "sourcePin": "%s", "targetNodeId": "%s", "targetPin": "%s")"), *From, Pin, *Wind, To));
            TestTrue(FString::Printf(TEXT("%s is wired to %s (%s)"), Pin, To, *Reply.Message), Reply.bSuccess);
        };
        Connect(Color, TEXT("A"), TEXT("VA"));
        Connect(Uv, TEXT("G"), TEXT("T"));
        Connect(Color, TEXT("RGB"), TEXT("Tint"));
        const auto Wires = [Custom]
        {
            FString Out;
            for (const FCustomInput& Input : Custom->Inputs)
            {
                Out += FString::Printf(TEXT("%s=%d:%d%d%d%d "), *Input.InputName.ToString(), Input.Input.OutputIndex, Input.Input.MaskR ? 1 : 0, Input.Input.MaskG ? 1 : 0,
                                       Input.Input.MaskB ? 1 : 0, Input.Input.MaskA ? 1 : 0);
            }
            return Out;
        };
        TestEqual(TEXT("alpha from Vertex Color's own output, the texture coordinate's from a mask on the wire"), Wires(), FString(TEXT("VA=4:0001 T=0:0100 Tint=0:1110 ")));
        const FMcpCapturedResponse Updated = Call(TEXT("update_custom_expression"), FString::Printf(
            TEXT(R"("nodeId": "%s", "code": "return VA + T + Tint.x + More;", "inputs": [{"name": "More"}, {"name": "Tint"}, {"name": "T"}, {"name": "VA"}])"), *Wind));
        TestTrue(FString::Printf(TEXT("a longer list of inputs is taken (%s)"), *Updated.Message), Updated.bSuccess);
        TestEqual(TEXT("and each kept input keeps its wire and channel"), Wires(), FString(TEXT("More=0:0000 Tint=0:1110 T=0:0100 VA=4:0001 ")));

        const FMcpCapturedResponse Read = Call(TEXT("get_node_connections"), FString::Printf(TEXT(R"("nodeId": "%s", "direction": "inputs")"), *Wind));
        const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
        FString Said;
        for (const TSharedPtr<FJsonValue>& Row : Read.Result.IsValid() && Read.Result->TryGetArrayField(TEXT("connections"), Rows) ? *Rows : TArray<TSharedPtr<FJsonValue>>())
        {
            Said += GetJsonStringField(Row->AsObject(), TEXT("targetInput")) + TEXT("=") + GetJsonStringField(Row->AsObject(), TEXT("sourceChannels"), TEXT("all")) + TEXT(" ");
        }
        TestEqual(TEXT("which node_connections tells"), Said, FString(TEXT("Tint=all T=G VA=A ")));

        if (const FBoolProperty* Tessellates = FindFProperty<FBoolProperty>(UMaterial::StaticClass(), TEXT("bEnableTessellation")))
        {
            const FMcpCapturedResponse Moved = Call(TEXT("connect_nodes"), FString::Printf(TEXT(R"("sourceNodeId": "%s", "sourcePin": "A", "targetNodeId": "Main", "targetPin": "Displacement")"), *Color));
            TestTrue(FString::Printf(TEXT("a wire to Displacement switches on what makes it move the surface (%s)"), *Moved.Message),
                     Moved.bSuccess && Tessellates->GetPropertyValue_InContainer(Material) && Moved.Message.Contains(TEXT("DisplacementScaling")));
        }
    }
    Material->ClearFlags(RF_Public | RF_Standalone);
    Material->GetPackage()->SetDirtyFlag(false);
    Material->MarkAsGarbage();
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
