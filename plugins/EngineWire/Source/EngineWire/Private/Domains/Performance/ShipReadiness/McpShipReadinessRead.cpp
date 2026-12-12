// Copyright (c) 2025 EngineWire Contributors
//
// audit_ship_readiness' settings and input (McpShipReadiness.h): each setting as the platform's own ini hierarchy reads
// it (base, engine platform, project, project platform), so an Android value comes from what an Android build uses;
// the default renderer's values as the editor runs them; the plugins enabled; and each input action the project's
// mapping contexts map, with whether any gamepad key maps it.

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"

namespace McpShipReadiness
{
const TCHAR* const Platforms[4] = {TEXT("mobile"), TEXT("console"), TEXT("xr"), TEXT("webgpu")};

namespace
{
void Setting(FShipRead& Read, const TCHAR* Scope, const TCHAR* Key, const FString& Value)
{
    Read.Settings.Add(FString(Scope) + TEXT(".") + Key, Value);
    Read.Facts.Add(TEXT("cfg"), {McpDatalog::FValue::Symbol(Scope), McpDatalog::FValue::Symbol(Key), McpDatalog::FValue::Symbol(Value)});
    double Number = 0.0;
    if (LexTryParseString(Number, *Value.TrimStartAndEnd()))
    {
        Read.Facts.Add(TEXT("cfg_num"), {McpDatalog::FValue::Symbol(Scope), McpDatalog::FValue::Symbol(Key), McpDatalog::FValue::Float(Number)});
    }
}

// Section's Keys as Platform's hierarchy of IniName reads them; a key no ini sets is left out.
void FromIni(FShipRead& Read, const TCHAR* Scope, const TCHAR* IniName, const TCHAR* Platform, const TCHAR* Section, std::initializer_list<const TCHAR*> Keys)
{
    FConfigFile File;
    FConfigCacheIni::LoadLocalIniFile(File, IniName, true, Platform);
    for (const TCHAR* Key : Keys)
    {
        FString Value;
        if (File.GetString(Section, Key, Value))
        {
            Setting(Read, Scope, Key, Value);
        }
    }
}
} // namespace

void ReadSettings(FShipRead& Read)
{
    FromIni(Read, TEXT("android"), TEXT("Engine"), TEXT("Android"), TEXT("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings"),
            {TEXT("PackageName"), TEXT("MinSDKVersion"), TEXT("TargetSDKVersion"), TEXT("bBuildForArm64"), TEXT("bSupportsVulkan"), TEXT("bBuildForES31"), TEXT("bPackageForMetaQuest")});
    FromIni(Read, TEXT("ios"), TEXT("Engine"), TEXT("IOS"), TEXT("/Script/IOSRuntimeSettings.IOSRuntimeSettings"), {TEXT("BundleIdentifier"), TEXT("MinimumiOSVersion")});
    FromIni(Read, TEXT("android_renderer"), TEXT("Engine"), TEXT("Android"), TEXT("/Script/Engine.RendererSettings"),
            {TEXT("vr.MobileMultiView"), TEXT("r.MobileHDR"), TEXT("r.DynamicGlobalIlluminationMethod")});
    FromIni(Read, TEXT("packaging"), TEXT("Game"), nullptr, TEXT("/Script/UnrealEd.ProjectPackagingSettings"), {TEXT("bUseIoStore"), TEXT("bShareMaterialShaderCode")});
    FromIni(Read, TEXT("project"), TEXT("Game"), nullptr, TEXT("/Script/EngineSettings.GeneralProjectSettings"), {TEXT("bStartInVR")});
    for (const TCHAR* Name : {TEXT("vr.InstancedStereo"), TEXT("r.ForwardShading"), TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("r.TextureStreaming"), TEXT("r.Shadow.Virtual.Enable")})
    {
        if (const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
        {
            Setting(Read, TEXT("renderer"), Name, Variable->GetString());
        }
    }
    for (const TCHAR* Name : {TEXT("OpenXR")})
    {
        const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Name);
        Read.Facts.Add(TEXT("plugin"), {McpDatalog::FValue::Symbol(Name), McpDatalog::FValue::Number(Plugin.IsValid() && Plugin->IsEnabled() ? 1 : 0)});
    }
}

void ReadInput(FShipRead& Read)
{
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    FARFilter Filter;
    MCP_AR_FILTER_ADD_CLASS(Filter, UInputMappingContext::StaticClass());
    Filter.PackagePaths.Add(TEXT("/Game"));
    Filter.bRecursivePaths = true;
    // The mapping contexts the caller may see: its findings and counts read no other team's.
    TArray<FAssetData> Assets;
    McpHandlerUtils::GetHeldAssets(Registry, Filter, Assets);
    Assets.Sort([](const FAssetData& A, const FAssetData& B) { return MCP_ASSET_DATA_GET_OBJECT_PATH(A) < MCP_ASSET_DATA_GET_OBJECT_PATH(B); });
    TMap<const UInputAction*, bool> Gamepad;
    TArray<const UInputAction*> Order;
    for (const FAssetData& Asset : Assets)
    {
        const UInputMappingContext* Context = Cast<UInputMappingContext>(Asset.GetAsset());
        for (const FEnhancedActionKeyMapping& Mapping : Context ? Context->GetMappings() : TArray<FEnhancedActionKeyMapping>())
        {
            if (Mapping.Action && Mapping.Key.IsValid())
            {
                if (!Gamepad.Contains(Mapping.Action))
                {
                    Order.Add(Mapping.Action);
                }
                Gamepad.FindOrAdd(Mapping.Action) |= Mapping.Key.IsGamepadKey();
            }
        }
    }
    for (const UInputAction* Action : Order)
    {
        Read.Facts.Add(TEXT("action"), {McpDatalog::FValue::Number(Read.Actions.Num()), McpDatalog::FValue::Number(Gamepad[Action] ? 1 : 0)});
        Read.Actions.Add(Action->GetPathName());
    }
}
} // namespace McpShipReadiness
