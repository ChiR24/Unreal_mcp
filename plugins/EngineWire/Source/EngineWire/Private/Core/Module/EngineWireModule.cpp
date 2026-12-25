#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "EngineWireSettings.h"
#include "EngineWireRemoteAccessSettings.h"
#include "Core/Swarm/McpSwarm.h"
#include "Domains/Inspect/World/McpWorldGraph.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/SystemControl/Reload/McpReloadOracle.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "Foundation/HandlerUtils/McpOptionalModule.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#include "CoreMinimal.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "Engine/Engine.h"
#include "ToolMenus.h"
#include "UI/SMcpStatusBarWidget.h"
#include "UI/SMcpConnectAppsPanel.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Framework/Application/SlateApplication.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailCustomization.h"
#include "IPropertyUtilities.h"
#include "PropertyEditorModule.h"

// Save current LOCTEXT_NAMESPACE if defined, then set our own
#pragma push_macro("LOCTEXT_NAMESPACE")
#undef LOCTEXT_NAMESPACE
#define LOCTEXT_NAMESPACE "FEngineWireModule"

DEFINE_LOG_CATEGORY_STATIC(LogEngineWire, Log, All);

// Remote access and its one-time link, first on the settings pages named here (Project Settings > Plugins).
class FMcpConnectAppsOnSettingsPage final : public IDetailCustomization
{
public:
    static constexpr const TCHAR* Pages[] = {TEXT("EngineWireSettings"), TEXT("EngineWireRemoteAccessSettings")};

    virtual void CustomizeDetails(IDetailLayoutBuilder& Page) override
    {
        Page.EditCategory("Remote Access", FText::GetEmpty(), ECategoryPriority::Important)
            .AddCustomRow(LOCTEXT("ConnectAppsSearch", "Connect AI apps: Allow Remote Clients, one-time link, remote URL, OpenTunnel tunnel, ChatGPT, Claude"))
            .WholeRowContent()[SNew(SMcpConnectAppsPanel)
                .OnResized(FSimpleDelegate::CreateSP(Page.GetPropertyUtilities(), &IPropertyUtilities::RequestRefresh))];
        // The Remote Access page's own row for the switch the panel already has.
        Page.HideProperty(GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClients),
            UEngineWireRemoteAccessSettings::StaticClass());
    }
};

class FEngineWireModule final : public IModuleInterface
{
public:
    /**
     * @brief Initializes the EngineWire module.
     *
     * Performs module startup tasks required by the plugin. In editor builds, it records that
     * UEngineWireSettings are exposed via the Project Settings UI.
     */
    virtual void StartupModule() override
    {
        UE_LOG(LogEngineWire, Log, TEXT("EngineWire module initialized."));
        // Finish the background warm-up and its first search before engine teardown.
        SearchExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&McpDenseSearch::Shutdown);
        McpRecoverProjectWrites(); // what project-file writes the editor did not finish left, put right first

        // UDeveloperSettings (UEngineWireSettings) are auto-registered with the
        // Project Settings UI. Do not manually register them via ISettingsModule as this
        // produces duplicate entries in Project Settings. The settings class saves
        // automatically in PostEditChangeProperty.
        UE_LOG(LogEngineWire, Verbose, TEXT("UEngineWireSettings are exposed via Project Settings (auto-registered)."));

        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(
            this, &FEngineWireModule::RegisterStatusBarWidget));

        // The graph IR's own families (Blueprint, Niagara, Material, Control Rig, MetaSound), before any pack adds one.
        McpGraphIr::RegisterCoreAdapters();

        // Who modifies what, for agents sharing this editor (Core/Swarm); the actor events need the engine up.
        if (GEngine)
        {
            McpSwarm::Start();
        }
        else
        {
            MCP_ON_POST_ENGINE_INIT().AddLambda([] { McpSwarm::Start(); });
        }
        // What a code reload leaves stale, judged as each reload completes (Domains/SystemControl/Reload).
        McpReloadOracle::Start();

        // The lint validator's module imports DataValidation, a plugin a project may turn off (whose module then does
        // not exist), so the .uplugin never loads it (LoadingPhase None). It is loaded here, before the editor's
        // validator subsystem gathers validator classes, only where DataValidation is on.
        if (McpLoadOptionalModule(TEXT("DataValidation")))
        {
            FModuleManager::Get().LoadModule(TEXT("EngineWireValidation"));
        }
        // Domain packs (Public/McpDomainPack.h) link an optional engine plugin, so each loads only where that plugin's module
        // does; a build of this plugin may leave a pack out.
        if (FModuleManager::Get().ModuleExists(TEXT("EngineWirePCG")) && McpLoadOptionalModule(TEXT("PCG")))
        {
            FModuleManager::Get().LoadModule(TEXT("EngineWirePCG"));
        }
        if (FModuleManager::Get().ModuleExists(TEXT("EngineWireOnlineSessions")) && McpLoadOptionalModule(TEXT("OnlineSubsystem"))
            && McpLoadOptionalModule(TEXT("OnlineSubsystemUtils")))
        {
            FModuleManager::Get().LoadModule(TEXT("EngineWireOnlineSessions"));
        }
        // The Character pack's solvers whose code links Control Rig or the IK Rig (Public/McpRigSolvers.h), each loaded only
        // where that plugin's module loads; the pack refuses their actions while no solver is registered.
        if (FModuleManager::Get().ModuleExists(TEXT("EngineWireModularRig")) && McpLoadOptionalModule(TEXT("ControlRig")))
        {
            FModuleManager::Get().LoadModule(TEXT("EngineWireModularRig"));
        }
        if (FModuleManager::Get().ModuleExists(TEXT("EngineWireFullBodyIK")) && McpLoadOptionalModule(TEXT("IKRig")))
        {
            FModuleManager::Get().LoadModule(TEXT("EngineWireFullBodyIK"));
        }
        // The L3 domain packs reach their engine plugins by reflection, so each loads in every project and refuses an
        // action whose plugin is off (Public/McpActionPack.h); actions whose code links a plugin (ZoneGraph, OpenUSD, DMX...)
        // live in bridge plugins beside EngineWire, which load themselves where they are on.
        for (const TCHAR* Pack : {TEXT("EngineWireWorld"), TEXT("EngineWireGameplayAI"), TEXT("EngineWirePhysics"), TEXT("EngineWireCinematics"), TEXT("EngineWireCharacter"), TEXT("EngineWireRendering"), TEXT("EngineWireOnline"), TEXT("EngineWireInfra")})
        {
            if (FModuleManager::Get().ModuleExists(Pack))
            {
                FModuleManager::Get().LoadModule(Pack);
            }
        }
    }

    /**
     * @brief Shuts down the EngineWire module.
     *
     * Logs a shutdown message. In editor builds the function does not attempt to unregister project
     * settings because UDeveloperSettings instances are managed by the engine.
     */
    virtual void ShutdownModule() override
    {
        UE_LOG(LogEngineWire, Log, TEXT("EngineWire module shut down."));
        FCoreDelegates::OnEnginePreExit.Remove(SearchExitHandle);
        McpGraphIr::UnregisterCoreAdapters();
        McpSwarm::Stop();
        McpDenseSearch::Shutdown();
        McpWriteContracts::StopMining();
        McpReloadOracle::Stop();
        McpWorldGraph::FGraph::StopFollowing();

        UToolMenus::UnRegisterStartupCallback(this);
        UToolMenus::UnregisterOwner(this);
        if (FSlateApplication::IsInitialized())
        {
            FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(SMcpConnectAppsPanel::TabId);
        }
        if (FPropertyEditorModule* Details = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
        {
            for (const TCHAR* Page : FMcpConnectAppsOnSettingsPage::Pages)
            {
                Details->UnregisterCustomClassLayout(Page);
            }
        }
    }

private:
    FDelegateHandle SearchExitHandle;

    void RegisterStatusBarWidget()
    {
        FToolMenuOwnerScoped OwnerScoped(this);
        UToolMenu* StatusBar = UToolMenus::Get()->ExtendMenu("LevelEditor.StatusBar.ToolBar");
        if (!StatusBar) return;

        FToolMenuSection& Section = StatusBar->AddSection(
            "McpStatus", FText::GetEmpty(),
            FToolMenuInsert("SourceControl", EToolMenuInsertType::Before));

        Section.AddEntry(FToolMenuEntry::InitWidget(
            "McpStatusWidget",
            SNew(SMcpStatusBarWidget),
            FText::GetEmpty(),
            true, false));

        // Tools > Connect AI Apps: remote access for ChatGPT and claude.ai (UI/SMcpConnectAppsPanel.h).
        FGlobalTabmanager::Get()->RegisterNomadTabSpawner(SMcpConnectAppsPanel::TabId, FOnSpawnTab::CreateLambda(
            [](const FSpawnTabArgs&) { return SNew(SDockTab).TabRole(ETabRole::NomadTab)[SNew(SMcpConnectAppsPanel)]; }))
            .SetDisplayName(LOCTEXT("ConnectAppsTab", "Connect AI Apps"))
            .SetMenuType(ETabSpawnerMenuType::Hidden);
        if (UToolMenu* Tools = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Tools"))
        {
            FToolMenuSection* Found = Tools->FindSection("EngineWire");
            FToolMenuSection& ToolsSection = Found ? *Found : Tools->AddSection("EngineWire", LOCTEXT("EngineWireSection", "EngineWire"));
            ToolsSection.AddMenuEntry(
                "EngineWireConnectApps", LOCTEXT("ConnectApps", "Connect AI Apps"),
                LOCTEXT("ConnectAppsTip", "Let ChatGPT or claude.ai use this editor: a one-time link per app, and sign-outs"),
                FSlateIcon(), FUIAction(FExecuteAction::CreateLambda(
                    [] { FGlobalTabmanager::Get()->TryInvokeTab(SMcpConnectAppsPanel::TabId); })));
        }
        for (const TCHAR* Page : FMcpConnectAppsOnSettingsPage::Pages)
        {
            FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").RegisterCustomClassLayout(Page,
                FOnGetDetailCustomizationInstance::CreateLambda([]() -> TSharedRef<IDetailCustomization>
                {
                    return MakeShared<FMcpConnectAppsOnSettingsPage>();
                }));
        }
    }

};

// Restore the previous LOCTEXT_NAMESPACE
#pragma pop_macro("LOCTEXT_NAMESPACE")

IMPLEMENT_MODULE(FEngineWireModule, EngineWire)
