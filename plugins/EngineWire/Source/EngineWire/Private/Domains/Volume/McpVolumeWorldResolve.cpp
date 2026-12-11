#include "Domains/Volume/McpVolumeWorldResolve.h"

#include "Engine/TriggerBase.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Volume.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace VolumeHelpers
{
AActor* FindVolumeByName(UWorld* World, const FString& VolumeName)
{
    const auto IsVolume = [](const AActor* Each) { return Each && (Each->IsA<AVolume>() || Each->IsA<ATriggerBase>()); };
    AActor* Actor = FindActorByNameInWorldForMcp(World, VolumeName, true);
    if (IsVolume(Actor) || !World)
    {
        return IsVolume(Actor) ? Actor : nullptr;
    }
    // The first actor answering to the name is not a volume (a mesh labelled like it): the volume of that label or
    // name is still found, as the lookup of volumes alone found it.
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (IsVolume(*It) && (It->GetActorLabel().Equals(VolumeName, ESearchCase::IgnoreCase) || It->GetName().Equals(VolumeName, ESearchCase::IgnoreCase)) &&
            McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            return *It;
        }
    }
    return nullptr;
}

bool ResolveEditorWorld(UEngineWireSubsystem* Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, UWorld*& OutWorld)
{
    OutWorld = McpHandlerUtils::GetEditorWorld();
    if (OutWorld)
    {
        return true;
    }
    Subsystem->SendAutomationResponse(Socket, RequestId, false, TEXT("Editor world not available"), nullptr, TEXT("NO_WORLD"));
    return false;
}
}
