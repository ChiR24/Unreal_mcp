// Copyright (c) 2025 EngineWire Contributors
//
// verify_platform: the platform's facts, and the level's materials compiled for each targeted shader platform as the
// cook compiles them. A material is cached as an FMaterialResource for that shader platform (not saved, compiled in the
// background on the shader workers) and judged by its compile errors, its sampler use, its estimated texture samples and
// its pixel shaders' instruction counts; the call answers when every compile ends or the time runs out.

#include "Platform/McpPlatform.h"

#include "Components/PrimitiveComponent.h"
#include "Containers/Ticker.h"
#if __has_include("DataDrivenShaderPlatformInfo.h")
#include "DataDrivenShaderPlatformInfo.h"
#else
#include "RHIDefinitions.h" // held the data-driven shader platform info before
#endif
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#if __has_include("RHIStrings.h")
#include "RHIStrings.h"
#else
#include "RHI.h" // held the shader platform strings before
#endif
#include "Shader.h"
#include "UObject/StrongObjectPtr.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpPlatform
{
namespace
{
// A material resource compiled only to be judged: never saved, never forcing a synchronous compile.
class FPfResource final : public FMaterialResource
{
public:
	virtual bool IsPersistent() const override { return false; }
	virtual bool RequiresSynchronousCompilation() const override { return false; }
};

struct FPfJob
{
	TStrongObjectPtr<UMaterialInterface> Material;
	FPfResource* Resource = nullptr;
	int32 Row = INDEX_NONE;
};

struct FPfRun
{
	FFacts Facts;
	TArray<FPfJob> Jobs;
	double Deadline = 0.0;
	bool bDone = false;
	TFunction<void(const FFacts&)> Finish;

	void Read(FPfJob& Job)
	{
		FCompiled& Out = Facts.Materials[Job.Row];
		Out.bFinished = true;
		Out.Errors = Job.Resource->GetCompileErrors();
		if (!Out.Errors.IsEmpty())
		{
			return;
		}
		Out.Samplers = Job.Resource->GetSamplerUsage();
		uint32 Vertex = 0, Pixel = 0;
		Job.Resource->GetEstimatedNumTextureSamples(Vertex, Pixel);
		Out.VertexSamples = Vertex;
		Out.PixelSamples = Pixel;
		if (const FMaterialShaderMap* Map = Job.Resource->GetGameThreadShaderMap())
		{
			TMap<FHashedName, TShaderRef<FShader>> Shaders;
			Map->GetShaderList(Shaders);
			for (const TPair<FHashedName, TShaderRef<FShader>>& Each : Shaders)
			{
				if (Each.Value.IsValid() && Each.Value->GetFrequency() == SF_Pixel)
				{
					Out.PixelInstructions = FMath::Max<int32>(Out.PixelInstructions, Each.Value->GetNumInstructions());
				}
			}
		}
	}

	// Answers once every compile ends or the time runs out. A compile still open then is cancelled, but its resource is
	// freed only when the engine reports it finished: shader jobs already handed to the workers (and their preparation
	// tasks) keep reading the FMaterial after the cancel, so freeing it at once crashes them.
	bool Tick()
	{
		bool bOpen = false;
		for (FPfJob& Job : Jobs)
		{
			if (!bDone && Job.Resource && !Facts.Materials[Job.Row].bFinished)
			{
				if (Job.Resource->IsCompilationFinished())
				{
					Read(Job);
				}
				else
				{
					bOpen = true;
				}
			}
		}
		if (!bDone && (!bOpen || FPlatformTime::Seconds() >= Deadline))
		{
			for (FPfJob& Job : Jobs)
			{
				if (Job.Resource && !Facts.Materials[Job.Row].bFinished)
				{
					Job.Resource->CancelCompilation();
				}
			}
			bDone = true;
			Finish(Facts);
		}
		if (!bDone)
		{
			return true;
		}
		bool bHeld = false;
		for (FPfJob& Job : Jobs)
		{
			if (Job.Resource)
			{
				if (Facts.Materials[Job.Row].bFinished || Job.Resource->IsCompilationFinished())
				{
					FMaterial::DeferredDelete(Job.Resource);
					Job.Resource = nullptr;
					Job.Material.Reset();
				}
				else
				{
					bHeld = true;
				}
			}
		}
		return bHeld;
	}
};

EMaterialQualityLevel::Type PfQuality(const FString& Name)
{
	return Name == TEXT("low") ? EMaterialQualityLevel::Low : Name == TEXT("medium") ? EMaterialQualityLevel::Medium : Name == TEXT("epic") ? EMaterialQualityLevel::Epic : EMaterialQualityLevel::High;
}

// The materials asked for, else those the editor level's primitives draw with, at most Max.
TArray<UMaterialInterface*> PfMaterials(const TSharedPtr<FJsonObject>& Payload, int32 Max, FString& OutMissing)
{
	TArray<UMaterialInterface*> Out;
	const TArray<TSharedPtr<FJsonValue>>* Asked = nullptr;
	if (Payload->TryGetArrayField(TEXT("materials"), Asked))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Asked)
		{
			UMaterialInterface* Found = LoadObject<UMaterialInterface>(nullptr, *Each->AsString());
			if (!Found)
			{
				OutMissing = Each->AsString();
				return {};
			}
			Out.AddUnique(Found);
		}
		return Out;
	}
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	for (TObjectIterator<UPrimitiveComponent> It; It && World && Out.Num() < Max; ++It)
	{
		// A restricted caller reads only the level actors within its paths. A deleted actor's part stays for undo, unregistered.
		if (!It->IsRegistered() || It->GetWorld() != World || !McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			continue;
		}
		TArray<UMaterialInterface*> Used;
		It->GetUsedMaterials(Used);
		for (UMaterialInterface* Each : Used)
		{
			if (Each && Out.Num() < Max)
			{
				Out.AddUnique(Each);
			}
		}
	}
	return Out;
}
} // namespace

bool HandleVerifyPlatform(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Platform = GetJsonStringField(Payload, TEXT("platform"));
	for (const TCHAR* Web : {TEXT("web"), TEXT("webgpu"), TEXT("wasm"), TEXT("html5")})
	{
		if (Platform.Equals(Web, ESearchCase::IgnoreCase))
		{
			Bridge.SendAutomationError(Socket, RequestId, TEXT("Unreal Engine 5 has no web target (WebGPU or WebAssembly): HTML5 support was removed in 4.24 and no 5.x engine ships one. The nearest class of hardware is the mobile ES3.1 shader platforms: judge against Android or IOS."), TEXT("NO_WEB_PLATFORM"));
			return true;
		}
	}
	bool bFound = false;
	const FString AskedProfile = GetJsonStringField(Payload, TEXT("deviceProfile"));
	FFacts Facts = ReadFacts(Platform, AskedProfile, bFound);
	if (bFound && !AskedProfile.IsEmpty() && !Facts.bDeviceProfileFound)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has no device profile named '%s'. Its profiles: %s."), *Platform, *AskedProfile,
			*FString::Join(DeviceProfilesOf(Platform), TEXT(", "))), TEXT("DEVICE_PROFILE_NOT_FOUND"));
		return true;
	}
	if (!bFound)
	{
		TArray<FString> Known;
		for (const auto& Each : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
		{
			Known.Add(Each.Key.ToString());
		}
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No platform named '%s' with shader platforms. This engine knows: %s."), *Platform, *FString::Join(Known, TEXT(", "))), TEXT("PLATFORM_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FMcpBridgeWebSocket> Reply = Socket;
	TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
	// Sent at once, or once the material compiles end on a later tick: inside the request's brackets either way
	// (principal, change watch, undo block, journal), which a reply sent straight from the ticker would skip.
	auto Send = [Owner, Reply, RequestId](const FFacts& Done) {
		if (UEngineWireSubsystem* Self = Owner.Get())
		{
			Self->RunLatentReply(RequestId, TEXT("system_control verify_platform"), [Self, Reply, RequestId, Done]() {
				const TSharedPtr<FJsonObject> Result = Verify(Done);
				Self->SendAutomationResponse(Reply, RequestId, true, FString::Printf(TEXT("Platform %s checked (%d shader platforms, %d material compiles): %s."), *Done.Platform,
					Done.Targets.Num(), Done.Materials.Num(), *Result->GetStringField(TEXT("verdict"))), Result);
			});
		}
	};
	if (!GetJsonBoolField(Payload, TEXT("compileMaterials"), true))
	{
		Send(Facts);
		return true;
	}
	FString Missing;
	const TArray<UMaterialInterface*> Materials = PfMaterials(Payload, FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxMaterials"), 25)), 1, 200), Missing);
	if (!Missing.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is no material or material instance."), *Missing), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FPfRun> Run = MakeShared<FPfRun>();
	Run->Facts = MoveTemp(Facts);
	Run->Facts.bMaterialsChecked = true;
	Run->Finish = Send;
	Run->Deadline = FPlatformTime::Seconds() + FMath::Clamp(GetJsonNumberField(Payload, TEXT("timeoutSeconds"), 180.0), 5.0, 900.0);
	const EMaterialQualityLevel::Type Quality = PfQuality(GetJsonStringField(Payload, TEXT("qualityLevel"), TEXT("high")).ToLower());
	const ITargetPlatform* Target = GetTargetPlatformManagerRef().FindTargetPlatform(Platform);
	for (const FShaderTarget& Each : Run->Facts.Targets)
	{
		if (!Each.bTargeted || !Each.bCanCompile)
		{
			continue;
		}
		const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(FName(*Each.Format));
		for (UMaterialInterface* Material : Materials)
		{
			FPfJob Job;
			Job.Material.Reset(Material);
			Job.Resource = new FPfResource();
#if MCP_HAS_MATERIAL_RESOURCE_SHADER_PLATFORM
			Job.Resource->SetMaterial(Material->GetMaterial(), Cast<UMaterialInstance>(Material), ShaderPlatform, Quality);
#else
			Job.Resource->SetMaterial(Material->GetMaterial(), Cast<UMaterialInstance>(Material), GetMaxSupportedFeatureLevel(ShaderPlatform), Quality);
#endif
			Job.Row = Run->Facts.Materials.AddDefaulted();
			Run->Facts.Materials[Job.Row].Material = Material->GetPathName();
			Run->Facts.Materials[Job.Row].Target = Each.Name;
#if MCP_HAS_MATERIAL_RESOURCE_SHADER_PLATFORM
			// The resource holds its shader platform from SetMaterial on.
			Job.Resource->CacheShaders(EMaterialShaderPrecompileMode::Background, Target);
#else
			Job.Resource->CacheShaders(ShaderPlatform, EMaterialShaderPrecompileMode::Background, Target);
#endif
			Run->Jobs.Add(MoveTemp(Job));
		}
	}
	// The run lives until every compile ends or the time runs out: the ticker holds it.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Run->Tick(); }), 0.25f);
	return true;
}
} // namespace McpPlatform
