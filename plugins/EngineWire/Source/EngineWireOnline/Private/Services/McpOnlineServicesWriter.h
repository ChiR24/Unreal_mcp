// Copyright (c) 2025 EngineWire Contributors
#pragma once

// configure_online_services' writes to DefaultEngine.ini and the loaded config, and the plugins it turns on, each kept
// so that Undo puts all of them back when a later step fails.

#include "Config/McpIniEdit.h"
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Modules/ModuleManager.h"
#include "Services/McpOnlineServices.h"

namespace McpOnlineServices
{
struct FWriter
{
	FString File = McpIniEdit::DefaultFile(TEXT("Engine"));
	TArray<TSharedPtr<FJsonValue>> Changed;
	TArray<TSharedPtr<FJsonValue>> Plugins;
	bool bRestart = false, bFailed = false;
	FString Failure;
	// Why the file could not be kept to put back (it is there and could not be read); nothing was written to it then.
	FString Unreadable;

	// What the writes changed, kept so Undo can put it back: the file as it was, each key as the loaded config held it,
	// and the plugins turned on.
	McpIniEdit::FFileBefore FileBefore;
	bool bWroteFile = false;
	TArray<TTuple<FString, FString, TArray<FString>>> KeysBefore;
	TArray<FString> Enabled;

	bool Remember(const FString& Section, const FString& Key)
	{
		if (!FileBefore.Take(File, Unreadable))
		{
			return false;
		}
		if (!KeysBefore.ContainsByPredicate([&](const TTuple<FString, FString, TArray<FString>>& Each) { return Each.Get<0>() == Section && Each.Get<1>() == Key; }))
		{
			TArray<FString> Values;
			GConfig->GetArray(*Section, *Key, Values, GEngineIni);
			KeysBefore.Emplace(Section, Key, Values);
		}
		return true;
	}

	// Puts the file, the loaded config and the project's plugins back as they were before the first write: empty, or what
	// could not be put back.
	FString Undo()
	{
		TArray<FString> Left;
		FString Why;
		if (bWroteFile && !FileBefore.Restore(Why))
		{
			Left.Add(Why);
		}
		for (const TTuple<FString, FString, TArray<FString>>& Each : KeysBefore)
		{
			GConfig->RemoveKey(*Each.Get<0>(), *Each.Get<1>(), GEngineIni);
			if (Each.Get<2>().Num() == 1)
			{
				GConfig->SetString(*Each.Get<0>(), *Each.Get<1>(), *Each.Get<2>()[0], GEngineIni);
			}
			else if (Each.Get<2>().Num() > 1)
			{
				GConfig->SetArray(*Each.Get<0>(), *Each.Get<1>(), Each.Get<2>(), GEngineIni);
			}
		}
		FText Fail;
		for (const FString& Plugin : Enabled)
		{
			if (!IProjectManager::Get().SetPluginEnabled(Plugin, false, Fail))
			{
				Left.Add(FString::Printf(TEXT("plugin %s stays on (%s)"), *Plugin, *Fail.ToString()));
			}
		}
		if (Enabled.Num() && !IProjectManager::Get().SaveCurrentProjectToDisk(Fail))
		{
			Left.Add(FString::Printf(TEXT("the project file could not be saved (%s)"), *Fail.ToString()));
		}
		Changed.Reset();
		Plugins.Reset();
		return FString::Join(Left, TEXT("; "));
	}

	// Undo, said as a sentence for the reply: nothing stays changed, or what could not be put back.
	FString UndoSaying()
	{
		const FString Left = Undo();
		return Left.IsEmpty() ? FString(TEXT("Nothing was changed.")) : FString::Printf(TEXT("Not everything could be put back: %s."), *Left);
	}

	void Set(const FString& Section, const FString& Key, const TArray<FString>& Values, const FString& Shown, bool bArray = false)
	{
		if (!bFailed && !Remember(Section, Key))
		{
			bFailed = true;
			return;
		}
		bWroteFile |= !bFailed; // a write that fails may have reached the file: Undo puts it back either way
		if (bFailed || !McpIniEdit::Write(File, GEngineIni, Section, Key, Values, bArray))
		{
			bFailed = true;
			Failure = Failure.IsEmpty() ? FString::Printf(TEXT("[%s] %s"), *Section, *Key) : Failure;
			return;
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("section"), Section);
		Row->SetStringField(TEXT("key"), Key);
		Row->SetStringField(TEXT("value"), Shown);
		Changed.Add(MakeShared<FJsonValueObject>(Row));
	}
	void Set(const FString& Section, const FString& Key, const FString& Value) { Set(Section, Key, {Value}, Value); }

	void Enable(const FString& Plugin)
	{
		FText Fail;
		if (Plugin.IsEmpty() || PluginOn(Plugin))
		{
			return;
		}
		if (!IProjectManager::Get().SetPluginEnabled(Plugin, true, Fail))
		{
			bFailed = true;
			Failure = Plugin + TEXT(": ") + Fail.ToString();
			return;
		}
		Enabled.Add(Plugin);
		if (!IProjectManager::Get().SaveCurrentProjectToDisk(Fail))
		{
			bFailed = true;
			Failure = Plugin + TEXT(": ") + Fail.ToString();
			return;
		}
		Plugins.Add(MakeShared<FJsonValueString>(Plugin));
		bRestart |= !FModuleManager::Get().IsModuleLoaded(*Plugin);
	}
};
} // namespace McpOnlineServices
