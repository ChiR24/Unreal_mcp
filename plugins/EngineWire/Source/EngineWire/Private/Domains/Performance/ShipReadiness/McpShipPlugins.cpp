// Copyright (c) 2025 EngineWire Contributors
//
// Plugins a packaged game goes without although the project's content uses them (McpShipReadiness.h).

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Modules/ModuleManager.h"
#include "ProjectDescriptor.h"

namespace McpShipReadiness
{
namespace ShipPluginParts
{
bool IsForGames(const FPluginReferenceDescriptor& Each)
{
    return Each.bEnabled && (Each.TargetAllowList.Num() == 0 || Each.TargetAllowList.Contains(EBuildTargetType::Game)) && !Each.TargetDenyList.Contains(EBuildTargetType::Game);
}

struct FLeftOut
{
    FString Plugin;
    TArray<FName> Code; // /Script/<module> of each module it has for games
};

// What EngineWire asks for and this project's game goes without. Render presets and takes are used in the editor alone.
TArray<FLeftOut> LeftOut()
{
    TArray<FLeftOut> Out;
    const TSharedPtr<IPlugin> Ours = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
    const FProjectDescriptor* const Project = IProjectManager::Get().GetCurrentProject();
    if (!Ours.IsValid() || !Project)
    {
        return Out;
    }
    TSet<FString> Has = InTheGame(*Project);
    Has.Append({TEXT("MovieRenderPipeline"), TEXT("MoviePipelineMaskRenderPass"), TEXT("Takes")});
    for (const FPluginReferenceDescriptor& Asked : Ours->GetDescriptor().Plugins)
    {
        const TSharedPtr<IPlugin> Plugin = Has.Contains(Asked.Name) ? nullptr : IPluginManager::Get().FindPlugin(Asked.Name);
        FLeftOut One{Asked.Name, {}};
        for (const FModuleDescriptor& Module : Plugin.IsValid() ? Plugin->GetDescriptor().Modules : TArray<FModuleDescriptor>())
        {
            if (Module.Type == EHostType::Runtime || Module.Type == EHostType::RuntimeNoCommandlet || Module.Type == EHostType::RuntimeAndProgram)
            {
                One.Code.Add(FName(*(TEXT("/Script/") + Module.Name.ToString())));
            }
        }
        if (One.Code.Num() > 0)
        {
            Out.Add(MoveTemp(One));
        }
    }
    return Out;
}

FString Say(const FString& User, int32 More, const FString& Plugin)
{
    return FString::Printf(TEXT("%s%s uses the plugin %s, which is on only because EngineWire asks for it in the editor: a packaged game goes without it until the project itself turns it on (system_control enable_plugin %s, no restart needed)."),
                           *User, More > 0 ? *FString::Printf(TEXT(" (and %d more)"), More) : TEXT(""), *Plugin, *Plugin);
}

const IAssetRegistry& Registry()
{
    return FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
}
} // namespace ShipPluginParts

TSet<FString> InTheGame(const FProjectDescriptor& Project)
{
    TArray<FString> Open;
    for (const TSharedRef<IPlugin>& Each : IPluginManager::Get().GetEnabledPlugins())
    {
        if (Each->IsEnabledByDefault(!Project.bDisableEnginePluginsByDefault)) { Open.Add(Each->GetName()); }
    }
    for (const FPluginReferenceDescriptor& Each : Project.Plugins)
    {
        if (ShipPluginParts::IsForGames(Each)) { Open.Add(Each.Name); }
        else { Open.Remove(Each.Name); }
    }
    TSet<FString> Out(Open);
    while (Open.Num() > 0)
    {
        const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Open.Pop());
        for (const FPluginReferenceDescriptor& Each : Plugin.IsValid() ? Plugin->GetDescriptor().Plugins : TArray<FPluginReferenceDescriptor>())
        {
            if (ShipPluginParts::IsForGames(Each) && !Out.Contains(Each.Name))
            {
                Out.Add(Each.Name);
                Open.Add(Each.Name);
            }
        }
    }
    return Out;
}

TArray<FString> PluginsLeftOut()
{
    TArray<FString> Out;
    for (const ShipPluginParts::FLeftOut& Each : ShipPluginParts::LeftOut())
    {
        TArray<FName> Found;
        for (const FName Code : Each.Code)
        {
            ShipPluginParts::Registry().GetReferencers(Code, Found, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
        }
        TArray<FString> Users;
        for (const FName Package : Found)
        {
            if (Package.ToString().StartsWith(TEXT("/Game/"))) { Users.AddUnique(Package.ToString()); }
        }
        if (Users.Num() > 0)
        {
            Users.Sort();
            Out.Add(ShipPluginParts::Say(Users[0], Users.Num() - 1, Each.Plugin));
        }
    }
    return Out;
}

FString SavedForLeftOut(const FString& RequestId, TSet<FString>& Told)
{
    TArray<McpChangeJournal::FRequestTouch> Touches;
    McpChangeJournal::TouchedBy(RequestId, Touches);
    Touches.RemoveAll([](const McpChangeJournal::FRequestTouch& Each) { return !Each.bSaved || !Each.Path.StartsWith(TEXT("/Game/")); });
    if (Touches.Num() == 0)
    {
        return FString();
    }
    McpChangeJournal::LetRegistryReadSaves();
    const TArray<ShipPluginParts::FLeftOut> Missing = ShipPluginParts::LeftOut();
    for (const McpChangeJournal::FRequestTouch& Touch : Touches)
    {
        TArray<FName> Needs;
        ShipPluginParts::Registry().GetDependencies(FName(*Touch.Path), Needs, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
        for (const ShipPluginParts::FLeftOut& Each : Missing)
        {
            if (!Told.Contains(Each.Plugin) && Each.Code.ContainsByPredicate([&Needs](const FName Code) { return Needs.Contains(Code); }))
            {
                Told.Add(Each.Plugin);
                return ShipPluginParts::Say(Touch.Path, 0, Each.Plugin);
            }
        }
    }
    return FString();
}
} // namespace McpShipReadiness
