// Copyright (c) 2025 EngineWire Contributors
//
// manage_pcg verify_biome: judge a biome already in the level (a compile_biome actor, or any actor whose instanced static
// mesh components hold the species' meshes) against the rules the call states. Reads only.

#include "Biome/McpBiomeHandlers.h"

#if MCP_HAS_PCG
namespace McpBiome
{
bool HandleVerifyBiome(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FSpec Spec;
    FString Error, Code;
    if (!World || !ReadSpec(World, Payload, Spec, Error, Code))
    {
        Bridge->SendAutomationError(Socket, RequestId, World ? Error : FString(TEXT("No editor world.")), World ? Code : FString(TEXT("WORLD_NOT_FOUND")));
        return true;
    }
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    AActor* Actor = ActorName.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, ActorName, true);
    if (!Actor)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("actorName '%s' is not an actor in the level: name the actor whose "
            "instanced meshes are the biome (compile_biome's actorName)."), *ActorName), TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    FString Verdict, Summary;
    TSharedPtr<FJsonObject> Result = Verify(World, Spec, Actor, Verdict, Summary);
    Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Start) * 1000.0));
    Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Biome on %s: %s, %s."), *Actor->GetActorLabel(), *Verdict, *Summary), Result);
    return true;
}
} // namespace McpBiome
#endif
