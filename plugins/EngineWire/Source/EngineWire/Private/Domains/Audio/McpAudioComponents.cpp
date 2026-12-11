#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Domains/Audio/McpAudioPrivate.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/PackageName.h"

namespace McpAudioHandlers
{
bool BuildSanitizedAssetPath(
    const FString& InDirectory, const FString& AssetName,
    FString& OutDirectory, FString& OutFullPath, FString& OutError)
{
  // Reject empty or invalid UObject names
  if (AssetName.IsEmpty()) {
    OutError = TEXT("Invalid name: the name is empty.");
    return false;
  }
  if (!FName::IsValidXName(AssetName, INVALID_OBJECTNAME_CHARACTERS)) {
    OutError = FString::Printf(TEXT("Invalid name '%s': it contains a character an asset name cannot have."), *AssetName);
    return false;
  }

  FString Directory = InDirectory.TrimStartAndEnd();
  if (!Directory.IsEmpty()) {
    Directory = McpRootedContentPath(Directory);
  }

  OutDirectory = SanitizeProjectRelativePath(Directory);
  if (OutDirectory.IsEmpty()) {
    // An empty Directory from a non-empty one was held back by the rooting: the message reads what was sent.
    OutError = McpPathRefusalMessage(TEXT("path"), Directory.IsEmpty() ? InDirectory.TrimStartAndEnd() : Directory);
    return false;
  }
  const FString FullPath = FString::Printf(TEXT("%s/%s"), *OutDirectory, *AssetName);
  OutFullPath = SanitizeProjectRelativePath(FullPath);
  if (OutFullPath.IsEmpty()) {
    OutError = McpPathRefusalMessage(TEXT("path"), FullPath);
    return false;
  }
  return true;
}

/**
 * Finds an actor by object path/name or by actor label/name within an optional world.
 *
 * Searches first for an exact object path or registered name, and if not found and a World is provided,
 * iterates actors in that World comparing actor label and actor name case-insensitively.
 *
 * @param ActorName Actor object path, registered name, or actor label to search for.
 * @param World Optional world to search actor labels/names in when direct lookup fails.
 * @return `AActor*` Pointer to the matched actor, `nullptr` if no matching actor is found or ActorName is empty.
 */
AActor *FindAudioActorByName(const FString &ActorName, UWorld *World) {
  if (ActorName.IsEmpty())
    return nullptr;

  // Fast path: an object path, taken only for an actor of this world the caller may use (it found one in any world,
  // past the caller's paths).
  AActor *Actor = FindObject<AActor>(nullptr, *ActorName);
  if (Actor && Actor->IsValidLowLevel() && Actor->GetWorld() == World && McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
    return Actor;

  return FindActorByNameInWorldForMcp(World, ActorName, true);
}

USceneComponent* EnsureAudioAttachRoot(AActor* Actor)
{
  if (!Actor)
    return nullptr;

  if (USceneComponent* Root = Actor->GetRootComponent())
    return Root;

  USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("McpAudioRoot"), RF_Transactional);
  if (!Root)
    return nullptr;

  Root->SetupAttachment(nullptr);
  Actor->SetRootComponent(Root);
  Actor->AddInstanceComponent(Root);
  Root->RegisterComponent();
  return Root;
}

UAudioComponent* CreateRegisteredAudioComponent(AActor* Owner, USoundBase* Sound, const FVector& Location, const FRotator& Rotation)
{
  if (!Owner || !Sound)
    return nullptr;

  UAudioComponent* AudioComp = NewObject<UAudioComponent>(Owner, NAME_None, RF_Transactional);
  if (!AudioComp)
    return nullptr;

  AudioComp->SetSound(Sound);
  AudioComp->bAutoActivate = false;
  AudioComp->SetRelativeLocation(Location);
  AudioComp->SetRelativeRotation(Rotation);
  Owner->AddInstanceComponent(AudioComp);

  if (USceneComponent* Root = EnsureAudioAttachRoot(Owner))
  {
    AudioComp->SetupAttachment(Root);
  }

  AudioComp->RegisterComponent();
  return AudioComp;
}

UAudioComponent* CreateAudioComponentAtEditorLocation(UWorld* World, USoundBase* Sound, const FVector& Location, const FRotator& Rotation, const FString& ActorName)
{
  if (!World || !Sound)
    return nullptr;

  FActorSpawnParameters SpawnParams;
  SpawnParams.Name = ActorName.IsEmpty() ? NAME_None : FName(*ActorName);
  // The default mode is a Fatal log when the level already holds that name; this one lets the engine pick a free one.
  SpawnParams.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
  SpawnParams.ObjectFlags = RF_Transactional;
  AActor* Owner = World->SpawnActor<AActor>(AActor::StaticClass(), Location, Rotation, SpawnParams);
  if (!Owner)
    return nullptr;

  if (!ActorName.IsEmpty())
    Owner->SetActorLabel(ActorName);

  UAudioComponent* AudioComp = CreateRegisteredAudioComponent(Owner, Sound, FVector::ZeroVector, FRotator::ZeroRotator);
  // A bare AActor has no root when it spawns, so the spawn transform was dropped and the
  // sound sat at the origin; the root exists now, so place the actor.
  Owner->SetActorLocationAndRotation(Location, Rotation);
  return AudioComp;
}

void ApplyAudioComponentOptions(UAudioComponent* AudioComp, const TSharedPtr<FJsonObject>& Payload)
{
  // Honour the requested componentName so later calls can address it.
  FString RequestedName;
  if (Payload->TryGetStringField(TEXT("componentName"), RequestedName) && !RequestedName.IsEmpty() &&
      !FindObject<UObject>(AudioComp->GetOuter(), *RequestedName)) {
    AudioComp->Rename(*RequestedName, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
  }
  double Volume = 1.0;
  if (Payload->TryGetNumberField(TEXT("volume"), Volume))
    AudioComp->SetVolumeMultiplier(static_cast<float>(Volume));
  double Pitch = 1.0;
  if (Payload->TryGetNumberField(TEXT("pitch"), Pitch))
    AudioComp->SetPitchMultiplier(static_cast<float>(Pitch));
}

bool LoadOptionalAudioSettings(const TSharedPtr<FJsonObject>& Payload, USoundAttenuation*& OutAttenuation, USoundConcurrency*& OutConcurrency, FString& OutError)
{
  const FString AttenPath = GetJsonStringField(Payload, TEXT("attenuationPath"));
  const FString ConcPath = GetJsonStringField(Payload, TEXT("concurrencyPath"));
  OutAttenuation = AttenPath.IsEmpty() ? nullptr : LoadObject<USoundAttenuation>(nullptr, *McpToObjectPath(AttenPath), nullptr, LOAD_NoWarn);
  OutConcurrency = ConcPath.IsEmpty() ? nullptr : LoadObject<USoundConcurrency>(nullptr, *McpToObjectPath(ConcPath), nullptr, LOAD_NoWarn);
  if (!AttenPath.IsEmpty() && !OutAttenuation)
  {
    OutError = FString::Printf(TEXT("SoundAttenuation not found: %s"), *AttenPath);
    return false;
  }
  if (!ConcPath.IsEmpty() && !OutConcurrency)
  {
    OutError = FString::Printf(TEXT("SoundConcurrency not found: %s"), *ConcPath);
    return false;
  }
  return true;
}

}
