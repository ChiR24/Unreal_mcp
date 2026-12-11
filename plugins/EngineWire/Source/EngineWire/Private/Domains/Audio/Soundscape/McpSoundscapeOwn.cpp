// Copyright (c) 2025 EngineWire Contributors

// What the soundscape and sweetener compilers share about their inputs and outputs: a number read only when it is in
// its range, the open map as a folder name for their default outputs, and what else uses an output they would rewrite.

#include "Domains/Audio/Soundscape/McpSoundscape.h"

#include "Dom/JsonObject.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Misc/Paths.h"

namespace McpSoundscape
{
bool ReadNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, double Min, double Max, bool bWhole, double& InOut, FString& OutError, const FString& Where)
{
    const TSharedPtr<FJsonValue> Value = Object.IsValid() ? Object->TryGetField(Field) : nullptr;
    if (!Value.IsValid())
    {
        return true;
    }
    double Number = 0.0;
    // Compared before it is converted to anything: a value past every range (or NaN) is refused, never cast.
    const bool bNumber = Value->Type == EJson::Number && Value->TryGetNumber(Number) && FMath::IsFinite(Number);
    if (!bNumber || !(Number >= Min && Number <= Max) || (bWhole && Number != FMath::RoundToDouble(Number)))
    {
        OutError = FString::Printf(TEXT("%s%s is %s from %s to %s (it is %s)."), *Where, Field, bWhole ? TEXT("a whole number") : TEXT("a number"), *LexToString(Min), *LexToString(Max),
                                   bNumber ? *LexToString(Number) : TEXT("not a finite number"));
        return false;
    }
    InOut = Number;
    return true;
}

FString MapFolder(const UWorld& World)
{
    // The whole package path, so two maps of one name in two folders keep apart: /Game/Maps/Arena is Game_Maps_Arena.
    return FPaths::MakeValidFileName(World.GetOutermost()->GetName().RightChop(1).Replace(TEXT("/"), TEXT("_")), TEXT('_'));
}

TArray<FString> OtherUsers(UWorld& World, const TArray<UObject*>& Assets, const FName& Tag)
{
    TArray<FString> Users, Own, Levels;
    for (const UObject* Asset : Assets)
    {
        Own.Add(Asset->GetOutermost()->GetName());
    }
    // The world's levels are read actor by actor below (what their files hold is what they now hold, or was replaced).
    for (const ULevel* Level : World.GetLevels())
    {
        if (Level)
        {
            Levels.Add(Level->GetOutermost()->GetName());
            for (const FString& Path : ULevel::GetExternalActorsPaths(Level->GetOutermost()->GetName()))
            {
                Levels.Add(Path + TEXT("/"));
            }
        }
    }
    const auto InWorld = [&Levels](const FString& Package)
    { return Levels.ContainsByPredicate([&Package](const FString& Each) { return Package == Each || (Each.EndsWith(TEXT("/")) && Package.StartsWith(Each)); }); };
    // A user outside the caller's paths is counted, not named.
    const auto Name = [](const FString& Package)
    { return McpCapabilityPrincipal::ActiveRequestPermitsPath(Package) ? Package : FString(TEXT("an asset outside this caller's paths")); };
    // Saved users, from the asset registry: another asset (a sound whose class this is) or another map's actors.
    for (const FString& OwnPackage : Own)
    {
        TArray<FAssetIdentifier> Refs;
        FAssetRegistryModule::GetRegistry().GetReferencers(FAssetIdentifier(FName(*OwnPackage)), Refs, UE::AssetRegistry::EDependencyCategory::Package);
        for (const FAssetIdentifier& Ref : Refs)
        {
            const FString Package = Ref.PackageName.ToString();
            if (!Package.IsEmpty() && !Own.Contains(Package) && !InWorld(Package))
            {
                Users.AddUnique(Name(Package));
            }
        }
    }
    // Users in memory: an actor of this world that is not the compile's own, or another loaded asset not yet saved.
    TArray<UObject*> Referencees;
    for (UObject* Asset : Assets)
    {
        Referencees.Add(Asset);
    }
    for (const UObject* User : FReferencerFinder::GetAllReferencers(Referencees, nullptr))
    {
        const AActor* Actor = IsValid(User) ? (Cast<AActor>(User) ? Cast<AActor>(User) : User->GetTypedOuter<AActor>()) : nullptr;
        if (Actor && Actor->GetWorld() == &World)
        {
            if (!Actor->Tags.Contains(Tag))
            {
                Users.AddUnique(Actor->GetActorLabel());
            }
            continue;
        }
        const UPackage* Package = IsValid(User) ? McpReferencerPackage(User) : nullptr;
        const FString PackageName = Package ? Package->GetName() : FString();
        if (Package && Package != GetTransientPackage() && !Package->HasAnyFlags(RF_Transient) && !PackageName.StartsWith(TEXT("/Engine/Transient")) && !Own.Contains(PackageName))
        {
            Users.AddUnique(Name(PackageName));
        }
    }
    return Users;
}
} // namespace McpSoundscape
