// Copyright (c) 2025 EngineWire Contributors
//
// The upscaling setup as the engine holds it: console variables for what runs now, the renderer settings for the
// project's default, the vendors' plugins by the variables they register (NVIDIA DLSS, AMD FSR 4, 3 or 2, Intel
// XeSS; none is linked, so a project without them builds), and the level's primitives whose materials move vertices
// with World Position Offset.

#include "Upscale/McpUpscale.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/RendererSettings.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "RHI.h"
#include "UObject/UnrealType.h"

namespace McpUpscale
{
namespace
{
IConsoleVariable* Var(const TCHAR* Name)
{
	return IConsoleManager::Get().FindConsoleVariable(Name);
}

double Number(const TCHAR* Name, double Default)
{
	const IConsoleVariable* Found = Var(Name);
	return Found ? Found->GetFloat() : Default;
}

int32 Whole(const TCHAR* Name, int32 Default)
{
	const IConsoleVariable* Found = Var(Name);
	return Found ? Found->GetInt() : Default;
}

struct FVendorSpec
{
	const TCHAR* Name;
	TArray<const TCHAR*> Plugins;
	// Newest first: the first enable variable found is the plugin's, its quality variable beside it.
	TArray<TPair<const TCHAR*, const TCHAR*>> Vars;
};

const TArray<FVendorSpec>& Specs()
{
	static const TArray<FVendorSpec> Out = {
		{TEXT("DLSS"), {TEXT("DLSS")}, {{TEXT("r.NGX.DLSS.Enable"), TEXT("")}}},
		{TEXT("FSR"), {TEXT("FSR4"), TEXT("FSR3"), TEXT("FSR2")}, {{TEXT("r.FidelityFX.FSR4.Enabled"), TEXT("r.FidelityFX.FSR4.QualityMode")},
			{TEXT("r.FidelityFX.FSR3.Enabled"), TEXT("r.FidelityFX.FSR3.QualityMode")}, {TEXT("r.FidelityFX.FSR2.Enabled"), TEXT("r.FidelityFX.FSR2.QualityMode")}}},
		{TEXT("XeSS"), {TEXT("XeSS")}, {{TEXT("r.XeSS.Enabled"), TEXT("r.XeSS.Quality")}}},
	};
	return Out;
}
} // namespace

bool SetVar(const TCHAR* Name, const FString& Value)
{
	IConsoleVariable* Found = Var(Name);
	if (!Found)
	{
		return false;
	}
	// A variable set from the console or a device profile outranks code; set at its own rank so the change takes.
	const uint32 Held = static_cast<uint32>(Found->GetFlags()) & ECVF_SetByMask;
	Found->Set(*Value, static_cast<EConsoleVariableFlags>(FMath::Max<uint32>(Held, ECVF_SetByCode)));
	return Found->GetString() == Value || FMath::IsNearlyEqual(Found->GetFloat(), FCString::Atof(*Value), 1e-3f);
}

FFacts ReadFacts(UWorld* World, const FIntPoint& Output)
{
	FFacts Out;
	Out.Output = Output;
	Out.Method = Whole(TEXT("r.AntiAliasingMethod"), MethodTsr);
	Out.MsaaCount = Whole(TEXT("r.MSAACount"), 4);
	Out.bForwardShading = Whole(TEXT("r.ForwardShading"), 0) != 0;
	const double Asked = Number(TEXT("r.ScreenPercentage"), 0.0);
	Out.bScreenPercentageAuto = Asked <= 0.0 && Whole(TEXT("r.ScreenPercentage.Default.Desktop.Mode"), 0) != 0;
	Out.ScreenPercentage = Asked > 0.0 ? Asked : Number(TEXT("r.ScreenPercentage.Default"), 100.0);
	Out.HistoryPercentage = Number(TEXT("r.TSR.History.ScreenPercentage"), 100.0);
	Out.DynamicResMode = Whole(TEXT("r.DynamicRes.OperationMode"), 0);
	Out.DynamicResMin = Number(TEXT("r.DynamicRes.MinScreenPercentage"), 50.0);
	Out.DynamicResMax = Number(TEXT("r.DynamicRes.MaxScreenPercentage"), 100.0);
	Out.VertexVelocity = Whole(TEXT("r.Velocity.EnableVertexDeformation"), 2);
	Out.VelocityPass = Whole(TEXT("r.VelocityOutputPass"), 0);
	if (const URendererSettings* Settings = GetDefault<URendererSettings>())
	{
		Out.ProjectMethod = static_cast<int32>(Settings->DefaultFeatureAntiAliasing.GetValue());
	}
	for (const FVendorSpec& Spec : Specs())
	{
		FVendor& Vendor = Out.Vendors.AddDefaulted_GetRef();
		Vendor.Name = Spec.Name;
		for (const TPair<const TCHAR*, const TCHAR*>& Pair : Spec.Vars)
		{
			if (const IConsoleVariable* Enable = Var(Pair.Key))
			{
				Vendor.EnableVar = Pair.Key;
				Vendor.QualityVar = Var(Pair.Value) ? Pair.Value : TEXT("");
				Vendor.bPresent = true;
				Vendor.bEnabled = Enable->GetInt() != 0;
				break;
			}
		}
		for (const TCHAR* Plugin : Spec.Plugins)
		{
			const TSharedPtr<IPlugin> Found = IPluginManager::Get().FindPlugin(Plugin);
			Vendor.bPluginEnabled |= Found.IsValid() && Found->IsEnabled();
		}
	}
	// The iterator reads the world as it is built: a null world is checked before it, not by it.
	if (World)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TArray<UPrimitiveComponent*> Primitives;
			It->GetComponents(Primitives);
			for (const UPrimitiveComponent* Primitive : Primitives)
			{
				// A mesh with World Position Offset evaluation turned off (a flag on static and skinned meshes in newer
				// engines, read by name) moves no vertices whatever its materials say.
				const FBoolProperty* Evaluate = FindFProperty<FBoolProperty>(Primitive->GetClass(), TEXT("bEvaluateWorldPositionOffset"));
				if (!Primitive->IsVisible() || (Evaluate && !Evaluate->GetPropertyValue_InContainer(Primitive)))
				{
					continue;
				}
				TArray<UMaterialInterface*> Used;
				Primitive->GetUsedMaterials(Used);
				const bool bWpo = Used.ContainsByPredicate([](UMaterialInterface* Each)
				{
					// The compiled material says whether its shaders offset positions, an instance's static switches
					// included; the base material's pin is read only when nothing is compiled yet.
					const FMaterialResource* Resource = Each ? MCP_GET_MATERIAL_RESOURCE(Each) : nullptr;
					if (Resource && Resource->GetGameThreadShaderMap())
					{
						return MCP_MATERIAL_USES_WPO_GAME_THREAD(Resource);
					}
					const UMaterial* Base = Each ? Each->GetMaterial() : nullptr;
					#if MCP_HAS_MATERIAL_IS_PROPERTY_CONNECTED
					return Base && Base->IsPropertyConnected(MP_WorldPositionOffset);
	#else
					return Base && MCP_GET_MATERIAL_INPUT(Base, WorldPositionOffset).IsConnected();
	#endif
				});
				if (bWpo)
				{
					++Out.WpoPrimitives;
					Out.WpoAt.AddUnique(It->GetActorLabel());
				}
			}
		}
	}
	return Out;
}
} // namespace McpUpscale
