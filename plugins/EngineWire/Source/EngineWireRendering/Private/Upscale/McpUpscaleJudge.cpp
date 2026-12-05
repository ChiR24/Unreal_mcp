// Copyright (c) 2025 EngineWire Contributors
//
// The checks on an upscaling setup, from what was read. TSR is built for inputs from 50% of the display up (its
// documented range); the vendors' quality modes go down to a third. A temporal upscaler rebuilds detail from earlier
// frames by their motion vectors, so what moves without writing velocity (World Position Offset with vertex velocity
// off) smears; a vendor upscaler replaces the engine's temporal pass and does nothing where there is none.

#include "Upscale/McpUpscale.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpUpscale
{
FString MethodName(int32 Method)
{
	switch (Method)
	{
	case MethodNone: return TEXT("none");
	case MethodFxaa: return TEXT("fxaa");
	case MethodTaa: return TEXT("taa");
	case MethodMsaa: return TEXT("msaa");
	case MethodTsr: return TEXT("tsr");
	default: return FString::Printf(TEXT("method_%d"), Method);
	}
}

bool VertexVelocityOn(const FFacts& Facts)
{
	return Facts.VertexVelocity == 1 || (Facts.VertexVelocity == 2 && Facts.VelocityPass != 2);
}

double ModePercentage(const FString& Upscaler, const FString& Mode)
{
	// XeSS 1.3 names its modes by ratios of its own (Quality 1.7x, Balanced 2.0x, Performance 2.3x); the others share
	// DLSS's (Quality 1.5x, Balanced 1.72x, Performance 2x, Ultra Performance 3x), with FSR 1's Ultra Quality at 1.3x.
	const bool bXeSS = Upscaler == TEXT("xess");
	const TMap<FString, double> Modes = bXeSS
		? TMap<FString, double>{{TEXT("native"), 100.0}, {TEXT("ultra_quality"), 66.7}, {TEXT("quality"), 58.8}, {TEXT("balanced"), 50.0}, {TEXT("performance"), 43.5}, {TEXT("ultra_performance"), 33.3}}
		: TMap<FString, double>{{TEXT("native"), 100.0}, {TEXT("ultra_quality"), 77.0}, {TEXT("quality"), 66.7}, {TEXT("balanced"), 58.0}, {TEXT("performance"), 50.0}, {TEXT("ultra_performance"), 33.3}};
	const double* Found = Modes.Find(Mode);
	return Found ? *Found : -1.0;
}

int32 VendorQuality(const FString& Vendor, const FString& Mode)
{
	// FSR's QualityMode: 0 Native AA, 1 Quality, 2 Balanced, 3 Performance, 4 Ultra Performance. XeSS's Quality:
	// 0 Ultra Performance up to 4 Ultra Quality, 6 Native AA.
	const TArray<FString> Fsr = {TEXT("native"), TEXT("quality"), TEXT("balanced"), TEXT("performance"), TEXT("ultra_performance")};
	const TArray<FString> XeSS = {TEXT("ultra_performance"), TEXT("performance"), TEXT("balanced"), TEXT("quality"), TEXT("ultra_quality")};
	if (Vendor == TEXT("fsr"))
	{
		return Fsr.IndexOfByKey(Mode);
	}
	if (Vendor == TEXT("xess"))
	{
		return Mode == TEXT("native") ? 6 : XeSS.IndexOfByKey(Mode);
	}
	return -1;
}

TSharedPtr<FJsonObject> Verify(const FFacts& Facts)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	TArray<FString> Active, Present, Stalled;
	for (const FVendor& Vendor : Facts.Vendors)
	{
		if (Vendor.bPluginEnabled && !Vendor.bPresent)
		{
			Stalled.Add(Vendor.Name);
		}
		if (Vendor.bPresent)
		{
			(Vendor.bEnabled ? Active : Present).Add(Vendor.Name);
		}
	}
	const FString FirstActive = Active.IsEmpty() ? FString() : Active[0];
	const bool bTemporal = Facts.Method == MethodTaa || Facts.Method == MethodTsr;
	const FString Method = MethodName(Facts.Method);
	McpFindings::Finding(Problems, TEXT("multiple_upscalers"), Active.Num() > 1 ? Active.Num() : 0,
		FString::Printf(TEXT("%s are all on; one temporal upscaler runs a frame, and which is not settled: turn all but one off."), *FString::Join(Active, TEXT(", "))), Active);
	McpFindings::Finding(Problems, TEXT("vendor_without_temporal"), !Active.IsEmpty() && !bTemporal ? 1 : 0,
		FString::Printf(TEXT("%s replaces the engine's temporal upscaler, and the anti-aliasing method is %s: it does nothing. Set r.AntiAliasingMethod to TSR (4)."), *FirstActive, *Method));
	McpFindings::Finding(Problems, TEXT("spatial_upscale"), Facts.ScreenPercentage < 99.5 && !bTemporal && Active.IsEmpty() ? 1 : 0,
		FString::Printf(TEXT("Rendering at %.0f%% with %s: the image is stretched to the display with no temporal reconstruction, blurred and aliased. Use TSR, or a vendor upscaler."), Facts.ScreenPercentage, *Method));
	McpFindings::Finding(Problems, TEXT("msaa_deferred"), Facts.Method == MethodMsaa && !Facts.bForwardShading ? 1 : 0,
		TEXT("MSAA runs only with forward shading (r.ForwardShading 1); on the deferred renderer the frame is not anti-aliased."));
	McpFindings::Finding(Problems, TEXT("wpo_without_velocity"), bTemporal && !VertexVelocityOn(Facts) ? Facts.WpoPrimitives : 0,
		FString::Printf(TEXT("%d primitives move their vertices with World Position Offset and write no velocity for it (r.Velocity.EnableVertexDeformation %d, r.VelocityOutputPass %d): %s smears them. Set r.Velocity.EnableVertexDeformation 1."),
			Facts.WpoPrimitives, Facts.VertexVelocity, Facts.VelocityPass, *Method), Facts.WpoAt);
	McpFindings::Finding(Problems, TEXT("dynamic_resolution_range"), Facts.DynamicResMode > 0 && Facts.DynamicResMin > Facts.DynamicResMax ? 1 : 0,
		FString::Printf(TEXT("Dynamic resolution's lowest screen percentage (%.0f) is above its highest (%.0f)."), Facts.DynamicResMin, Facts.DynamicResMax));
	McpFindings::Finding(Problems, TEXT("screen_percentage_too_low"), Facts.ScreenPercentage < 25.0 ? 1 : 0,
		FString::Printf(TEXT("%.0f%% of the display is under a quarter of its width; no upscaler's modes go below a third."), Facts.ScreenPercentage));

	McpFindings::Finding(Notes, TEXT("below_tsr_range"), Facts.Method == MethodTsr && Active.IsEmpty() && Facts.ScreenPercentage >= 25.0 && Facts.ScreenPercentage < 49.5 ? 1 : 0,
		FString::Printf(TEXT("TSR is built for inputs from 50%% of the display; at %.0f%% it rebuilds more than it sees. A vendor upscaler's ultra performance mode, or a higher r.TSR.History.ScreenPercentage, holds up better."), Facts.ScreenPercentage));
	McpFindings::Finding(Notes, TEXT("vendor_installed_unused"), Present.Num(), FString::Printf(TEXT("%s present but off."), *FString::Join(Present, TEXT(", "))), Present);
	McpFindings::Finding(Notes, TEXT("vendor_not_running"), Stalled.Num(),
		FString::Printf(TEXT("%s: plugin enabled but not running (no console variables registered: an RHI or GPU it does not support here)."), *FString::Join(Stalled, TEXT(", "))), Stalled);
	McpFindings::Finding(Notes, TEXT("project_default_differs"), Facts.ProjectMethod >= 0 && Facts.ProjectMethod != Facts.Method ? 1 : 0,
		FString::Printf(TEXT("The editor runs %s; the project's default (Project Settings > Rendering) is %s, which a packaged game starts with."), *Method, *MethodName(Facts.ProjectMethod)));
	McpFindings::Finding(Notes, TEXT("automatic_screen_percentage"), Facts.bScreenPercentageAuto ? 1 : 0,
		TEXT("The screen percentage follows the display resolution (r.ScreenPercentage.Default.Desktop.Mode); the value given is the manual default."));
	McpFindings::Finding(Notes, TEXT("fxaa_only"), Facts.Method == MethodFxaa && Facts.ScreenPercentage >= 99.5 ? 1 : 0,
		TEXT("FXAA blurs edges a frame at a time; it neither upscales nor keeps thin detail from shimmering."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("method"), Active.Num() == 1 && bTemporal ? FirstActive.ToLower() : Method);
	Out->SetStringField(TEXT("antiAliasingMethod"), Method);
	Out->SetNumberField(TEXT("screenPercentage"), McpFindings::Round(Facts.ScreenPercentage));
	const FIntPoint Input(FMath::RoundToInt(Facts.Output.X * Facts.ScreenPercentage / 100.0), FMath::RoundToInt(Facts.Output.Y * Facts.ScreenPercentage / 100.0));
	Out->SetArrayField(TEXT("outputResolution"), {MakeShared<FJsonValueNumber>(Facts.Output.X), MakeShared<FJsonValueNumber>(Facts.Output.Y)});
	Out->SetArrayField(TEXT("inputResolution"), {MakeShared<FJsonValueNumber>(Input.X), MakeShared<FJsonValueNumber>(Input.Y)});
	Out->SetBoolField(TEXT("vertexVelocity"), VertexVelocityOn(Facts));
	Out->SetNumberField(TEXT("wpoPrimitives"), Facts.WpoPrimitives);
	TArray<TSharedPtr<FJsonValue>> Vendors;
	for (const FVendor& Vendor : Facts.Vendors)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("name"), Vendor.Name);
		Row->SetBoolField(TEXT("present"), Vendor.bPresent);
		Row->SetBoolField(TEXT("enabled"), Vendor.bEnabled);
		Vendors.Add(MakeShared<FJsonValueObject>(Row));
	}
	Out->SetArrayField(TEXT("vendors"), Vendors);
	return Out;
}
} // namespace McpUpscale
