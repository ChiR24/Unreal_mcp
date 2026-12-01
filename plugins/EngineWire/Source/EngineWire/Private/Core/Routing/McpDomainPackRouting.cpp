// Copyright (c) 2025 EngineWire Contributors
//
// Parent tools whose handlers live in a domain pack (Public/McpDomainPack.h). The route stays in the core module, so the
// tool is known and refuses clearly when its pack is not loaded.

#include "EngineWireSubsystem.h"
#include "McpDomainPack.h"

#include "Foundation/HandlerUtils/McpOptionalModule.h"
#include "Interfaces/IPluginManager.h"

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
