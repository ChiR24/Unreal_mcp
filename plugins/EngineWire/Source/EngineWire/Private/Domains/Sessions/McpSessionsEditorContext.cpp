#include "Domains/Sessions/McpSessionsPrivate.h"

#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace SessionsHelpers
{
UGameInstance* GetGameInstance()
{
    const UWorld* Play = McpHandlerUtils::GetPlayWorld();
    return Play ? Play->GetGameInstance() : nullptr;
}

ULocalPlayer* GetLocalPlayerByIndex(int32 PlayerIndex)
{
    UGameInstance* GameInstance = GetGameInstance();
    if (!GameInstance)
    {
        return nullptr;
    }

    const TArray<ULocalPlayer*>& LocalPlayers = GameInstance->GetLocalPlayers();
    return LocalPlayers.IsValidIndex(PlayerIndex) ? LocalPlayers[PlayerIndex] : nullptr;
}

int32 GetLocalPlayerCount()
{
    UGameInstance* GameInstance = GetGameInstance();
    return GameInstance ? GameInstance->GetLocalPlayers().Num() : 0;
}
}
