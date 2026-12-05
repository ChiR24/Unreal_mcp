// Copyright (c) 2025 EngineWire Contributors

#include "Upscale/McpUpscale.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpUpscaleTest, "EngineWire.Rendering.Upscaler", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool UpHas(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field, const TCHAR* Check)
{
	for (const TSharedPtr<FJsonValue>& Row : Result->GetArrayField(Field))
	{
		if (Row->AsObject()->GetStringField(TEXT("check")) == Check)
		{
			return true;
		}
	}
	return false;
}

McpUpscale::FVendor UpVendor(const TCHAR* Name, bool bEnabled)
{
	McpUpscale::FVendor Out;
	Out.Name = Name;
	Out.bPresent = Out.bPluginEnabled = true;
	Out.bEnabled = bEnabled;
	return Out;
}
} // namespace

bool FMcpUpscaleTest::RunTest(const FString& Parameters)
{
	McpUpscale::FFacts Clean;
	Clean.Output = FIntPoint(3840, 2160);
	Clean.ScreenPercentage = 50.0;
	TSharedPtr<FJsonObject> Result = McpUpscale::Verify(Clean);
	TestEqual(TEXT("TSR at 50% is sound"), Result->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("4K at 50% renders 1080p"), static_cast<int32>(Result->GetArrayField(TEXT("inputResolution"))[1]->AsNumber()), 1080);

	McpUpscale::FFacts Spatial = Clean;
	Spatial.Method = McpUpscale::MethodFxaa;
	TestTrue(TEXT("FXAA at 50% only stretches"), UpHas(McpUpscale::Verify(Spatial), TEXT("problems"), TEXT("spatial_upscale")));

	McpUpscale::FFacts Two = Clean;
	Two.Vendors = {UpVendor(TEXT("DLSS"), true), UpVendor(TEXT("FSR"), true), UpVendor(TEXT("XeSS"), false)};
	Result = McpUpscale::Verify(Two);
	TestTrue(TEXT("two vendors at once"), UpHas(Result, TEXT("problems"), TEXT("multiple_upscalers")));
	TestTrue(TEXT("the third present but off"), UpHas(Result, TEXT("notes"), TEXT("vendor_installed_unused")));

	McpUpscale::FFacts NoPass = Clean;
	NoPass.Method = McpUpscale::MethodNone;
	NoPass.Vendors = {UpVendor(TEXT("DLSS"), true)};
	Result = McpUpscale::Verify(NoPass);
	TestTrue(TEXT("a vendor with no temporal pass"), UpHas(Result, TEXT("problems"), TEXT("vendor_without_temporal")));
	TestFalse(TEXT("its low resolution is the vendor's, not a stretch"), UpHas(Result, TEXT("problems"), TEXT("spatial_upscale")));

	McpUpscale::FFacts Wpo = Clean;
	Wpo.WpoPrimitives = 3;
	Wpo.VertexVelocity = 2;
	Wpo.VelocityPass = 2;
	TestTrue(TEXT("Auto velocity is off when written after the base pass"), UpHas(McpUpscale::Verify(Wpo), TEXT("problems"), TEXT("wpo_without_velocity")));
	Wpo.VelocityPass = 0;
	TestFalse(TEXT("and on otherwise"), UpHas(McpUpscale::Verify(Wpo), TEXT("problems"), TEXT("wpo_without_velocity")));

	McpUpscale::FFacts Msaa = Clean;
	Msaa.Method = McpUpscale::MethodMsaa;
	Msaa.ScreenPercentage = 100.0;
	TestTrue(TEXT("MSAA on deferred"), UpHas(McpUpscale::Verify(Msaa), TEXT("problems"), TEXT("msaa_deferred")));
	Msaa.bForwardShading = true;
	TestEqual(TEXT("MSAA on forward is sound"), McpUpscale::Verify(Msaa)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	McpUpscale::FFacts Low = Clean;
	Low.ScreenPercentage = 40.0;
	TestTrue(TEXT("TSR under its range"), UpHas(McpUpscale::Verify(Low), TEXT("notes"), TEXT("below_tsr_range")));
	Low.DynamicResMode = 1;
	Low.DynamicResMin = 90.0;
	Low.DynamicResMax = 60.0;
	TestTrue(TEXT("an upside-down dynamic range"), UpHas(McpUpscale::Verify(Low), TEXT("problems"), TEXT("dynamic_resolution_range")));

	TestEqual(TEXT("quality is 1.5x"), McpUpscale::ModePercentage(TEXT("tsr"), TEXT("quality")), 66.7);
	TestEqual(TEXT("XeSS quality is 1.7x"), McpUpscale::ModePercentage(TEXT("xess"), TEXT("quality")), 58.8);
	TestEqual(TEXT("an unknown mode"), McpUpscale::ModePercentage(TEXT("tsr"), TEXT("sharp")), -1.0);
	TestEqual(TEXT("FSR balanced"), McpUpscale::VendorQuality(TEXT("fsr"), TEXT("balanced")), 2);
	TestEqual(TEXT("XeSS native"), McpUpscale::VendorQuality(TEXT("xess"), TEXT("native")), 6);
	return true;
}
#endif
