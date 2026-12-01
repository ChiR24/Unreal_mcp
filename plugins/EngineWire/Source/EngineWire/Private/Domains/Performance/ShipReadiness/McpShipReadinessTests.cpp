// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpShipReadinessTest, "EngineWire.Performance.ShipReadiness",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpShipReadinessTests
{
TSet<FString> FindingsOf(const McpDatalog::FFactSet& Facts, FString& Error)
{
    using McpDatalog::FValue;
    McpDatalog::FEngine Rules;
    TSet<FString> Out;
    if (McpRuleSets::Run(TEXT("ship_readiness"), Facts, Rules, Error))
    {
        for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
        {
            Out.Add(FString::Printf(TEXT("%s/%s/%lld"), *Row[0].Text, *Row[1].Text, Row[3].Int));
        }
        for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("status")))
        {
            Out.Add(Row[0].Text + TEXT("=") + Row[1].Text);
        }
    }
    return Out;
}

void Cfg(McpDatalog::FFactSet& Facts, const TCHAR* Scope, const TCHAR* Key, const TCHAR* Value, double Number = -1.0)
{
    using McpDatalog::FValue;
    Facts.Add(TEXT("cfg"), {FValue::Symbol(Scope), FValue::Symbol(Key), FValue::Symbol(Value)});
    if (Number >= 0.0)
    {
        Facts.Add(TEXT("cfg_num"), {FValue::Symbol(Scope), FValue::Symbol(Key), FValue::Float(Number)});
    }
}

McpDatalog::FFactSet Base()
{
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    for (const TCHAR* P : {TEXT("mobile"), TEXT("console"), TEXT("xr"), TEXT("webgpu")}) Facts.Add(TEXT("target"), {FValue::Symbol(P)});
    for (const TPair<const TCHAR*, int64> S : {TPair<const TCHAR*, int64>(TEXT("play_target_sdk"), 36), {TEXT("webgpu_texture"), 8192}, {TEXT("webgpu_textures"), 16}, {TEXT("webgpu_buffer"), 268435456}})
        Facts.Add(TEXT("setting"), {FValue::Symbol(S.Key), FValue::Number(S.Value)});
    return Facts;
}
} // namespace McpShipReadinessTests

bool FMcpShipReadinessTest::RunTest(const FString&)
{
    using McpDatalog::FValue;
    using namespace McpShipReadinessTests;
    FString Error;
    // A template project: every store and platform requirement the rules know fails.
    McpDatalog::FFactSet Template = Base();
    Cfg(Template, TEXT("android"), TEXT("PackageName"), TEXT("com.YourCompany.[PROJECT]"));
    Cfg(Template, TEXT("android"), TEXT("TargetSDKVersion"), TEXT("34"), 34);
    Cfg(Template, TEXT("android"), TEXT("bBuildForArm64"), TEXT("False"));
    Cfg(Template, TEXT("android"), TEXT("bBuildForES31"), TEXT("True"));
    Cfg(Template, TEXT("ios"), TEXT("BundleIdentifier"), TEXT("com.YourCompany.$(PROJECT_NAME)"));
    Cfg(Template, TEXT("renderer"), TEXT("r.TextureStreaming"), TEXT("0"), 0);
    Cfg(Template, TEXT("renderer"), TEXT("vr.InstancedStereo"), TEXT("0"), 0);
    Cfg(Template, TEXT("renderer"), TEXT("r.ForwardShading"), TEXT("0"), 0);
    Cfg(Template, TEXT("renderer"), TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("1"), 1);
    Cfg(Template, TEXT("packaging"), TEXT("bUseIoStore"), TEXT("False"));
    Template.Add(TEXT("plugin"), {FValue::Symbol(TEXT("OpenXR")), FValue::Number(0)});
    Template.Add(TEXT("texture"), {FValue::Number(0), FValue::Symbol(TEXT("mobile")), FValue::Number(4096)});
    Template.Add(TEXT("texture"), {FValue::Number(0), FValue::Symbol(TEXT("webgpu")), FValue::Number(4096)});
    Template.Add(TEXT("texture"), {FValue::Number(1), FValue::Symbol(TEXT("mobile")), FValue::Number(16384)});
    Template.Add(TEXT("texture"), {FValue::Number(1), FValue::Symbol(TEXT("webgpu")), FValue::Number(16384)});
    Template.Add(TEXT("material"), {FValue::Number(0), FValue::Number(17)});
    Template.Add(TEXT("buffer"), {FValue::Number(0), FValue::Number(300000000)});
    Template.Add(TEXT("nanite"), {FValue::Number(0)});
    Template.Add(TEXT("action"), {FValue::Number(0), FValue::Number(0)});
    Template.Add(TEXT("action"), {FValue::Number(1), FValue::Number(1)});
    const TSet<FString> Bad = FindingsOf(Template, Error);
    TestTrue(TEXT("rule set runs: ") + Error, Error.IsEmpty());
    for (const TCHAR* Expected : {TEXT("mobile/package_name_default/0"), TEXT("mobile/target_sdk_low/0"), TEXT("mobile/no_arm64/0"), TEXT("mobile/bundle_id_default/0"),
             TEXT("mobile/texture_too_large/0"), TEXT("mobile/texture_too_large/1"), TEXT("mobile/nanite_fallback/0"), TEXT("console/action_no_gamepad/0"),
             TEXT("console/texture_streaming_off/0"), TEXT("console/io_store_off/0"), TEXT("xr/openxr_off/0"), TEXT("xr/instanced_stereo_off/0"),
             TEXT("xr/mobile_multiview_off/0"), TEXT("xr/deferred_shading/0"), TEXT("xr/lumen_in_stereo/0"), TEXT("webgpu/texture_too_large/1"),
             TEXT("webgpu/material_textures/0"), TEXT("webgpu/buffer_too_large/0"), TEXT("webgpu/nanite_atomics/0"),
             TEXT("mobile=not_ready"), TEXT("console=not_ready"), TEXT("xr=not_ready"), TEXT("webgpu=not_ready")})
    {
        TestTrue(FString::Printf(TEXT("template project: %s"), Expected), Bad.Contains(Expected));
    }
    TestFalse(TEXT("an action on the gamepad is fine"), Bad.Contains(TEXT("console/action_no_gamepad/1")));
    TestFalse(TEXT("4096 fits WebGPU"), Bad.Contains(TEXT("webgpu/texture_too_large/0")));

    // A project set up for each platform: nothing blocks, and Vulkan alone takes 4096.
    McpDatalog::FFactSet Good = Base();
    Cfg(Good, TEXT("android"), TEXT("PackageName"), TEXT("com.studio.game"));
    Cfg(Good, TEXT("android"), TEXT("TargetSDKVersion"), TEXT("36"), 36);
    Cfg(Good, TEXT("android"), TEXT("bBuildForArm64"), TEXT("True"));
    Cfg(Good, TEXT("android"), TEXT("bSupportsVulkan"), TEXT("True"));
    Cfg(Good, TEXT("android_renderer"), TEXT("vr.MobileMultiView"), TEXT("True"));
    Cfg(Good, TEXT("ios"), TEXT("BundleIdentifier"), TEXT("com.studio.game"));
    Cfg(Good, TEXT("renderer"), TEXT("vr.InstancedStereo"), TEXT("1"), 1);
    Cfg(Good, TEXT("renderer"), TEXT("r.ForwardShading"), TEXT("1"), 1);
    Good.Add(TEXT("plugin"), {FValue::Symbol(TEXT("OpenXR")), FValue::Number(1)});
    Good.Add(TEXT("texture"), {FValue::Number(0), FValue::Symbol(TEXT("mobile")), FValue::Number(4096)});
    Good.Add(TEXT("texture"), {FValue::Number(0), FValue::Symbol(TEXT("webgpu")), FValue::Number(4096)});
    Good.Add(TEXT("action"), {FValue::Number(0), FValue::Number(1)});
    const TSet<FString> Fine = FindingsOf(Good, Error);
    for (const TCHAR* Expected : {TEXT("mobile=ready"), TEXT("console=ready"), TEXT("xr=ready"), TEXT("webgpu=ready")})
    {
        TestTrue(FString::Printf(TEXT("set-up project: %s"), Expected), Fine.Contains(Expected));
    }

    // The editor's own project and level, read and judged end to end.
    if (UWorld* World = McpHandlerUtils::GetEditorWorld())
    {
        FString Message;
        const TSharedPtr<FJsonObject> Result = McpShipReadiness::Audit(World, {TEXT("mobile"), TEXT("console"), TEXT("xr"), TEXT("webgpu")}, Message, Error);
        TestTrue(TEXT("audit runs: ") + Error, Result.IsValid());
        if (Result.IsValid())
        {
            TestEqual(TEXT("one row per platform"), Result->GetArrayField(TEXT("platforms")).Num(), 4);
            AddInfo(Message);
        }
    }
    return true;
}
#endif
