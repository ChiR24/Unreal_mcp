// Copyright (c) 2025 EngineWire Contributors

#include "Platform/McpPlatform.h"
#include "Xr/McpXr.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlatformTest, "EngineWire.Infra.Platform", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool McpPfTestHas(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field, const TCHAR* Check)
{
	for (const TSharedPtr<FJsonValue>& Each : Result->GetArrayField(Field))
	{
		if (Each->AsObject()->GetStringField(TEXT("check")) == Check)
		{
			return true;
		}
	}
	return false;
}
} // namespace

bool FMcpPlatformTest::RunTest(const FString& Parameters)
{
	bool bTarget = false;
	const TArray<McpPlatform::FShaderTarget> Own = McpPlatform::ShaderTargets(FPlatformProperties::IniPlatformName(), bTarget);
	TestTrue(TEXT("the running platform has a target platform"), bTarget);
	TestTrue(TEXT("and targets a shader platform"), Own.ContainsByPredicate([](const McpPlatform::FShaderTarget& Each) { return Each.bTargeted; }));
	TestTrue(TEXT("no shader platforms for an unknown platform"), McpPlatform::ShaderTargets(TEXT("NoSuchPlatform_Pf"), bTarget).IsEmpty());

	McpPlatform::FFacts Facts;
	Facts.Platform = TEXT("Android");
	McpPlatform::FShaderTarget Mobile;
	Mobile.Name = TEXT("VULKAN_ES3_1_ANDROID");
	Mobile.bTargeted = true;
	Mobile.bCanCompile = true;
	Mobile.bMobile = true;
	Facts.Targets = {Mobile};
	Facts.Settings = {{TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("1")}, {TEXT("r.Shadow.Virtual.Enable"), TEXT("True")}, {TEXT("r.AllowStaticLighting"), TEXT("True")}};
	Facts.NaniteMeshes = {TEXT("/Game/Rock.Rock")};
	McpPlatform::FCompiled Failed;
	Failed.Material = TEXT("/Game/M_Water.M_Water");
	Failed.Target = Mobile.Name;
	Failed.bFinished = true;
	Failed.Errors = {TEXT("Too many samplers")};
	Facts.Materials = {Failed};
	TSharedPtr<FJsonObject> Result = McpPlatform::Verify(Facts);
	TestEqual(TEXT("problems"), Result->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	TestTrue(TEXT("Lumen without built lighting"), McpPfTestHas(Result, TEXT("problems"), TEXT("lumen_unsupported")));
	TestTrue(TEXT("a material failing on mobile"), McpPfTestHas(Result, TEXT("problems"), TEXT("material_compile_error")));
	TestTrue(TEXT("no support installed"), McpPfTestHas(Result, TEXT("notes"), TEXT("no_platform_support")));
	TestTrue(TEXT("virtual shadows fall back"), McpPfTestHas(Result, TEXT("notes"), TEXT("virtual_shadows_unsupported")));
	TestTrue(TEXT("Nanite falls back"), McpPfTestHas(Result, TEXT("notes"), TEXT("nanite_fallback")));
	Facts.bBuiltLighting = true;
	Facts.Materials.Reset();
	Result = McpPlatform::Verify(Facts);
	TestTrue(TEXT("built lighting carries a Lumen project"), McpPfTestHas(Result, TEXT("notes"), TEXT("lumen_uses_built_lighting")));
	TestEqual(TEXT("then nothing is a problem"), Result->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	McpPlatform::FCompiled Late;
	Late.Material = TEXT("/Game/M_Sky.M_Sky");
	Late.Target = Mobile.Name;
	Facts.Materials = {Late};
	Result = McpPlatform::Verify(Facts);
	TestTrue(TEXT("a material the time ran out on is named"), McpPfTestHas(Result, TEXT("notes"), TEXT("material_timed_out")));
	TestEqual(TEXT("and proves nothing"), Result->GetStringField(TEXT("verdict")), FString(TEXT("not_compiled")));
	Facts.Materials.Reset();
	Facts.Targets[0].bTargeted = false;
	TestTrue(TEXT("nothing targeted"), McpPfTestHas(McpPlatform::Verify(Facts), TEXT("problems"), TEXT("no_targeted_shader_platform")));

	McpXr::FFacts Xr;
	Xr.Platform = TEXT("Windows");
	Xr.bOneInstancedStereo = true;
	Xr.bPawnFound = true;
	Xr.Pawn = TEXT("/Game/BP_Pawn.BP_Pawn_C");
	Xr.Cameras = 1;
	Xr.UnlockedCameras = {TEXT("Camera")};
	Xr.Settings = {{TEXT("vr.InstancedStereo"), TEXT("False")}, {TEXT("r.DefaultFeature.MotionBlur"), TEXT("True")}, {TEXT("r.AntiAliasingMethod"), TEXT("4")}};
	Result = McpXr::Verify(Xr);
	for (const TCHAR* Check : {TEXT("no_xr_runtime"), TEXT("stereo_two_passes"), TEXT("motion_blur_on"), TEXT("camera_not_locked_to_hmd")})
	{
		TestTrue(Check, McpPfTestHas(Result, TEXT("problems"), Check));
	}
	Xr.ScreenSpaceUi = {TEXT("/Game/UI/BP_Hud: EventGraph calls AddToViewport")};
	TestTrue(TEXT("a viewport widget is not in the headset"), McpPfTestHas(McpXr::Verify(Xr), TEXT("problems"), TEXT("screen_space_ui")));
	Xr.ScreenSpaceUi.Reset();
	Result = McpXr::Verify(Xr);
	TestTrue(TEXT("TSR blurs in a headset"), McpPfTestHas(Result, TEXT("notes"), TEXT("temporal_anti_aliasing")));
	TestEqual(TEXT("a 90 Hz frame"), Result->GetNumberField(TEXT("frameBudgetMs")), 11.11);
	Xr.Runtimes = {TEXT("OpenXRHMD")};
	Xr.UnlockedCameras.Reset();
	Xr.Settings = {{TEXT("vr.InstancedStereo"), TEXT("True")}, {TEXT("r.DefaultFeature.MotionBlur"), TEXT("False")}, {TEXT("r.AntiAliasingMethod"), TEXT("3")}, {TEXT("r.ForwardShading"), TEXT("True")}};
	Result = McpXr::Verify(Xr);
	TestEqual(TEXT("the XR template's choices pass"), Result->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestFalse(TEXT("forward shading"), McpPfTestHas(Result, TEXT("notes"), TEXT("deferred_shading")));
	return true;
}
#endif
