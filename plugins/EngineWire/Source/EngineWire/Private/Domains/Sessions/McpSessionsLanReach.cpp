#include "Domains/Sessions/McpSessionsPrivate.h"

#include "Foundation/BridgeHelpers/Security/McpRedirectChain.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameMapsSettings.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/Package.h"

namespace
{
struct FWithheldOption
{
    const TCHAR* Key;
    const TCHAR* Does;
};

// Every travel option with which the engine loads something other than the URL's map and game mode, or records a file.
// The other options it reads only set the session up (listen, MaxPlayers, Name, SpectatorOnly, LAN, the time limits),
// and a key it does not read is for the game's own code, so those pass.
const FWithheldOption WithheldOptions[] = {
    // UEngine::Browse, before it looks at the URL's map; UWorld::SeamlessTravel reads restart too.
    {TEXT("closed"), TEXT("loads the project's default map in place of the one named")},
    {TEXT("failed"), TEXT("loads the project's default map in place of the one named")},
    {TEXT("restart"), TEXT("travels to the session's last URL in place of the one given")},
    // AGameModeBase::ProcessServerTravel.
    {TEXT("SeamlessTravel"), TEXT("loads the project's transition map on the way")},
    // UEngine::LoadMap.
    {TEXT("Mutator"), TEXT("loads the packages the project lists for that mutator")},
    {TEXT("DemoRec"), TEXT("records a replay, over an earlier one of that name")},
    // UWorld::Listen: the engine's own DemoNetDriver records a replay as it starts to listen.
    {TEXT("NetDriverDef"), TEXT("starts another net driver, the one that records replays among them")},
};

// The package of the class the engine loads for a game= value (UGameInstance::CreateGameModeForURL): the project's
// aliases first, then as StaticLoadObject reads a name, which takes what stands between the outermost quotes of export
// text (Class'/Game/X/GM.GM_C') and knows a native package by its short name (Engine.GameModeBase).
FString GameModePackage(const FString& GameParam)
{
    FString ClassPath = UGameMapsSettings::GetGameModeForName(GameParam);
    ConstructorHelpers::StripObjectClass(ClassPath);
    const FString Package = FPackageName::ObjectPathToPackageName(ClassPath);
    const FName* Native = Package.Len() < NAME_SIZE ? FPackageName::FindScriptPackageName(FName(*Package)) : nullptr;
    return Native ? Native->ToString() : Package;
}

// Whether the caller may start the game mode in Package. The load follows a redirector there to the class it stands for.
bool PermitsGameMode(const FString& Package)
{
    using namespace McpCapabilityPrincipal;
    return ActiveRequestPermitsReference(Package) &&
        McpRedirectChain::Follow(Package, ActiveRequestPermitsReference) == McpRedirectChain::EVerdict::Ends;
}
}

FString McpLanOptionRefusal(const FString& TravelURL)
{
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return FString();
    }
    // FURL's constructor takes "?-Name" as an order to drop Name, from the project's [DefaultPlayer] settings on disk
    // too, so this is looked for in the text, before any FURL is made of it.
    const int32 Removal = TravelURL.Find(TEXT("?-"), ESearchCase::CaseSensitive);
    if (Removal != INDEX_NONE)
    {
        FString Option = TravelURL.Mid(Removal + 1);
        int32 End = INDEX_NONE;
        if (Option.FindChar(TEXT('?'), End))
        {
            Option.LeftInline(End);
        }
        return FString::Printf(TEXT("travelOptions '%s' is not for a caller held to paths: an option that starts with '-' is removed ")
                               TEXT("from the project's player settings. Nothing was travelled to."), *Option);
    }
    const FURL Url(nullptr, *TravelURL, TRAVEL_Absolute);
    for (const FWithheldOption& Option : WithheldOptions)
    {
        if (Url.HasOption(Option.Key))
        {
            return FString::Printf(TEXT("travelOptions '%s' is not for a caller held to paths: it %s. Nothing was travelled to."),
                                   Option.Key, Option.Does);
        }
    }
    return FString();
}

FString McpLanTravelRefusal(const FString& MapName, const FString& MapPath, const FString& TravelURL)
{
    using namespace McpCapabilityPrincipal;
    if (!ActiveRequestIsPathRestricted())
    {
        return FString();
    }
    // FURL takes a map that is no package path as a file (LoadPackage loads it), a bare name (the first map of that name
    // in the registry, whoever's) or a server's address, so whether such a map is the caller's would turn on what
    // exists. A package path holds no ':' or '.', so the URL's map is the path itself. An engine map is not the caller's
    // either: a Play session on one is withheld from it, so it could not stop what it hosts.
    if (!FPackageName::IsValidLongPackageName(MapPath) || !ActiveRequestPermitsPath(MapPath))
    {
        return FString::Printf(TEXT("mapName '%s' is not a map inside this caller's paths named by its package path (/Game/...): a caller ")
                               TEXT("held to paths hosts one of its own maps. Nothing was hosted."), *MapName);
    }
    const FString OptionRefusal = McpLanOptionRefusal(TravelURL);
    if (!OptionRefusal.IsEmpty())
    {
        return OptionRefusal;
    }
    // UGameInstance::CreateGameModeForURL: each option overwrites what an earlier game= set.
    const FURL Url(nullptr, *TravelURL, TRAVEL_Absolute);
    FString GameParam;
    for (const FString& Option : Url.Op)
    {
        FParse::Value(*Option, TEXT("GAME="), GameParam);
    }
    if (GameParam.IsEmpty() || PermitsGameMode(GameModePackage(GameParam)))
    {
        return FString();
    }
    return FString::Printf(TEXT("travelOptions game=%s starts a game mode outside this caller's paths: a caller held to paths hosts with ")
                           TEXT("a game mode inside them or the engine's. Nothing was hosted."), *GameParam);
}

bool McpLanNamesServer(const FString& HostAndPort)
{
    const FURL Url(nullptr, *HostAndPort, TRAVEL_Absolute);
    return Url.Valid && Url.IsInternal() && !Url.Host.IsEmpty();
}

bool McpLanMapMissing(const FString& MapPath)
{
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return false;
    }
    if (MapPath.Len() >= NAME_SIZE)
    {
        return true;
    }
    // A map open or made in this session and never saved is in no file.
    UPackage* Loaded = FindPackage(nullptr, *MapPath);
    if (Loaded && IsValid(UWorld::FindWorldInPackage(Loaded)))
    {
        return false;
    }
    // The travel would follow a redirector to the map it stands for. Reading the chain also has the registry read a file
    // it has not discovered yet.
    FString Target;
    if (McpRedirectChain::Read(MapPath, Target) != McpRedirectChain::EHop::None)
    {
        return true;
    }
    TArray<FAssetData> Assets;
    FAssetRegistryModule::GetRegistry().GetAssetsByPackageName(FName(*MapPath), Assets);
    return !Assets.ContainsByPredicate([](const FAssetData& Asset) { return Asset.GetClass() == UWorld::StaticClass(); });
}
