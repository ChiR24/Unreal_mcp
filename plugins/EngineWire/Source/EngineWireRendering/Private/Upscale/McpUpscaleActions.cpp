// Copyright (c) 2025 EngineWire Contributors
//
// verify_upscaler and configure_upscaler: the requests. A configure sets what runs now (console variables, at no lower
// rank than they hold), with persist the project's defaults too (Project Settings > Rendering, DefaultEngine.ini), and
// answers with verify_upscaler's checks on the result.

#include "Upscale/McpUpscale.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/RendererSettings.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UnrealType.h"
#include "UnrealClient.h"

namespace McpUpscale
{
namespace
{
FIntPoint OutputOf(const TSharedPtr<FJsonObject>& Payload)
{
	const TArray<TSharedPtr<FJsonValue>>* Asked = nullptr;
	if (Payload->TryGetArrayField(TEXT("outputResolution"), Asked) && Asked->Num() == 2)
	{
		return FIntPoint(FMath::Max(1, static_cast<int32>((*Asked)[0]->AsNumber())), FMath::Max(1, static_cast<int32>((*Asked)[1]->AsNumber())));
	}
	const FViewport* Viewport = GEditor ? GEditor->GetActiveViewport() : nullptr;
	const FIntPoint Size = Viewport ? Viewport->GetSizeXY() : FIntPoint::ZeroValue;
	return Size.X > 0 && Size.Y > 0 ? Size : FIntPoint(1920, 1080);
}

// A renderer setting by name, numeric or enum, so a setting an engine lacks is skipped rather than not built.
bool SetSetting(URendererSettings& Settings, const TCHAR* Name, double Value)
{
	FProperty* Property = FindFProperty<FProperty>(URendererSettings::StaticClass(), Name);
	void* At = Property ? Property->ContainerPtrToValuePtr<void>(&Settings) : nullptr;
	if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property))
	{
		Enum->GetUnderlyingProperty()->SetIntPropertyValue(At, static_cast<int64>(Value));
		return true;
	}
	if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
	{
		Numeric->IsFloatingPoint() ? Numeric->SetFloatingPointPropertyValue(At, Value) : Numeric->SetIntPropertyValue(At, static_cast<int64>(Value));
		return true;
	}
	return false;
}

struct FChanges
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	FString Failed;
	TArray<TPair<FString, FString>> Was;  // each variable set, with its value before, for PutBack
	void Set(const TCHAR* Name, const FString& Value)
	{
		const IConsoleVariable* Found = IConsoleManager::Get().FindConsoleVariable(Name);
		const FString Old = Found ? Found->GetString() : FString();
		if (!Failed.IsEmpty() || !SetVar(Name, Value))
		{
			Failed = Failed.IsEmpty() ? FString(Name) : Failed;
			return;
		}
		Was.Emplace(Name, Old);
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("variable"), Name);
		Row->SetStringField(TEXT("from"), Old);
		Row->SetStringField(TEXT("to"), Value);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	// Every variable set goes back to its value before, last first.
	void PutBack()
	{
		for (int32 Index = Was.Num() - 1; Index >= 0; --Index)
		{
			SetVar(*Was[Index].Key, Was[Index].Value);
		}
		Was.Reset();
		Rows.Reset();
	}
};
} // namespace

bool HandleVerifyUpscaler(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const TSharedPtr<FJsonObject> Result = Verify(ReadFacts(McpHandlerUtils::GetEditorWorld(), OutputOf(Payload)));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Upscaling checked (%s at %.0f%%): %s."), *Result->GetStringField(TEXT("method")),
		Result->GetNumberField(TEXT("screenPercentage")), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleConfigureUpscaler(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const auto Refuse = [&](const FString& Text, const TCHAR* Code) { Bridge.SendAutomationError(Socket, RequestId, Text, Code); return true; };
	const FString Upscaler = GetJsonStringField(Payload, TEXT("upscaler")).ToLower();
	const TMap<FString, int32> Engine = {{TEXT("none"), MethodNone}, {TEXT("fxaa"), MethodFxaa}, {TEXT("taa"), MethodTaa}, {TEXT("msaa"), MethodMsaa}, {TEXT("tsr"), MethodTsr}};
	const TArray<FString> Vendors = {TEXT("dlss"), TEXT("fsr"), TEXT("xess")};
	if (!Engine.Contains(Upscaler) && !Vendors.Contains(Upscaler))
	{
		return Refuse(FString::Printf(TEXT("upscaler '%s' is none of tsr, taa, fxaa, msaa, none, dlss, fsr, xess."), *Upscaler), TEXT("INVALID_ARGUMENT"));
	}
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	const FIntPoint Output = OutputOf(Payload);
	const FFacts Before = ReadFacts(World, Output);
	const FVendor* Chosen = Before.Vendors.FindByPredicate([&Upscaler](const FVendor& Each) { return Each.Name.ToLower() == Upscaler; });
	if (Chosen && !Chosen->bPresent)
	{
		return Refuse(Chosen->bPluginEnabled ? FString::Printf(TEXT("The %s plugin is enabled but not running (its console variables are missing: an RHI or GPU it does not support)."), *Chosen->Name)
			: FString::Printf(TEXT("%s is not installed: add and enable its plugin, then restart the editor."), *Chosen->Name), TEXT("UPSCALER_NOT_INSTALLED"));
	}
	const FString Mode = GetJsonStringField(Payload, TEXT("mode")).ToLower();
	double Percentage = GetJsonNumberField(Payload, TEXT("screenPercentage"), -1.0);
	if (Percentage < 0.0 && !Mode.IsEmpty())
	{
		Percentage = ModePercentage(Upscaler, Mode);
		if (Percentage < 0.0)
		{
			return Refuse(FString::Printf(TEXT("mode '%s' is none of native, ultra_quality, quality, balanced, performance, ultra_performance."), *Mode), TEXT("INVALID_ARGUMENT"));
		}
	}
	if (Percentage >= 0.0 && (Percentage < 10.0 || Percentage > 200.0))
	{
		return Refuse(FString::Printf(TEXT("screenPercentage %.1f is outside 10 to 200."), Percentage), TEXT("INVALID_ARGUMENT"));
	}
	// A vendor upscaler takes the engine's temporal pass: TSR, or TAA where that already runs.
	const int32 Method = Chosen ? (Before.Method == MethodTaa ? MethodTaa : MethodTsr) : Engine[Upscaler];
	FChanges Changes;
	Changes.Set(TEXT("r.AntiAliasingMethod"), FString::FromInt(Method));
	for (const FVendor& Vendor : Before.Vendors)
	{
		if (Vendor.bPresent)
		{
			Changes.Set(*Vendor.EnableVar, &Vendor == Chosen ? TEXT("1") : TEXT("0"));
		}
	}
	const int32 Quality = Chosen && !Chosen->QualityVar.IsEmpty() && !Mode.IsEmpty() ? VendorQuality(Upscaler, Mode) : -1;
	if (Quality >= 0)
	{
		Changes.Set(*Chosen->QualityVar, FString::FromInt(Quality));
	}
	if (Percentage >= 0.0)
	{
		Changes.Set(TEXT("r.ScreenPercentage"), FString::SanitizeFloat(Percentage));
	}
	const bool bTemporal = Method == MethodTaa || Method == MethodTsr;
	const bool bFixVelocity = GetJsonBoolField(Payload, TEXT("fixVelocity"), true) && bTemporal && Before.WpoPrimitives > 0 && !VertexVelocityOn(Before);
	if (bFixVelocity)
	{
		Changes.Set(TEXT("r.Velocity.EnableVertexDeformation"), TEXT("1"));
	}
	if (!Changes.Failed.IsEmpty())
	{
		Changes.PutBack();
		return Refuse(FString::Printf(TEXT("%s did not take the value asked (missing, or held read-only), so every setting was put back."), *Changes.Failed), TEXT("CVAR_UNAVAILABLE"));
	}
	TArray<TSharedPtr<FJsonValue>> Persisted;
	bool bSaved = false;
	if (GetJsonBoolField(Payload, TEXT("persist"), false))
	{
		URendererSettings* Settings = GetMutableDefault<URendererSettings>();
		const auto Keep = [&](const TCHAR* Name, double Value) { if (SetSetting(*Settings, Name, Value)) { Persisted.Add(MakeShared<FJsonValueString>(Name)); } };
		Keep(TEXT("DefaultFeatureAntiAliasing"), Method);
		if (Percentage >= 0.0)
		{
			Keep(TEXT("DefaultManualScreenPercentage"), Percentage);
			Keep(TEXT("DefaultScreenPercentageDesktopMode"), 0.0);
		}
		if (bFixVelocity)
		{
			Keep(TEXT("VertexDeformationOutputsVelocity"), 1.0);
		}
		bSaved = Settings->TryUpdateDefaultConfigFile();
	}
	const TSharedPtr<FJsonObject> Result = Verify(ReadFacts(World, Output));
	Result->SetArrayField(TEXT("changed"), Changes.Rows);
	Result->SetArrayField(TEXT("persisted"), Persisted);
	Result->SetBoolField(TEXT("saved"), bSaved);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Upscaling set to %s at %.0f%%: %s."), *Result->GetStringField(TEXT("method")),
		Result->GetNumberField(TEXT("screenPercentage")), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpUpscale
