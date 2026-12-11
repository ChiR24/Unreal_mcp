#pragma once

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Dom/JsonObject.h"

#include "AssetRegistry/AssetData.h"
#include "Blueprint/BlueprintSupport.h"

#include "Components/SceneComponent.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"

#include "EditorAssetLibrary.h"

// The name a reply gives an actor, so that sending it back reaches that actor:
// its label, unless another actor in the world shares it (every unnamed spawn is
// labelled "Cube", and the resolver takes the first match), then its unique
// object name. Replies that said "Cube" x200 left nothing to address.
// Whether another actor in Actor's world has its label, in any case (McpActorLabels.cpp).
ENGINEWIRE_API bool McpActorLabelShared(const AActor *Actor);

inline FString McpActorRef(const AActor *Actor) {
  return McpActorLabelShared(Actor) ? Actor->GetName() : Actor->GetActorLabel();
}

// Whether a nameFilter keeps Actor: its label or its object name holds Filter, in any case; an empty filter keeps
// every actor. The object name too, since actors sharing a label are reported by it (McpActorRef).
inline bool McpActorNameContains(const AActor *Actor, const FString &Filter) {
  return Filter.IsEmpty() || Actor->GetActorLabel().Contains(Filter) || Actor->GetName().Contains(Filter);
}

static inline void AddActorVerification(TSharedPtr<FJsonObject> Response,
                                        AActor *Actor) {
  if (!Response || !Actor)
    return;

  // actorPath is the actor object path (addressable by inspect/control_actor). The owning
  // package rides as packagePath only when it is a file of its own (a World Partition actor);
  // otherwise it is the level's and repeated worldName. No action takes an actor GUID.
  Response->SetStringField(TEXT("actorPath"), Actor->GetPathName());
  const UPackage *Package = Actor->GetPackage();
  const UWorld *World = Actor->GetWorld();
  if (Package && (!World || Package != World->GetPackage())) {
    Response->SetStringField(TEXT("packagePath"), Package->GetPathName());
  }
  Response->SetStringField(TEXT("actorName"), McpActorRef(Actor));
  Response->SetBoolField(TEXT("existsAfter"), true);
  Response->SetStringField(TEXT("actorClass"), Actor->GetClass()->GetName());
}

static inline void
AddComponentVerification(TSharedPtr<FJsonObject> Response,
                         USceneComponent *Component) {
  if (!Response || !Component)
    return;

  Response->SetStringField(TEXT("componentName"), Component->GetName());
  Response->SetStringField(TEXT("componentClass"),
                           Component->GetClass()->GetName());
  // ownerActorPath is the owner's object path, as actorPath above: it used to be the owner's
  // package, which in a World Partition world is an /__ExternalActors__/ file that resolves to
  // no object, and elsewhere the level's package, which is not the actor. The actor's own
  // package rides as ownerPackagePath only when it is a file of its own, as packagePath does.
  if (AActor *Owner = Component->GetOwner()) {
    Response->SetStringField(TEXT("ownerActorPath"), Owner->GetPathName());
    const UPackage *Package = Owner->GetPackage();
    const UWorld *World = Owner->GetWorld();
    if (Package && (!World || Package != World->GetPackage())) {
      Response->SetStringField(TEXT("ownerPackagePath"), Package->GetPathName());
    }
  }
}

static inline void AddAssetVerification(TSharedPtr<FJsonObject> Response,
                                        UObject *Asset) {
  if (!Response || !Asset)
    return;

  const FString AssetPath = Asset->GetPackage()
                                ? Asset->GetPackage()->GetPathName()
                                : Asset->GetPathName();
  Response->SetStringField(TEXT("assetPath"), AssetPath);
  Response->SetStringField(TEXT("assetName"), Asset->GetName());
  Response->SetBoolField(TEXT("existsAfter"), true);
  Response->SetStringField(TEXT("assetClass"), Asset->GetClass()->GetName());
}

static inline void
AddAssetVerificationNested(TSharedPtr<FJsonObject> Response,
                           const FString &FieldName, UObject *Asset) {
  if (!Response || !Asset)
    return;
  TSharedPtr<FJsonObject> VerificationObj = MakeShared<FJsonObject>();
  AddAssetVerification(VerificationObj, Asset);
  Response->SetObjectField(FieldName, VerificationObj);
}

// An asset's registry tags, tag name to value, without the find-in-Blueprints index the editor stores as a tag
// (FiBData, or FiB before it): kilobytes of search text that is not metadata. Both get_metadata actions and get_summary.
inline TSharedPtr<FJsonObject> McpAssetRegistryTagsToJson(const FAssetData &AssetData) {
  TSharedPtr<FJsonObject> Tags = MakeShared<FJsonObject>();
  for (const auto &Kvp : AssetData.TagsAndValues) {
    if (Kvp.Key != FBlueprintTags::FindInBlueprintsData && Kvp.Key != FBlueprintTags::UnversionedFindInBlueprintsData) {
      Tags->SetStringField(Kvp.Key.ToString(), Kvp.Value.AsString());
    }
  }
  return Tags;
}

static inline bool VerifyAssetExists(TSharedPtr<FJsonObject> Response,
                                     const FString &AssetPath) {
  const bool bExists = McpAssetExists(AssetPath);
  if (Response) {
    // existsAfter is the verdict; verifiedPath names the path only when no field already does
    // (a level load's loadedPath, a save's savedAssetPath), so the reply says it once.
    bool bStated = false;
    for (const auto &Field : Response->Values) {
      bStated |= Field.Value.IsValid() && Field.Value->Type == EJson::String &&
                 Field.Value->AsString().Equals(AssetPath, ESearchCase::CaseSensitive);
    }
    if (!bStated) {
      Response->SetStringField(TEXT("verifiedPath"), AssetPath);
    }
    Response->SetBoolField(TEXT("existsAfter"), bExists);
  }
  return bExists;
}
