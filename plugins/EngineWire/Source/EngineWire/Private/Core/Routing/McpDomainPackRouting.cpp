// Copyright (c) 2025 EngineWire Contributors
//
// Parent tools whose handlers live in a domain pack (Public/McpDomainPack.h). The route stays in the core module, so the
// tool is known and refuses clearly when its pack is not loaded.

#include "EngineWireSubsystem.h"
#include "McpActionPack.h"
#include "McpDomainPack.h"

#include "Core/Module/McpOwnPlugin.h"
#include "Foundation/HandlerUtils/McpOptionalModule.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ScopeRWLock.h"
#include "ModuleDescriptor.h"
#include "PluginDescriptor.h"

namespace
{
// Discovery runs off the game thread. Publish only names, never pointers into an unloadable module.
struct FPackRegistration
{
    FString Adapter;
    bool bHandler = false;
};
FRWLock McpPackLock;
TMap<FString, FPackRegistration> McpPackRegistrations;
}

void FMcpActionPack::SetRegistered(bool bRegister)
{
    // Each action has one implementation and at most one fallback. They can load and unload in either order.
    const FString Prefix = Tool.ToString().ToLower() + TEXT(".");
    {
        FWriteScopeLock Lock(McpPackLock);
        for (const FAction& Entry : Actions)
        {
            const FString Id = Prefix + Entry.Name;
            FPackRegistration& Row = McpPackRegistrations.FindOrAdd(Id);
            if (Entry.Bridge) Row.Adapter = bRegister ? Entry.Bridge : TEXT("");
            else Row.bHandler = bRegister;
            if (!Row.bHandler && Row.Adapter.IsEmpty()) McpPackRegistrations.Remove(Id);
        }
    }
    // Registration broadcasts synchronously. Never call another module while holding the snapshot lock.
    IModularFeatures& Features = IModularFeatures::Get();
    if (bRegister) Features.RegisterModularFeature(FeatureName(), this);
    else Features.UnregisterModularFeature(FeatureName(), this);
}

FString FMcpActionPack::MissingAdapter(const FString& Id)
{
    FReadScopeLock Lock(McpPackLock);
    const FPackRegistration* Row = McpPackRegistrations.Find(Id);
    return Row && !Row->bHandler ? Row->Adapter : FString();
}

bool FMcpActionPack::IsInternal(const TCHAR* ModuleName)
{
    const TSharedPtr<IPlugin> Plugin = McpOwnPlugin();
    const FName Name(ModuleName);
    return Plugin && Plugin->GetDescriptor().Modules.ContainsByPredicate([Name](const FModuleDescriptor& Module) { return Module.Name == Name; });
}

bool UEngineWireSubsystem::HandleManagePCGAction(
    const FString& RequestId, const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    if (IMcpDomainPack* Pack = IMcpDomainPack::Find(FName(TEXT("manage_pcg"))))
    {
        return Pack->HandleAction(*this, RequestId, Action, Payload, RequestingSocket);
    }
    // The pack registers only where it was built with PCG and PCG loads; an engine with the plugin turned off says so.
    if (IPluginManager::Get().FindPlugin(TEXT("PCG")).IsValid() && !McpLoadOptionalModule(TEXT("PCG")))
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("PCG plugin is not enabled in this project. Enable the 'Procedural Content Generation Framework (PCG)' plugin (Edit > Plugins) and restart the editor."), TEXT("PCG_PLUGIN_NOT_ENABLED"));
        return true;
    }
    SendAutomationError(RequestingSocket, RequestId, TEXT("PCG plugin support is not available in this build. It needs UE 5.2 or later: enable the 'Procedural Content Generation Framework (PCG)' plugin (Edit > Plugins), restart the editor, then rebuild this automation plugin so PCG support is compiled in."), TEXT("PCG_PLUGIN_NOT_AVAILABLE"));
    return true;
}
