// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics record_sim_cache: the regression run a build farm repeats. From the editor it starts its own Play
// on a fixed engine step, puts a Chaos cache manager over the actors named as soon as play has begun, records them for
// some seconds of game time, ends Play, saves the cache collection, and answers verify_sim_cache's checks on it; given
// a baseline collection, every recorded cache is also compared with the baseline's cache of the same name. The same
// scene recorded twice on the same build matches; a change to the scene, the physics or the engine shows as a
// difference, with when it began and which particle strays most.

#include "SimCache/McpSimCache.h"

#if MCP_HAS_SIM_CACHE
#include "AssetRegistry/AssetRegistryModule.h"
#include "Chaos/CacheCollection.h"
#include "Chaos/CacheManagerActor.h"
#include "Containers/Ticker.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/PackageName.h"
#include "PackageTools.h"
#include "UObject/StrongObjectPtr.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

namespace McpSimCache
{
namespace
{
enum class EPhase : uint8 { Starting, Recording, Ending };

struct FRun : TSharedFromThis<FRun>
{
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	TArray<FString> Actors;
	TStrongObjectPtr<UChaosCacheCollection> Collection;
	TStrongObjectPtr<UChaosCacheCollection> Baseline;
	TWeakObjectPtr<AChaosCacheManager> Manager;
	double Seconds = 3.0;
	double RecordedSeconds = 0.0;  // game time recorded: short of Seconds when the wall-time cap stopped it
	double Tolerance = 1.0;
	double MaxSpeed = 10000.0;
	bool bSave = true;
	bool bNewCollection = false;  // made by this run: removed again when the run fails
	TArray<FString> Replaced;     // caches of the collection this run records over
	EPhase Phase = EPhase::Starting;
	double StartReal = 0.0;
	double StartGame = 0.0;
	FMcpEditorRunHold Hold;
	FString Failure;
	FString FailureCode;
};
bool GRecording = false;  // one run at a time: a second would end this one's Play

UPrimitiveComponent* CacheableComponent(AActor& Actor)
{
	TArray<UPrimitiveComponent*> Components;
	Actor.GetComponents(Components);
	UPrimitiveComponent** Found = Components.FindByPredicate([](const UPrimitiveComponent* Each) { return Each && Cacheable(*Each); });
	return Found ? *Found : nullptr;
}

void Fail(FRun& Run, const FString& Message, const TCHAR* Code)
{
	Run.Failure = Message;
	Run.FailureCode = Code;
	Run.Phase = EPhase::Ending;
	if (AChaosCacheManager* Manager = Run.Manager.Get())
	{
		StopRecording(*Manager);
	}
	if (GEditor->IsPlaySessionRequestQueued())
	{
		GEditor->CancelRequestPlaySession();
	}
	else if (McpHandlerUtils::IsPlaySessionRunning())
	{
		GEditor->RequestEndPlayMap();
	}
}

void Begin(FRun& Run, UWorld& World)
{
	McpPlaySession::NoteStarted(&World);
	AChaosCacheManager* Manager = World.SpawnActor<AChaosCacheManager>();
	Run.Manager = Manager;
	if (!Manager)
	{
		return Fail(Run, TEXT("The cache manager could not be spawned in the game."), TEXT("SPAWN_FAILED"));
	}
	Manager->CacheCollection = Run.Collection.Get();  // a new manager observes nothing yet, so nothing else to reset
#if MCP_HAS_CHAOS_CACHE_MANAGER_START
	Manager->SetCacheMode(ECacheMode::Record);  // before observing: switching modes resets what it observes
#else
	Manager->CacheMode = ECacheMode::Record;
#endif
	for (const FString& Label : Run.Actors)
	{
		AActor* Actor = FindActorByNameInWorldForMcp(&World, Label, false);
		UPrimitiveComponent* Component = Actor ? CacheableComponent(*Actor) : nullptr;
		if (!Component)
		{
			return Fail(Run, FString::Printf(TEXT("'%s' has no cacheable component in the game."), *Label), TEXT("NOT_CACHEABLE"));
		}
		Observe(*Manager, *Component, FName(*Label));
	}
	StartRecording(*Manager);
	Run.StartGame = World.GetTimeSeconds();
	Run.Phase = EPhase::Recording;
}

void Answer(FRun& Run)
{
	UEngineWireSubsystem* Bridge = Run.Bridge.Get();
	if (!Bridge)
	{
		return;
	}
	Bridge->ClearAutomationRequestCancellation(Run.RequestId);
	if (!Run.Failure.IsEmpty())
	{
		// A failed or cancelled run leaves the collection as it was: one it made is removed, and one that was there (saved,
		// as the start required) is read back from disk, so no cache is left part re-recorded.
		FString Restore;
		if (UChaosCacheCollection* Collection = Run.Collection.Get())
		{
			UPackage* Package = Collection->GetPackage();
			Run.Collection.Reset();
			if (Run.bNewCollection)
			{
				McpSafeOperations::McpDeleteAssetAndFile(Collection->GetPathName());
			}
			else if (Package && Package->IsDirty())
			{
				FText ReloadError;
				TArray<UPackage*> Reload{Package};
				if (!UPackageTools::ReloadPackages(Reload, ReloadError, EReloadPackagesInteractionMode::AssumePositive))
				{
					Restore = FString::Printf(TEXT(" The collection could not be read back from disk (%s); its caches may be part re-recorded."), *ReloadError.ToString());
				}
			}
		}
		Bridge->SendAutomationError(Run.Socket, Run.RequestId, Run.Failure + Restore, *Run.FailureCode);
		return;
	}
	UChaosCacheCollection& Collection = *Run.Collection;
	Collection.MarkPackageDirty();
	const bool bSaved = Run.bSave && McpSafeAssetSave(&Collection);
	TArray<FCache> Recorded;
	for (const FString& Label : Run.Actors)
	{
		Recorded.Append(ReadAll(Collection, Label));
	}
	const TSharedPtr<FJsonObject> Result = Verify(Collection.GetPathName(), Recorded, Run.MaxSpeed);
	Result->SetStringField(TEXT("collectionPath"), Collection.GetPathName());
	Result->SetNumberField(TEXT("recordedSeconds"), McpFindings::Round(Run.RecordedSeconds, 0.001));
	Result->SetNumberField(TEXT("requestedSeconds"), Run.Seconds);
	Result->SetBoolField(TEXT("stoppedEarly"), Run.RecordedSeconds < Run.Seconds - 1.0e-3);
	Result->SetBoolField(TEXT("saved"), bSaved);
	Result->SetArrayField(TEXT("replacedCaches"), McpHandlerUtils::ToJsonStringArray(Run.Replaced));
	FString Regression = TEXT("no baseline");
	if (Run.Baseline.IsValid())
	{
		TArray<FCache> Base;
		for (const FString& Label : Run.Actors)
		{
			Base.Append(ReadAll(*Run.Baseline, Label));
		}
		const TSharedPtr<FJsonObject> Against = MakeShared<FJsonObject>();
		Against->SetStringField(TEXT("baseline"), Run.Baseline->GetPathName());
		AddComparison(*Against, Base, Recorded, Run.Tolerance);
		Result->SetObjectField(TEXT("regression"), Against);
		Regression = FString::Printf(TEXT("against the baseline, largest gap %.3f cm: %s"), Against->GetNumberField(TEXT("maxErrorCm")), *Against->GetStringField(TEXT("verdict")));
		if (Result->GetStringField(TEXT("verdict")) == TEXT("ok") && Against->GetStringField(TEXT("verdict")) != TEXT("matches"))
		{
			Result->SetStringField(TEXT("verdict"), TEXT("differs"));
		}
	}
	Bridge->SendAutomationResponse(Run.Socket, Run.RequestId, true, FString::Printf(TEXT("Recorded %d caches over %.1f s into %s; %s (%s)."), Recorded.Num(), Run.RecordedSeconds,
		*Collection.GetPathName(), *Result->GetStringField(TEXT("verdict")), *Regression), Result);
}

// One editor frame of the run; false once it has answered.
bool Step(FRun& Run, bool bCancelled)
{
	UWorld* World = McpHandlerUtils::GetPlayWorld();
	const double Real = FPlatformTime::Seconds() - Run.StartReal;
	if (bCancelled && Run.Phase != EPhase::Ending)
	{
		Fail(Run, TEXT("Cancelled."), TEXT("CANCELLED"));
	}
	else if (Run.Phase == EPhase::Starting && World && World->HasBegunPlay())
	{
		Begin(Run, *World);
	}
	else if (Run.Phase == EPhase::Starting && Real > 30.0)
	{
		Fail(Run, TEXT("Play did not start in time."), TEXT("PLAY_TIMEOUT"));
	}
	else if (Run.Phase == EPhase::Recording && (!World || !Run.Manager.IsValid()))
	{
		Fail(Run, TEXT("Play stopped before the recording ended."), TEXT("PLAY_STOPPED"));
	}
	else if (Run.Phase == EPhase::Recording && (World->GetTimeSeconds() - Run.StartGame >= Run.Seconds || Real > Run.Seconds * 30.0 + 60.0))
	{
		Run.RecordedSeconds = World->GetTimeSeconds() - Run.StartGame;
		StopRecording(*Run.Manager);
		Run.Manager->Destroy();
		Run.Phase = EPhase::Ending;
		GEditor->RequestEndPlayMap();
	}
	if (Run.Phase != EPhase::Ending || (World && Real < Run.Seconds * 30.0 + 120.0))
	{
		return true;
	}
	EndEditorRunForMcp(Run.Hold);
	GRecording = false;
	// Saved (or put back) as the request: the caller's paths, save checks, undo and change journal hold for the collection.
	if (UEngineWireSubsystem* Bridge = Run.Bridge.Get())
	{
		Bridge->RunLatentReply(Run.RequestId, TEXT("animation_physics record_sim_cache"), [Shared = Run.AsShared()]() { Answer(*Shared); });
	}
	return false;
}

UChaosCacheCollection* CollectionAt(const FString& Path, FString& Error)
{
	if (!FPackageName::IsValidLongPackageName(Path))
	{
		Error = FString::Printf(TEXT("'%s' is not a content path for the collection."), *Path);
		return nullptr;
	}
	if (UChaosCacheCollection* Existing = LoadCollection(Path))
	{
		return Existing;
	}
	if (FPackageName::DoesPackageExist(Path))
	{
		Error = FString::Printf(TEXT("'%s' holds an asset that is not a Chaos cache collection."), *Path);
		return nullptr;
	}
	FString Code;
	UChaosCacheCollection* Created = McpNewObjectInNewPackage<UChaosCacheCollection>(Path, FName(*FPackageName::GetShortName(Path)), Error, Code);
	if (!Created)
	{
		return nullptr;
	}
	FAssetRegistryModule::AssetCreated(Created);
	return Created;
}
} // namespace

bool HandleRecordSimCache(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const TCHAR* const PlayMessage = TEXT("Stop Play first: the recording starts its own Play so that it begins on the first frame.");
	// A Play request queued, or this recorder's own Play, is Play too.
	if (GEditor->IsPlaySessionRequestQueued() || GRecording)
	{
		Bridge.SendAutomationError(Socket, RequestId, PlayMessage, TEXT("PIE_ACTIVE"));
		return true;
	}
	const McpHandlerUtils::FEditorEdit Edit = McpHandlerUtils::EditorEdit(true, PlayMessage);
	if (Edit.Code)
	{
		Bridge.SendAutomationError(Socket, RequestId, Edit.Message, Edit.Code);
		return true;
	}
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	Run->Actors = McpGetStringListField(Payload, TEXT("actorNames"), TEXT("actorName"));
	if (Run->Actors.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Name the simulating actors to record (actorNames)."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	for (FString& Label : Run->Actors)
	{
		AActor* Actor = FindActorByNameInWorldForMcp(Edit.World, Label, false);
		if (!Actor || !CacheableComponent(*Actor))
		{
			Bridge.SendAutomationError(Socket, RequestId, Actor ? FString::Printf(TEXT("'%s' has no component a Chaos cache can record (a geometry collection, a simulating mesh, cloth or flesh)."), *Label)
				: FString::Printf(TEXT("No actor '%s' in the level."), *Label), Actor ? TEXT("NOT_CACHEABLE") : TEXT("NOT_FOUND"));
			return true;
		}
		Label = Actor->GetActorLabel();
	}
	const FString Path = GetJsonStringField(Payload, TEXT("collectionPath"), TEXT("/Game/SimCaches/SC_") + Run->Actors[0]);
	const FString BasePath = GetJsonStringField(Payload, TEXT("baselinePath"));
	if (!BasePath.IsEmpty())
	{
		Run->Baseline.Reset(LoadCollection(BasePath));
		if (!Run->Baseline.IsValid() || Run->Baseline->GetPackage()->GetName() == Path)
		{
			Bridge.SendAutomationError(Socket, RequestId, Run->Baseline.IsValid() ? TEXT("The baseline is the collection being recorded: give collectionPath another path.")
				: *FString::Printf(TEXT("'%s' is not a Chaos cache collection."), *BasePath), Run->Baseline.IsValid() ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
			return true;
		}
	}
	// The collection is written and saved: refused outside the caller's folders and in engine content.
	if (McpSafeOperations::IsEngineContentPackage(Path) || !McpCapabilityPrincipal::ActiveRequestPermitsPath(Path))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is engine content or outside this caller's paths. Nothing was recorded."), *Path), TEXT("PATH_NOT_PERMITTED"));
		return true;
	}
	const bool bExisted = FPackageName::DoesPackageExist(Path) || FindPackage(nullptr, *Path) != nullptr;
	FString Error;
	Run->Collection.Reset(CollectionAt(Path, Error));
	if (!Run->Collection.IsValid())
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
		return true;
	}
	// A failed run reads an existing collection back from disk, which would also drop edits not yet saved: those are
	// saved or discarded by the user first.
	if (bExisted && Run->Collection->GetPackage()->IsDirty())
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has unsaved changes: save or discard them first, so a failed recording can put it back. Nothing was recorded."), *Path), TEXT("COLLECTION_UNSAVED"));
		return true;
	}
	Run->bNewCollection = !bExisted;
	for (const UChaosCache* Cache : Run->Collection->GetCaches())
	{
		if (Cache && Run->Actors.Contains(Cache->GetName()))
		{
			Run->Replaced.Add(Cache->GetName());
		}
	}
	Run->Bridge = &Bridge;
	Run->RequestId = RequestId;
	Run->Socket = Socket;
	Run->Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), 3.0), 0.1, 60.0);
	Run->Tolerance = FMath::Max(GetJsonNumberField(Payload, TEXT("toleranceCm"), 1.0), 0.0);
	Run->MaxSpeed = FMath::Max(GetJsonNumberField(Payload, TEXT("maxSpeedCmS"), 10000.0), 1.0);
	Run->bSave = GetJsonBoolField(Payload, TEXT("save"), true);
	Run->StartReal = FPlatformTime::Seconds();
	// A fixed engine step, so every run steps the solver through the same frames.
	Run->Hold = BeginEditorRunForMcp();
	HoldFixedStepForMcp(Run->Hold, FMath::Clamp(GetJsonNumberField(Payload, TEXT("fps"), 60.0), 10.0, 240.0));
	GRecording = true;
	McpPlaySession::RequestPlay();
	const TSharedRef<bool> bCancelled = MakeShared<bool>(false);
	Bridge.RegisterAutomationRequestCancellation(RequestId, [bCancelled]() { *bCancelled = true; });
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run, bCancelled](float) { return Step(*Run, *bCancelled); }));
	return true;
}
} // namespace McpSimCache
#endif
