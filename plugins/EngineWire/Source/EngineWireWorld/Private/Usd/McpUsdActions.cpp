// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset verify_usd, open_usd_stage and sync_usd_stage (McpUsdActions.h). The live forms answer a moment after they
// act, so the USD Stage actor has applied what its stage told it (a load, a reload) before the level is compared.

#include "Usd/McpUsdActions.h"

#include "Containers/Ticker.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "McpUsdBridge.h"
#include "Misc/Paths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpUsdActions
{
namespace
{
TArray<TSharedPtr<FJsonValue>> Strings(const TArray<FString>& Values, int32 Max = 50)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (int32 Index = 0; Index < Values.Num() && Index < Max; ++Index)
	{
		Out.Add(MakeShared<FJsonValueString>(Values[Index]));
	}
	return Out;
}

FString ResolveFile(const FString& File)
{
	return File.IsEmpty() ? FString() : FPaths::ConvertRelativePathToFull(FPaths::IsRelative(File) ? FPaths::Combine(FPaths::ProjectDir(), File) : File);
}

// A USD file from another tool may lie anywhere on disk; a path-restricted caller reads and opens only files inside the
// project folder (a stage opened is later written back to its files by sync_usd_stage).
bool RefusedForCaller(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& Path)
{
	if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted() || FPaths::IsUnderDirectory(Path, FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())))
	{
		return false;
	}
	Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is outside the project folder, and this caller reads only files inside it."), *Path), TEXT("PATH_NOT_PERMITTED"));
	return true;
}

IMcpUsdBridge* Usd(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bStage)
{
	IMcpUsdBridge* Found = IMcpUsdBridge::Get();
	if (!Found || (bStage && !Found->HasStageActor()))
	{
		// The OpenUSD reader is the EngineWireUSD bridge plugin's: off, or on without an OpenUSD SDK for this platform.
		const TSharedPtr<IPlugin> Reader = IPluginManager::Get().FindPlugin(TEXT("EngineWireUSD"));
		const TCHAR* NoReader = Reader.IsValid() && Reader->IsEnabled()
			? TEXT("EngineWire's OpenUSD bridge (EngineWireUSD) is on, but this engine ships no OpenUSD SDK for this platform, so it reads nothing.")
			: TEXT("EngineWire's OpenUSD bridge (EngineWireUSD) is off: enable_plugin USDCore turns it on with USDCore, and both load at the editor's next start.");
		Bridge.SendAutomationError(Socket, RequestId, !Found ? NoReader
			: TEXT("EngineWire's USD stage bridge (EngineWireUSDStage) is off: enable_plugin USDImporter turns it on with USDImporter, and both load at the editor's next start."), !Found ? TEXT("USD_NOT_BUILT") : TEXT("USD_STAGE_NOT_BUILT"));
		return nullptr;
	}
	return Found;
}

void Send(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Lead, const TSharedPtr<FJsonObject>& Out)
{
	TArray<FString> Names;
	for (const TSharedPtr<FJsonValue>& Each : Out->GetArrayField(TEXT("problems")))
	{
		Names.Add(Each->AsObject()->GetStringField(TEXT("check")));
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %s; %d note(s)."), *Lead, Names.IsEmpty() ? TEXT("holds up")
		: *FString::Printf(TEXT("has problems (%s)"), *FString::Join(Names, TEXT(", "))), Out->GetArrayField(TEXT("notes")).Num()), Out);
}

// Verifies the actor's stage (file and live checks) and replies, a quarter second of editor time later: inside the
// request's brackets again (principal, change watch, undo block, journal), which a reply sent from the ticker would skip.
void ReplyLiveLater(UEngineWireSubsystem& Bridge, const FString& RequestId, const TCHAR* Action, TSharedPtr<FMcpBridgeWebSocket> Socket, AActor& Actor, const FString& Lead, const TSharedPtr<FJsonObject>& Extra)
{
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBridge = TWeakObjectPtr<UEngineWireSubsystem>(&Bridge), RequestId, Label = FString(Action), Socket, WeakActor = TWeakObjectPtr<AActor>(&Actor), Lead, Extra](float)
	{
		UEngineWireSubsystem* Bridge = WeakBridge.Get();
		if (!Bridge)
		{
			return false;
		}
		Bridge->RunLatentReply(RequestId, Label, [Bridge, RequestId, Socket, WeakActor, Lead, Extra]()
		{
			AActor* Actor = WeakActor.Get();
			IMcpUsdBridge* Found = IMcpUsdBridge::Get();
			if (!Actor || !Found)
			{
				Bridge->SendAutomationError(Socket, RequestId, TEXT("The USD Stage actor was deleted before it could be checked."), TEXT("NOT_FOUND"));
				return;
			}
			FMcpUsdReport Report;
			Found->VerifyLive(*Actor, Report);
			const TSharedPtr<FJsonObject> Out = ToJson(Report);
			Out->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
			for (const auto& Each : Extra->Values)
			{
				Out->SetField(Each.Key, Each.Value);
			}
			Send(*Bridge, RequestId, Socket, Lead, Out);
		});
		return false;
	}), 0.25f);
}
} // namespace

TSharedPtr<FJsonObject> ToJson(const FMcpUsdReport& Report)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Rows[2];
	for (const FMcpUsdFinding& Each : Report.Findings)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("check"), Each.Check);
		Row->SetNumberField(TEXT("count"), Each.Count);
		Row->SetStringField(TEXT("text"), Each.Text);
		Row->SetArrayField(TEXT("at"), Strings(Each.At, 10)); // the first 10 places; count is every one
		Rows[Each.bProblem ? 0 : 1].Add(MakeShared<FJsonValueObject>(Row));
	}
	Out->SetStringField(TEXT("verdict"), Rows[0].IsEmpty() ? TEXT("ok") : TEXT("problems"));
	for (const TPair<FString, FString>& Each : Report.Strings)
	{
		Out->SetStringField(Each.Key, Each.Value);
	}
	for (const TPair<FString, double>& Each : Report.Numbers)
	{
		Out->SetNumberField(Each.Key, Each.Value);
	}
	if (!Report.Layers.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Layers;
		for (const TPair<FString, FString>& Each : Report.Layers)
		{
			const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("layer"), Each.Key);
			Row->SetStringField(TEXT("state"), Each.Value);
			Layers.Add(MakeShared<FJsonValueObject>(Row));
		}
		Out->SetArrayField(TEXT("layerStates"), Layers);
	}
	Out->SetArrayField(TEXT("problems"), Rows[0]);
	Out->SetArrayField(TEXT("notes"), Rows[1]);
	return Out;
}

bool HandleVerifyUsd(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	IMcpUsdBridge* Found = Usd(Bridge, RequestId, Socket, !ActorName.IsEmpty());
	if (!Found)
	{
		return true;
	}
	if (!ActorName.IsEmpty())
	{
		AActor* Actor = Found->FindStageActor(ActorName);
		if (!Actor)
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No USD Stage actor named '%s' in the level."), *ActorName), TEXT("NOT_FOUND"));
			return true;
		}
		ReplyLiveLater(Bridge, RequestId, TEXT("manage_asset verify_usd"), Socket, *Actor, FString::Printf(TEXT("The stage on %s"), *ActorName), MakeShared<FJsonObject>());
		return true;
	}
	const FString File = GetJsonStringField(Payload, TEXT("file"));
	const FString Path = ResolveFile(File);
	if (Path.IsEmpty() || !IFileManager::Get().FileExists(*Path))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Give file (a .usd, .usda, .usdc or .usdz on disk, absolute or relative to the project) or actorName; '%s' is no file."), *File), TEXT("FILE_NOT_FOUND"));
		return true;
	}
	if (RefusedForCaller(Bridge, RequestId, Socket, Path))
	{
		return true;
	}
	FMcpUsdReport Report;
	FString Error;
	if (!Found->VerifyFile(Path, Report, Error))
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("USD_OPEN_FAILED"));
		return true;
	}
	const TSharedPtr<FJsonObject> Out = ToJson(Report);
	Out->SetStringField(TEXT("file"), Path);
	Send(Bridge, RequestId, Socket, FPaths::GetCleanFilename(Path), Out);
	return true;
}

bool HandleOpenUsdStage(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	IMcpUsdBridge* Found = Usd(Bridge, RequestId, Socket, true);
	const FString File = GetJsonStringField(Payload, TEXT("file"));
	const FString Path = ResolveFile(File);
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!Found)
	{
		return true;
	}
	if (!World || McpHandlerUtils::IsPlaySessionRunning())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Stop Play first: a stage opened in Play is gone when it ends."), TEXT("PIE_ACTIVE"));
		return true;
	}
	if (Path.IsEmpty() || !IFileManager::Get().FileExists(*Path))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("file '%s' is no USD file on disk (absolute, or relative to the project)."), *File), TEXT("FILE_NOT_FOUND"));
		return true;
	}
	if (RefusedForCaller(Bridge, RequestId, Socket, Path))
	{
		return true;
	}
	const FString Label = GetJsonStringField(Payload, TEXT("actorName"), FString::Printf(TEXT("UsdStage_%s"), *FPaths::GetBaseFilename(Path)));
	bool bSpawned = false;
	FString Error;
	AActor* Actor = Found->OpenStage(*World, Path, Label, ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector), bSpawned, Error);
	if (!Actor)
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("USD_OPEN_FAILED"));
		return true;
	}
	const TSharedPtr<FJsonObject> Extra = MakeShared<FJsonObject>();
	Extra->SetBoolField(TEXT("spawned"), bSpawned);
	Extra->SetStringField(TEXT("file"), Path);
	ReplyLiveLater(Bridge, RequestId, TEXT("manage_asset open_usd_stage"), Socket, *Actor, FString::Printf(TEXT("Opened %s on %s; the stage"), *FPaths::GetCleanFilename(Path), *Label), Extra);
	return true;
}

bool HandleSyncUsdStage(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	IMcpUsdBridge* Found = Usd(Bridge, RequestId, Socket, true);
	if (!Found)
	{
		return true;
	}
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	const FString Direction = GetJsonStringField(Payload, TEXT("direction"), TEXT("auto")).ToLower();
	AActor* Actor = ActorName.IsEmpty() ? nullptr : Found->FindStageActor(ActorName);
	if (!Actor || (Direction != TEXT("auto") && Direction != TEXT("push") && Direction != TEXT("pull")))
	{
		Bridge.SendAutomationError(Socket, RequestId, !Actor ? FString::Printf(TEXT("No USD Stage actor named '%s' in the level."), *ActorName)
			: FString(TEXT("direction is auto (push edited layers, pull changed files, leave conflicts), push or pull.")), !Actor ? TEXT("NOT_FOUND") : TEXT("INVALID_ARGUMENT"));
		return true;
	}
	TArray<FString> Pushed, Pulled, Left;
	FString Error;
	if (!Found->Sync(*Actor, Direction, Pushed, Pulled, Left, Error))
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("USD_OPEN_FAILED"));
		return true;
	}
	const TSharedPtr<FJsonObject> Extra = MakeShared<FJsonObject>();
	// The lists hold the first 50 each; the counts are whole.
	Extra->SetArrayField(TEXT("pushed"), Strings(Pushed));
	Extra->SetArrayField(TEXT("pulled"), Strings(Pulled));
	Extra->SetArrayField(TEXT("left"), Strings(Left));
	Extra->SetNumberField(TEXT("pushedCount"), Pushed.Num());
	Extra->SetNumberField(TEXT("pulledCount"), Pulled.Num());
	Extra->SetNumberField(TEXT("leftCount"), Left.Num());
	ReplyLiveLater(Bridge, RequestId, TEXT("manage_asset sync_usd_stage"), Socket, *Actor, FString::Printf(TEXT("Pushed %d and pulled %d layer(s) of %s; the stage"), Pushed.Num(), Pulled.Num(), *ActorName), Extra);
	return true;
}
} // namespace McpUsdActions
