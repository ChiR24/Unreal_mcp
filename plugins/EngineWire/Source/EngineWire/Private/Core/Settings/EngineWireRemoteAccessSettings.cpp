#include "EngineWireRemoteAccessSettings.h"

#include "MCP/RemoteAccess/McpRemoteConfig.h"

FText UEngineWireRemoteAccessSettings::GetSectionText() const
{
    return NSLOCTEXT("EngineWire", "RemoteAccessSection", "EngineWire Remote Access");
}

// Saved at once, like the main settings, and the remote door re-reads them within a second.
void UEngineWireRemoteAccessSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
    Super::PostEditChangeProperty(PropertyChangedEvent);
    SaveConfig();
    McpRemoteConfig::NoteSettingsEdited();
}
