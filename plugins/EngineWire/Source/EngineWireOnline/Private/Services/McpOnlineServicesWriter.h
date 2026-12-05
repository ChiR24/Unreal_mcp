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

	// What the writes changed, kept so Undo can put it back: the file as it was, each key as the loaded config held it,
	// and the plugins turned on.
	bool bHaveFile = false, bFileExisted = false;
	FString FileBefore;
	TArray<TTuple<FString, FString, TArray<FString>>> KeysBefore;
	TArray<FString> Enabled;

	void Remember(const FString& Section, const FString& Key)
	{
		if (!bHaveFile)
		{
			bHaveFile = true;
			bFileExisted = FFileHelper::LoadFileToString(FileBefore, *File);
		}
		if (!KeysBefore.ContainsByPredicate([&](const TTuple<FString, FString, TArray<FString>>& Each) { return Each.Get<0>() == Section && Each.Get<1>() == Key; }))
		{
			TArray<FString> Values;
			GConfig->GetArray(*Section, *Key, Values, GEngineIni);
			KeysBefore.Emplace(Section, Key, Values);
		}
	}

	// Puts the file, the loaded config and the project's plugins back as they were before the first write.
	void Undo()
	{
		if (bHaveFile)
		{
			bFileExisted ? (void)FFileHelper::SaveStringToFile(FileBefore, *File) : (void)IFileManager::Get().Delete(*File, false, true, true);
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
			IProjectManager::Get().SetPluginEnabled(Plugin, false, Fail);
		}
		if (Enabled.Num())
		{
			IProjectManager::Get().SaveCurrentProjectToDisk(Fail);
		}
		Changed.Reset();
		Plugins.Reset();
	}

	void Set(const FString& Section, const FString& Key, const TArray<FString>& Values, const FString& Shown, bool bArray = false)
	{
		if (!bFailed)
		{
			Remember(Section, Key);
		}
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
