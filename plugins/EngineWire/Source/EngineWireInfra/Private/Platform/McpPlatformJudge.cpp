// Copyright (c) 2025 EngineWire Contributors
//
// A platform's facts turned into problems and notes.

#include "Platform/McpPlatform.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpPlatform
{
namespace
{
struct FPfFinding
{
	const TCHAR* Check;
	bool bProblem;
	const TCHAR* Text;
};

const FPfFinding PfTexts[] = {
	{TEXT("no_targeted_shader_platform"), true, TEXT("The project builds for none of the platform's shader platforms: the cook has nothing to compile for it.")},
	{TEXT("sdk_not_installed"), true, TEXT("The platform's SDK is not installed on this machine: it cannot be packaged from here (sdkDocs says how to install it).")},
	{TEXT("material_compile_error"), true, TEXT("Materials that fail to compile for a targeted shader platform: the cook fails them and the game draws the default material.")},
	{TEXT("lumen_forward_shading"), true, TEXT("Lumen is set but the platform renders desktop shader platforms with forward shading (r.ForwardShading), which Lumen does not run in: no Lumen lighting or reflections there.")},
	{TEXT("lumen_unsupported"), true, TEXT("Lumen is the platform's global illumination but a targeted shader platform cannot run it, and the level has no built lighting: the scene renders with no indirect light there.")},
	{TEXT("no_platform_support"), false, TEXT("This editor has no target platform for it (its platform support is not installed): the shader platforms come from its preview platforms and it cannot be packaged from here.")},
	{TEXT("shader_format_missing"), false, TEXT("Targeted shader platforms whose shader compiler this editor does not have: their materials were not compiled here.")},
	{TEXT("material_timed_out"), false, TEXT("Materials still compiling when the time ran out: not judged (raise timeoutSeconds).")},
	{TEXT("lumen_uses_built_lighting"), false, TEXT("Lumen is the platform's global illumination but a targeted shader platform cannot run it: it falls back to the level's built lighting there.")},
	{TEXT("lumen_reflections_unsupported"), false, TEXT("Lumen reflections are set but a targeted shader platform cannot run them: reflections fall back to reflection captures there.")},
	{TEXT("virtual_shadows_unsupported"), false, TEXT("Virtual shadow maps are on but a targeted shader platform has none: shadows fall back to shadow maps there.")},
	{TEXT("ray_tracing_unsupported"), false, TEXT("Ray tracing is on but a targeted shader platform cannot ray trace: its ray traced effects are off there.")},
	{TEXT("mobile_deferred"), false, TEXT("Mobile shader platforms render with the mobile deferred path (r.Mobile.ShadingPath 1): more lights for more memory bandwidth, and no MSAA.")},
	{TEXT("nanite_fallback"), false, TEXT("The level's Nanite meshes draw their fallback meshes where a targeted shader platform has no Nanite (or the platform turns it off): naniteFallbackTriangles is what is drawn instead.")},
};

// A setting as a number: ini lines hold numbers or, for bool settings, True and False. Unset: -1.
int32 PfValue(const FFacts& Facts, const TCHAR* Variable)
{
	const FString* Value = Facts.Settings.Find(Variable);
	return !Value || Value->IsEmpty() ? -1 : Value->IsNumeric() ? FCString::Atoi(**Value) : Value->ToBool() ? 1 : 0;
}

bool PfOn(const FFacts& Facts, const TCHAR* Variable)
{
	return PfValue(Facts, Variable) > 0;
}

bool PfIs(const FFacts& Facts, const TCHAR* Variable, int32 Want)
{
	return PfValue(Facts, Variable) == Want;
}
} // namespace

TSharedPtr<FJsonObject> Verify(const FFacts& Facts)
{
	TMap<FString, TArray<FString>> At;
	auto Add = [&At](const TCHAR* Check, const FString& Where) { At.FindOrAdd(Check).AddUnique(Where); };
	TArray<TSharedPtr<FJsonValue>> Targets;
	bool bAnyTargeted = false, bAnyCompilable = false;
	for (const FShaderTarget& Each : Facts.Targets)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("name"), Each.Name.IsEmpty() ? Each.Format : Each.Name);
		Row->SetStringField(TEXT("format"), Each.Format);
		Row->SetStringField(TEXT("featureLevel"), Each.FeatureLevel);
		Row->SetBoolField(TEXT("targeted"), Each.bTargeted);
		Row->SetBoolField(TEXT("canCompile"), Each.bCanCompile);
		Row->SetBoolField(TEXT("mobile"), Each.bMobile);
		Row->SetBoolField(TEXT("nanite"), Each.bNanite);
		Row->SetBoolField(TEXT("lumen"), Each.bLumen);
		Row->SetBoolField(TEXT("virtualShadows"), Each.bVirtualShadows);
		Row->SetBoolField(TEXT("rayTracing"), Each.bRayTracing);
		Targets.Add(MakeShared<FJsonValueObject>(Row));
		if (!Each.bTargeted)
		{
			continue;
		}
		bAnyTargeted = true;
		const FString Name = Row->GetStringField(TEXT("name"));
		if (!Each.bCanCompile)
		{
			Add(TEXT("shader_format_missing"), Name);
		}
		bAnyCompilable |= Each.bCanCompile;
		if (PfIs(Facts, TEXT("r.DynamicGlobalIlluminationMethod"), 1) && !Each.bLumen)
		{
			Add(Facts.bBuiltLighting && PfOn(Facts, TEXT("r.AllowStaticLighting")) ? TEXT("lumen_uses_built_lighting") : TEXT("lumen_unsupported"), Name);
		}
		if (PfIs(Facts, TEXT("r.ReflectionMethod"), 1) && !Each.bLumen)
		{
			Add(TEXT("lumen_reflections_unsupported"), Name);
		}
		if (PfOn(Facts, TEXT("r.Shadow.Virtual.Enable")) && !Each.bVirtualShadows)
		{
			Add(TEXT("virtual_shadows_unsupported"), Name);
		}
		// The shading path each target renders with: forward on desktop rules Lumen out; deferred on mobile is noted.
		const bool bLumenSet = PfIs(Facts, TEXT("r.DynamicGlobalIlluminationMethod"), 1) || PfIs(Facts, TEXT("r.ReflectionMethod"), 1);
		if (!Each.bMobile && Each.bLumen && bLumenSet && PfOn(Facts, TEXT("r.ForwardShading")))
		{
			Add(TEXT("lumen_forward_shading"), Name);
		}
		if (Each.bMobile && PfIs(Facts, TEXT("r.Mobile.ShadingPath"), 1))
		{
			Add(TEXT("mobile_deferred"), Name);
		}
		if (PfOn(Facts, TEXT("r.RayTracing")) && !Each.bRayTracing)
		{
			Add(TEXT("ray_tracing_unsupported"), Name);
		}
		if (!Facts.NaniteMeshes.IsEmpty() && (!Each.bNanite || PfIs(Facts, TEXT("r.Nanite.ProjectEnabled"), 0)))
		{
			for (const FString& Mesh : Facts.NaniteMeshes)
			{
				Add(TEXT("nanite_fallback"), Mesh);
			}
		}
	}
	if (!bAnyTargeted)
	{
		Add(TEXT("no_targeted_shader_platform"), Facts.Platform);
	}
	if (Facts.bTargetPlatform && !Facts.bSdkInstalled)
	{
		Add(TEXT("sdk_not_installed"), Facts.Platform);
	}
	if (!Facts.bTargetPlatform)
	{
		Add(TEXT("no_platform_support"), Facts.Platform);
	}
	TArray<TSharedPtr<FJsonValue>> Materials;
	for (const FCompiled& Each : Facts.Materials)
	{
		if (!Each.bFinished)
		{
			Add(TEXT("material_timed_out"), FString::Printf(TEXT("%s @ %s"), *Each.Material, *Each.Target));
		}
		else if (!Each.Errors.IsEmpty())
		{
			Add(TEXT("material_compile_error"), FString::Printf(TEXT("%s @ %s: %s"), *Each.Material, *Each.Target, *Each.Errors[0]));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("material"), Each.Material);
		Row->SetStringField(TEXT("shaderPlatform"), Each.Target);
		Row->SetStringField(TEXT("status"), !Each.bFinished ? TEXT("timed_out") : Each.Errors.IsEmpty() ? TEXT("compiled") : TEXT("failed"));
		TArray<TSharedPtr<FJsonValue>> Errors;
		for (const FString& Error : Each.Errors)
		{
			Errors.Add(MakeShared<FJsonValueString>(Error));
		}
		Row->SetArrayField(TEXT("errors"), Errors);
		if (Each.bFinished && Each.Errors.IsEmpty())
		{
			Row->SetNumberField(TEXT("samplers"), Each.Samplers);
			Row->SetNumberField(TEXT("pixelTextureSamples"), Each.PixelSamples);
			Row->SetNumberField(TEXT("vertexTextureSamples"), Each.VertexSamples);
			Row->SetNumberField(TEXT("pixelInstructions"), Each.PixelInstructions);
		}
		Materials.Add(MakeShared<FJsonValueObject>(Row));
	}
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	for (const FPfFinding& Each : PfTexts)
	{
		const TArray<FString>* Places = At.Find(Each.Check);
		if (Places)
		{
			McpFindings::Finding(Each.bProblem ? Problems : Notes, Each.Check, Places->Num(), Each.Text, *Places);
		}
	}
	const TSharedPtr<FJsonObject> Settings = MakeShared<FJsonObject>();
	for (const TPair<FString, FString>& Each : Facts.Settings)
	{
		Settings->SetStringField(Each.Key, Each.Value);
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	// Materials were asked for but no targeted shader platform could compile them here: nothing was proven, which is
	// not ok (it answered ok with nothing compiled).
	// Nor are materials the time ran out on.
	const bool bNothingCompiled = (Facts.bMaterialsChecked && bAnyTargeted && !bAnyCompilable) || At.Contains(TEXT("material_timed_out"));
	Out->SetStringField(TEXT("verdict"), !Problems.IsEmpty() ? TEXT("problems") : bNothingCompiled ? TEXT("not_compiled") : TEXT("ok"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("platform"), Facts.Platform);
	Out->SetBoolField(TEXT("targetPlatform"), Facts.bTargetPlatform);
	Out->SetBoolField(TEXT("sdkInstalled"), Facts.bSdkInstalled);
	if (!Facts.SdkDocs.IsEmpty())
	{
		Out->SetStringField(TEXT("sdkDocs"), Facts.SdkDocs);
	}
	Out->SetArrayField(TEXT("shaderPlatforms"), Targets);
	Out->SetObjectField(TEXT("settings"), Settings);
	const TSharedPtr<FJsonObject> Sources = MakeShared<FJsonObject>();
	for (const TPair<FString, FString>& Each : Facts.SettingSources)
	{
		Sources->SetStringField(Each.Key, Each.Value);
	}
	Out->SetObjectField(TEXT("settingSources"), Sources);
	Out->SetStringField(TEXT("deviceProfile"), Facts.bDeviceProfileFound ? Facts.DeviceProfile : FString());
	Out->SetBoolField(TEXT("builtLighting"), Facts.bBuiltLighting);
	Out->SetNumberField(TEXT("naniteMeshes"), Facts.NaniteMeshes.Num());
	Out->SetNumberField(TEXT("naniteFallbackTriangles"), Facts.NaniteFallbackTriangles);
	Out->SetBoolField(TEXT("materialsChecked"), Facts.bMaterialsChecked);
	Out->SetArrayField(TEXT("materials"), Materials);
	return Out;
}
} // namespace McpPlatform
