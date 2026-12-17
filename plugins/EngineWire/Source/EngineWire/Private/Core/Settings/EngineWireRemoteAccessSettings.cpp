#include "EngineWireRemoteAccessSettings.h"

#include "MCP/RemoteAccess/McpRemoteConfig.h"

FText UEngineWireRemoteAccessSettings::GetSectionText() const
{
    return NSLOCTEXT("EngineWire", "RemoteAccessSection", "EngineWire Remote Access");
}

// Saved at once, like the main settings, and the remote door re-reads them within a second. Allow Remote Clients For This
// Run is Transient, so no save carries it; the owner's own Allow Remote Clients takes over from it for the rest of the run.
void UEngineWireRemoteAccessSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
    Super::PostEditChangeProperty(PropertyChangedEvent);
    if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClients))
    {
        bAllowRemoteClientsThisRun = false;
    }
    SaveConfig();
    McpRemoteConfig::NoteSettingsEdited();
}
