// Copyright (c) 2025 EngineWire Contributors
//
// Following reloads and module binaries, and system_control check_reload (McpReloadOracle.h).

#include "Domains/SystemControl/Reload/McpReloadOracle.h"

#include "CoreGlobals.h"
#include "EngineWireLog.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

#if PLATFORM_UNIX || PLATFORM_MAC
#include <dlfcn.h>
#endif

namespace McpReloadOracle
{
namespace
{
struct FReload
{
	FDateTime At;
	FString Reason;
	TArray<FFinding> Stale;
	uint64 Frame = 0;
};

FDelegateHandle ReloadHandle, ReinstancedHandle, ModulesHandle;

TMap<FName, FDateTime>& Loaded()
{
	static TMap<FName, FDateTime> Times;
	return Times;
}

TArray<FReload>& Seen()
{
	static TArray<FReload> All;
	return All;
}

// A module's binary is the project's or a plugin's own: the engine's binaries do not change under a running editor.
bool Followed(const FString& File)
{
	if (File.IsEmpty())
	{
		return false;
	}
	const FString Full = FPaths::ConvertRelativePathToFull(File);
	return !Full.StartsWith(FPaths::ConvertRelativePathToFull(FPaths::EngineDir()));
}

TSet<FString>& Pinned()
{
	static TSet<FString> Files;
	return Files;
}

// A hot reload unloads a module with UObjects, then loads its new binary. The engine's registry of compiled-in classes,
// structs and enums keeps pointers to the registration info in the old binary's statics, and the new binary's
// registration reads them to tell what changed. On Unix unloading is dlclose, which unmaps the old binary, so that read
// faults inside the registry. Marking a module's library never to be unmapped keeps the old statics where the registry
// expects them, as an abandoned module's are: the old code stays mapped, the reload carries on. Windows unloads with
// FreeLibrary and is left as the engine has it.
void Pin(const FString& File)
{
#if PLATFORM_UNIX || PLATFORM_MAC
	if (Pinned().Contains(File))
	{
		return;
	}
	if (dlopen(TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(File)), RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE))
	{
		Pinned().Add(File);
	}
#endif
}

// bLoadedNow: the module has just loaded, so the binary it runs is the file on disk now (a hot reload loads a new file).
void Remember(FName Module, bool bLoadedNow)
{
	const FString File = FModuleManager::Get().GetModuleFilename(Module);
	if (Followed(File))
	{
		Pin(File);
	}
	if (Followed(File) && (bLoadedNow || !Loaded().Contains(Module)))
	{
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*File);
		if (Stamp != FDateTime::MinValue())
		{
			Loaded().Add(Module, Stamp);
		}
	}
}

// A reload is seen when its re-instancing completes (every reload: Live Coding, a hot reload from the editor or the
// console) and again when the reload says it is complete, which not every hot reload does; the two in one frame are one.
FReload& BeginRow(TArray<FReload>& Rows, bool bSame)
{
	if (bSame) return Rows.Last();
	if (Rows.Num() >= 32) Rows.RemoveAt(0);
	return Rows.AddDefaulted_GetRef();
}

void OnReload(const TCHAR* Reason)
{
	const bool bSame = !Seen().IsEmpty() && Seen().Last().Frame == GFrameCounter;
	FReload& Row = BeginRow(Seen(), bSame);
	Row.At = FDateTime::UtcNow();
	Row.Frame = GFrameCounter;
	if (!bSame || FCString::Strcmp(Reason, TEXT("reload")) != 0)
	{
		Row.Reason = Reason;
	}
	Row.Stale = Check();
	// A reload loads the module's new binary: what the editor runs is now that file.
	TArray<FModuleStatus> Modules;
	FModuleManager::Get().QueryModules(Modules);
	for (const FModuleStatus& Module : Modules)
	{
		if (Module.bIsLoaded && Followed(Module.FilePath))
		{
			Loaded().Add(FName(*Module.Name), IFileManager::Get().GetTimeStamp(*Module.FilePath));
		}
	}
	UE_LOG(LogEngineWireSubsystem, Log, TEXT("EngineWire: a code reload (%s) left %d stale object(s)."), *Row.Reason, Row.Stale.Num());
}
} // namespace

void Start()
{
	TArray<FModuleStatus> Modules;
	FModuleManager::Get().QueryModules(Modules);
	for (const FModuleStatus& Module : Modules)
	{
		if (Module.bIsLoaded)
		{
			Remember(FName(*Module.Name), false);
		}
	}
	ModulesHandle = FModuleManager::Get().OnModulesChanged().AddLambda([](FName Module, EModuleChangeReason Why) {
		if (Why == EModuleChangeReason::ModuleLoaded)
		{
			Remember(Module, true);
		}
	});
	ReloadHandle = FCoreUObjectDelegates::ReloadCompleteDelegate.AddLambda([](EReloadCompleteReason Reason) {
		OnReload(Reason == EReloadCompleteReason::HotReloadAutomatic ? TEXT("automatic") :
			Reason == EReloadCompleteReason::HotReloadManual ? TEXT("manual") : TEXT("reload"));
	});
	ReinstancedHandle = FCoreUObjectDelegates::ReloadReinstancingCompleteDelegate.AddLambda([] { OnReload(TEXT("reload")); });
}

void Stop()
{
	FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(ReloadHandle);
	FCoreUObjectDelegates::ReloadReinstancingCompleteDelegate.Remove(ReinstancedHandle);
	FModuleManager::Get().OnModulesChanged().Remove(ModulesHandle);
	ReloadHandle.Reset();
	ReinstancedHandle.Reset();
	ModulesHandle.Reset();
}

void RebuiltModules(TArray<FFinding>& Out)
{
	for (const TPair<FName, FDateTime>& Each : Loaded())
	{
		const FString File = FModuleManager::Get().GetModuleFilename(Each.Key);
		const FDateTime Now = IFileManager::Get().GetTimeStamp(*File);
		if (Now != FDateTime::MinValue() && Now > Each.Value)
		{
			FFinding& Row = Out.AddDefaulted_GetRef();
			Row.Kind = TEXT("module_rebuilt");
			Row.Object = Each.Key.ToString();
			Row.Class = FString::Printf(TEXT("loaded %s, rebuilt %s"), *Each.Value.ToIso8601(), *Now.ToIso8601());
			Row.Newer = FPaths::ConvertRelativePathToFull(File);
		}
	}
}

TArray<TSharedPtr<FJsonValue>> Reloads()
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FReload& Each : Seen())
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("at"), Each.At.ToIso8601());
		Row->SetStringField(TEXT("reason"), Each.Reason);
		TArray<TSharedPtr<FJsonValue>> Stale;
		for (const FFinding& Finding : Each.Stale)
		{
			Stale.Add(MakeShared<FJsonValueObject>(ToJson(Finding)));
		}
		Row->SetArrayField(TEXT("staleAfter"), Stale);
		Out.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Out;
}

bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	bool bRecover = false;
	Payload->TryGetBoolField(TEXT("recover"), bRecover);
	bool bTruncated = false;
	TArray<FFinding> Findings = Check(&bTruncated);
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	int32 Done = 0;
	TArray<FString> Notes;
	if (bRecover && !Findings.IsEmpty())
	{
		Done = Recover(Findings, Notes);
		TArray<TSharedPtr<FJsonValue>> Before;
		for (const FFinding& Finding : Findings)
		{
			Before.Add(MakeShared<FJsonValueObject>(ToJson(Finding)));
		}
		Out->SetArrayField(TEXT("before"), Before);
		Findings = Check(&bTruncated);
	}
	TArray<TSharedPtr<FJsonValue>> Rows, NoteRows;
	for (const FFinding& Finding : Findings)
	{
		Rows.Add(MakeShared<FJsonValueObject>(ToJson(Finding)));
	}
	for (const FString& Note : Notes)
	{
		NoteRows.Add(MakeShared<FJsonValueString>(Note));
	}
	Out->SetArrayField(TEXT("stale"), Rows);
	Out->SetBoolField(TEXT("clean"), Findings.IsEmpty());
	if (bTruncated)
	{
		Out->SetBoolField(TEXT("truncated"), true); // the first 200 stale items are listed (and recovered)
	}
	Out->SetBoolField(TEXT("liveCoding"), WITH_LIVE_CODING != 0);
	Out->SetNumberField(TEXT("modulesFollowed"), Loaded().Num());
	Out->SetNumberField(TEXT("modulesKeptMapped"), Pinned().Num());
	Out->SetArrayField(TEXT("reloads"), Reloads());
	if (bRecover)
	{
		Out->SetNumberField(TEXT("recovered"), Done);
		Out->SetArrayField(TEXT("notes"), NoteRows);
	}
	const FString Message = Findings.IsEmpty() ?
		(bRecover && Done > 0 ? FString::Printf(TEXT("Recovered %d stale item(s); nothing stale is left."), Done) : FString(TEXT("Nothing is stale after the reloads this session.")))
		: FString::Printf(TEXT("%d stale item(s)%s."), Findings.Num(), bRecover ? *FString::Printf(TEXT(" left after recovering %d"), Done) : TEXT("; recover re-instances and re-parents them"))
		+ (bTruncated ? TEXT(" Only the first 200 are listed: recover works through them, 200 a call.") : TEXT(""));
	Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Out);
	return true;
}
} // namespace McpReloadOracle

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveReloadHistory, "EngineWire.Preservation.ReloadHistory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveReloadHistory::RunTest(const FString&)
{
    using namespace McpReloadOracle;
    TArray<FReload> Rows;
    for (int32 I = 0; I < 40; ++I) BeginRow(Rows, false).Frame = I;
    TestEqual(TEXT("only 32 retained"), Rows.Num(), 32);
    TestTrue(TEXT("newest is stable"), Rows.Num() == 32 && Rows[0].Frame == 8 && BeginRow(Rows, true).Frame == 39);
    return true;
}
#endif
