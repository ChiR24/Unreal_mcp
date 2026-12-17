#include "EngineWireRemoteAccessSettings.h"

#include "MCP/RemoteAccess/McpRemoteConfig.h"

FText UEngineWireRemoteAccessSettings::GetSectionText() const
{
    return NSLOCTEXT("EngineWire", "RemoteAccessSection", "EngineWire Remote Access");
}

bool UEngineWireRemoteAccessSettings::AllowsRemoteClients() const
{
    return bAllowRemoteClientsThisRun || (bAllowRemoteClients && McpRemoteConfig::IsOnForThisMachine());
}

// Saved at once, like the main settings, and the remote door re-reads them within a second. Allow Remote Clients For This
// Run is Transient, so no save carries it; the owner's own Allow Remote Clients takes over from it for the rest of the run,
// and switches remote access on or off on this machine too.
void UEngineWireRemoteAccessSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
    Super::PostEditChangeProperty(PropertyChangedEvent);
    if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClients))
    {
        bAllowRemoteClientsThisRun = false;
        McpRemoteConfig::SetOnForThisMachine(bAllowRemoteClients);
    }
    SaveConfig();
    McpRemoteConfig::NoteSettingsEdited();
}
