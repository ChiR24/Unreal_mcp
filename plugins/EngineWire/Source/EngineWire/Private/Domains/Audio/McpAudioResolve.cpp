#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Domains/Audio/McpAudioPrivate.h"
#include "Engine/Level.h"

namespace McpAudioHandlers
{
namespace
{
// An audio asset by path or by name. A path (anything with a '/') loads directly, under whichever content mount it
// names; a bare name is the first asset of one of Classes under /Game with that name, case ignored, inside a
// path-restricted caller's prefixes. Only an asset that IsA Wanted counts.
UObject* ResolveAudioAsset(const FString& Path, std::initializer_list<UClass*> Classes, UClass* Wanted)
{
	if (Path.IsEmpty())
		return nullptr;
	// Only /Game and /Engine paths were loaded, so a sound under a plugin's or a game feature's mount read as missing.
	if (Path.Contains(TEXT("/")))
	{
		UObject* Direct = McpLoadAsset(Path);
		return Direct && Direct->IsA(Wanted) ? Direct : nullptr;
	}

	const FString AssetName = FPaths::GetBaseFilename(Path);
	FARFilter Filter;
	for (UClass* Class : Classes)
	{
		MCP_AR_FILTER_ADD_CLASS(Filter, Class);
	}
	Filter.bRecursivePaths = true;
	Filter.PackagePaths.Add(TEXT("/Game"));
	TArray<FAssetData> AssetData;
	FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().GetAssets(Filter, AssetData);
	for (const FAssetData& Data : AssetData)
	{
		if (Data.AssetName.ToString().Equals(AssetName, ESearchCase::IgnoreCase) &&
			McpCapabilityPrincipal::ActiveRequestPermitsPath(Data.PackageName.ToString()))
		{
			UObject* Found = Data.GetAsset();
			if (Found && Found->IsA(Wanted))
				return Found;
		}
	}
	return nullptr;
}
} // namespace

USoundBase* ResolveSoundAsset(const FString& SoundPath)
{
	USoundBase* Sound = Cast<USoundBase>(
		ResolveAudioAsset(SoundPath, {USoundWave::StaticClass(), USoundCue::StaticClass()}, USoundBase::StaticClass()));
	// A bare name went through the registry search: say what it resolved to, or that nothing matched.
	if (!SoundPath.IsEmpty() && !SoundPath.Contains(TEXT("/")))
	{
		if (Sound)
		{
			UE_LOG(LogMcpAudioHandlers, Log, TEXT("Resolved sound '%s' to '%s'"), *SoundPath, *Sound->GetPathName());
		}
		else
		{
			UE_LOG(LogMcpAudioHandlers, Warning, TEXT("Sound asset '%s' not found."), *SoundPath);
		}
	}
	return Sound;
}

USoundMix* ResolveSoundMix(const FString& MixPath)
{
	return Cast<USoundMix>(ResolveAudioAsset(MixPath, {USoundMix::StaticClass()}, USoundMix::StaticClass()));
}

USoundClass* ResolveSoundClass(const FString& ClassPath)
{
	return Cast<USoundClass>(ResolveAudioAsset(ClassPath, {USoundClass::StaticClass()}, USoundClass::StaticClass()));
}

USoundBase* LoadSoundOrReply(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
	const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
	FString SoundPath;
	if (!Payload->TryGetStringField(TEXT("soundPath"), SoundPath) || SoundPath.IsEmpty())
	{
		Self->SendAutomationError(RequestingSocket, RequestId, TEXT("soundPath required"), TEXT("INVALID_ARGUMENT"));
		return nullptr;
	}
	USoundBase* Sound = ResolveSoundAsset(SoundPath);
	if (!Sound)
	{
		Self->SendAutomationError(RequestingSocket, RequestId, TEXT("Sound asset not found"), TEXT("ASSET_NOT_FOUND"));
	}
	return Sound;
}

UWorld* McpAudioEditorWorldOrReply(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
	const FString& RequestId)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World)
	{
		Self->SendAutomationError(RequestingSocket, RequestId, GEditor ? TEXT("No World Context") : TEXT("No editor is running."), GEditor ? TEXT("NO_WORLD") : TEXT("NO_EDITOR"));
	}
	return World;
}

UWorld* McpAudioOwnLevelOrReply(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket, const FString& RequestId)
{
	UWorld* World = McpAudioEditorWorldOrReply(Self, RequestingSocket, RequestId);
	if (!World)
	{
		return nullptr;
	}
	// The request names a folder or a prefix, never a level, so every level of the world is checked here: these handlers
	// read the whole world (its actors by tag, its collision by trace, as the editor's actor iterator walks it, level by
	// level), a loaded sublevel's as much as the open level's, and place their own actors in the current level.
	TArray<ULevel*> Levels = World->GetLevels();
	Levels.AddUnique(World->GetCurrentLevel());
	for (const ULevel* Level : Levels)
	{
		// The refusal names no level: another team's level is theirs, and its name and that it is loaded are not this
		// caller's to learn.
		if (Level && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Level))
		{
			Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("A %s of the open world is outside this caller's paths. Nothing was read or changed."),
				Level == World->PersistentLevel ? TEXT("persistent level") : TEXT("loaded sublevel")), TEXT("PATH_NOT_PERMITTED"));
			return nullptr;
		}
	}
	return World;
}

void McpAudioLatentReply(const TWeakObjectPtr<UEngineWireSubsystem>& Self, const FString& RequestId, const FString& Action, TFunction<void(UEngineWireSubsystem&)> Work)
{
	if (UEngineWireSubsystem* Owner = Self.Get())
	{
		Owner->RunLatentReply(RequestId, Action, [Owner, Work = MoveTemp(Work)]() { Work(*Owner); });
	}
}
}
