#include "EngineWireRemoteAccessSettings.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "Widgets/Notifications/SNotificationList.h"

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
// and switches remote access on or off on this machine too. A switch that could not be recorded is said on the screen.
void UEngineWireRemoteAccessSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
    Super::PostEditChangeProperty(PropertyChangedEvent);
    if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClients))
    {
        bAllowRemoteClientsThisRun = false;
        const FString Problem = McpRemoteConfig::SetOnForThisMachine(bAllowRemoteClients);
        if (!Problem.IsEmpty() && FSlateApplication::IsInitialized())
        {
            FNotificationInfo Info(FText::FromString(Problem));
            Info.ExpireDuration = 15.f;
            if (const TSharedPtr<SNotificationItem> Shown = FSlateNotificationManager::Get().AddNotification(Info))
            {
                Shown->SetCompletionState(SNotificationItem::CS_Fail);
            }
        }
    }
    SaveConfig();
    McpRemoteConfig::NoteSettingsEdited();
}
