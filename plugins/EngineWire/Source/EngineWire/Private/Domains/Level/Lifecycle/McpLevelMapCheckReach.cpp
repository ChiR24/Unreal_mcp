// Map Check as a caller held to paths is told it: what the engine's check of the whole world draws from another team's
// content is worked out again among the caller's own (McpLevelMapCheckReach.h).
#include "Domains/Level/Lifecycle/McpLevelMapCheckReach.h"

#include "Components/LightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/Light.h"
#if __has_include("Engine/OverlapResult.h")
#include "Engine/OverlapResult.h" // EngineTypes.h held FOverlapResult before
#endif
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformMisc.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/MapErrors.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/UObjectToken.h"
#include "UObject/UObjectIterator.h"

namespace McpMapCheckReach
{
namespace
{
// The map errors whose message on one actor the engine draws from other content in the world: the actor in the same
// place and the light sharing a light GUID are named in the text, another sky light or sky atmosphere makes the error,
// and the world settings' lighting to rebuild counts every level's unbuilt objects (never split by level, so not told).
bool IsWorldWide(const FName Error)
{
    for (const FName Kind : {FName(FMapErrors::SameLocation), FName(FMapErrors::MatchingLightGUID), FName(FMapErrors::MultipleSkyLights),
                             FName(FMapErrors::MultipleSkyAtmospheres), FName(FMapErrors::RebuildLighting)})
    {
        if (Error == Kind)
        {
            return true;
        }
    }
    return false;
}

// A message as the engine's check makes it: on Object (none for a note on a level), its text, the map error's name.
TSharedRef<FTokenizedMessage> Message(EMessageSeverity::Type Severity, UObject* Object, const FText& Text, const FName Error)
{
    TSharedRef<FTokenizedMessage> Made = FTokenizedMessage::Create(Severity);
    if (Object)
    {
        Made->AddToken(FUObjectToken::Create(Object));
    }
    Made->AddToken(FTextToken::Create(Text));
    Made->AddToken(FMapErrorToken::Create(Error));
    return Made;
}

// AStaticMeshActor::CheckForErrors's same-place check: the same overlap at the actor's location, each static mesh actor
// it finds there with the same rotation, mesh and scale named, among the caller's own.
void SameLocation(AStaticMeshActor& Actor, TArray<TSharedRef<FTokenizedMessage>>& Out)
{
    const UStaticMeshComponent* Mesh = Actor.GetStaticMeshComponent();
    UWorld* World = Actor.GetWorld();
    if (!World || !Mesh || !Mesh->GetStaticMesh())
    {
        return;
    }
    TArray<FOverlapResult> Overlaps;
    World->OverlapMultiByChannel(Overlaps, Actor.GetActorLocation(), FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(1.f),
                                 FCollisionQueryParams(FName(TEXT("McpMapCheckSameLocation")), false, &Actor));
    for (const FOverlapResult& Overlap : Overlaps)
    {
        const UPrimitiveComponent* Hit = Overlap.GetComponent();
        AStaticMeshActor* Other = Hit ? Cast<AStaticMeshActor>(Hit->GetOwner()) : nullptr;
        const UStaticMeshComponent* OtherMesh = Other ? Other->GetStaticMeshComponent() : nullptr;
        if (!OtherMesh || Other == &Actor || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Other) ||
            !(Other->GetActorLocation() - Actor.GetActorLocation()).IsNearlyZero() ||
            Other->GetActorRotation() != Actor.GetActorRotation() || OtherMesh->GetStaticMesh() != Mesh->GetStaticMesh() ||
            OtherMesh->GetRelativeScale3D() != Mesh->GetRelativeScale3D())
        {
            continue;
        }
        FFormatNamedArguments Arguments;
        Arguments.Add(TEXT("ActorName0"), FText::FromString(Actor.GetName()));
        Arguments.Add(TEXT("ActorName1"), FText::FromString(Other->GetName()));
        Out.Add(Message(EMessageSeverity::Warning, &Actor,
                        FText::Format(NSLOCTEXT("StaticMeshActor", "MapCheck_Message_SameLocation", "{ActorName0} is in the same location as {ActorName1}"), Arguments),
                        FMapErrors::SameLocation));
    }
}

// The sky light and sky atmosphere checks: an error on each of the caller's own that is active beside another active one
// of the caller's in the same world.
template <typename TComponent, typename FActive>
void Multiple(const TArray<AActor*>& Actors, FActive Active, const FText& Text, const FName Error, EMessageSeverity::Type Severity,
              TArray<TSharedRef<FTokenizedMessage>>& Out)
{
    for (AActor* Actor : Actors)
    {
        TArray<TComponent*> Components;
        Actor->GetComponents(Components);
        for (TComponent* Component : Components)
        {
            UWorld* World = Actor->GetWorld();
            if (!World || !Active(Component))
            {
                continue;
            }
            for (TObjectIterator<TComponent> It; It; ++It)
            {
                AActor* Owner = It->GetOwner();
                if (*It != Component && IsValid(*It) && Active(*It) && Owner && IsValid(Owner) && World->ContainsActor(Owner) &&
                    McpCapabilityPrincipal::ActiveRequestPermitsObject(Owner))
                {
                    Out.Add(Message(Severity, Actor, Text, Error));
                    break;
                }
            }
        }
    }
}

// Map_Check's light GUID check over the caller's own lights, in the check's order: a light whose static-shadowing light
// GUID an earlier one has, and that earlier one, each told of the other.
void MatchingLightGuids(const TArray<AActor*>& Actors, TArray<TSharedRef<FTokenizedMessage>>& Out)
{
    TMap<FGuid, ALight*> Seen;
    const FText Text = NSLOCTEXT("EditorEngine", "MapCheck_Message_MatchingLightGUID",
                                 "'{LightActor0}' has same light GUID as '{LightActor1}' (Duplicate and replace the orig with the new one)");
    for (AActor* Actor : Actors)
    {
        ALight* Light = Cast<ALight>(Actor);
        const ULightComponent* Component = Light ? Light->GetLightComponent() : nullptr;
        if (!Component || !Component->HasStaticShadowing())
        {
            continue;
        }
        ALight* Existing = Seen.FindRef(Component->LightGuid);
        if (!Existing)
        {
            Seen.Add(Component->LightGuid, Light);
            continue;
        }
        for (const TPair<ALight*, ALight*>& Pair : {TPair<ALight*, ALight*>(Light, Existing), TPair<ALight*, ALight*>(Existing, Light)})
        {
            FFormatNamedArguments Arguments;
            Arguments.Add(TEXT("LightActor0"), FText::FromString(Pair.Key->GetName()));
            Arguments.Add(TEXT("LightActor1"), FText::FromString(Pair.Value->GetName()));
            Out.Add(Message(EMessageSeverity::Warning, Pair.Key, FText::Format(Text, Arguments), FMapErrors::MatchingLightGUID));
        }
    }
}

// Map_Check's file name length check, over the levels of World the caller may be told of.
void LongFilenames(UWorld& World, TArray<TSharedRef<FTokenizedMessage>>& Out)
{
    const int32 MaxLength = FPlatformMisc::GetMaxPathLength();
    for (ULevel* Level : World.GetLevels())
    {
        FString Filename;
        if (!Level || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Level) ||
            !FPackageName::DoesPackageExist(Level->GetOutermost()->GetName(), &Filename) || FPaths::GetBaseFilename(Filename).Len() <= MaxLength)
        {
            continue;
        }
        FFormatNamedArguments Arguments;
        Arguments.Add(TEXT("Filename"), FText::FromString(FPaths::GetBaseFilename(Filename)));
        Arguments.Add(TEXT("FilenameLength"), FPaths::GetBaseFilename(Filename).Len());
        Arguments.Add(TEXT("MaxFilenameLength"), MaxLength);
        TSharedRef<FTokenizedMessage> Made = FTokenizedMessage::Create(EMessageSeverity::Warning);
        Made->AddToken(FTextToken::Create(FText::Format(NSLOCTEXT("EditorEngine", "MapCheck_Message_FilenameIsTooLongForCooking",
            "Filename is too long ({FilenameLength} characters) - this may interfere with cooking for consoles. Unreal filenames should be no longer than {MaxFilenameLength} characters. Filename value: {Filename}"),
            Arguments)));
        Made->AddToken(FMapErrorToken::Create(FMapErrors::FilenameIsTooLongForCooking));
        Out.Add(Made);
    }
}
} // namespace

bool Told(const FTokenizedMessage& Message)
{
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return true;
    }
    // A message that names no object is a note on the whole world (texture streaming to rebuild, BSP material references
    // to clean, a level's file name), counting every level's content: the caller's own level's file name is checked again
    // by OwnWorldWide. One that names an object is told when each object it names is the caller's and it is no message
    // the engine draws from other content.
    bool bNamesObject = false;
    for (const TSharedRef<IMessageToken>& Token : Message.GetMessageTokens())
    {
        if (Token->GetType() == EMessageToken::Object)
        {
            bNamesObject = true;
            if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(StaticCastSharedRef<FUObjectToken>(Token)->GetObject().Get()))
            {
                return false;
            }
        }
        else if (Token->GetType() == EMessageToken::Actor)
        {
            bNamesObject = true;
            const FString Path = StaticCastSharedRef<FActorToken>(Token)->GetActorPath();
            if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(Path)))
            {
                return false;
            }
        }
        else if (Token->GetType() == EMessageToken::Documentation &&
                 IsWorldWide(FName(*StaticCastSharedRef<FDocumentationToken>(Token)->GetPreviewExcerptName())))
        {
            return false;
        }
    }
    return bNamesObject;
}

TArray<TSharedRef<FTokenizedMessage>> OwnWorldWide(const TArray<AActor*>& Actors, UWorld* WholeMap,
                                                   TConstArrayView<TSharedRef<FTokenizedMessage>> Listed)
{
    TArray<TSharedRef<FTokenizedMessage>> Out;
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return Out;
    }
    TArray<AActor*> Own;
    for (AActor* Actor : Actors)
    {
        if (IsValid(Actor) && McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
        {
            Own.Add(Actor);
            if (AStaticMeshActor* MeshActor = Cast<AStaticMeshActor>(Actor))
            {
                SameLocation(*MeshActor, Out);
            }
        }
    }
    Multiple<USkyLightComponent>(Own, [](const USkyLightComponent* Sky) { return Sky->GetVisibleFlag() && Sky->bAffectsWorld; },
        NSLOCTEXT("SkyLightComponent", "MapCheck_Message_MultipleSkyLights", "Multiple sky lights are active, only one can be enabled per world."),
        FMapErrors::MultipleSkyLights, EMessageSeverity::Error, Out);
    Multiple<USkyAtmosphereComponent>(Own, [](const USkyAtmosphereComponent* Sky) { return Sky->GetVisibleFlag(); },
        NSLOCTEXT("SkyAtmosphereComponent", "MapCheck_Message_MultipleSkyAtmosphere", "Multiple sky atmosphere are active, only one can be enabled per world."),
        FMapErrors::MultipleSkyAtmospheres, EMessageSeverity::Error, Out);
    if (WholeMap)
    {
        MatchingLightGuids(Own, Out);
        LongFilenames(*WholeMap, Out);
    }
    Out.RemoveAll([&Listed](const TSharedRef<FTokenizedMessage>& Made)
        { return !Listed.ContainsByPredicate([&Made](const TSharedRef<FTokenizedMessage>& Each) { return Each->GetSeverity() == Made->GetSeverity(); }); });
    return Out;
}
} // namespace McpMapCheckReach
