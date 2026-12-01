// Copyright (c) 2025 EngineWire Contributors
//
// verify_online_services and configure_online_services: the requests. A configure writes DefaultEngine.ini (each key
// in place, and into the loaded config) and enables the plugins the services need in the project file; a newly
// enabled plugin starts at the next editor start. Secrets (client secret, encryption key) are written, never echoed.

#include "Services/McpOnlineServices.h"

#include "Config/McpIniEdit.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"

namespace McpOnlineServices
{
namespace
{
const TCHAR* const OsEos = TEXT("/Script/OnlineSubsystemEOS.EOSSettings");

struct FWriter
{
	FString File = McpIniEdit::DefaultFile(TEXT("Engine"));
	TArray<TSharedPtr<FJsonValue>> Changed;
	TArray<TSharedPtr<FJsonValue>> Plugins;
	bool bRestart = false, bFailed = false;
	FString Failure;

	void Set(const FString& Section, const FString& Key, const TArray<FString>& Values, const FString& Shown, bool bArray = false)
	{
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
		if (!IProjectManager::Get().SetPluginEnabled(Plugin, true, Fail) || !IProjectManager::Get().SaveCurrentProjectToDisk(Fail))
		{
			bFailed = true;
			Failure = Plugin + TEXT(": ") + Fail.ToString();
			return;
		}
		Plugins.Add(MakeShared<FJsonValueString>(Plugin));
		bRestart |= !FModuleManager::Get().IsModuleLoaded(*Plugin);
	}
};

FString NewEncryptionKey()
{
	return FGuid::NewGuid().ToString(EGuidFormats::Digits) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
}

TArray<FString> ArtifactLines(const TArray<FArtifact>& Artifacts)
{
	TArray<FString> Lines;
	for (const FArtifact& Each : Artifacts)
	{
		Lines.Add(McpIniEdit::FormatStruct({{TEXT("ArtifactName"), Each.Name}, {TEXT("ClientId"), Each.ClientId}, {TEXT("ClientSecret"), Each.ClientSecret},
			{TEXT("ProductId"), Each.ProductId}, {TEXT("SandboxId"), Each.SandboxId}, {TEXT("DeploymentId"), Each.DeploymentId}, {TEXT("ClientEncryptionKey"), Each.EncryptionKey}}));
	}
	return Lines;
}

bool OsRefuse(UEngineWireSubsystem& Bridge, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& RequestId, const FString& Text, const TCHAR* Code)
{
	Bridge.SendAutomationError(Socket, RequestId, Text, Code);
	return true;
}
} // namespace

bool HandleVerifyOnlineServices(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const TSharedPtr<FJsonObject> Result = Verify(ReadFacts());
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Online services checked (%s): %s."), *Result->GetStringField(TEXT("service")),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleConfigureOnlineServices(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FFacts Before = ReadFacts();
	FWriter Writer;
	const FString Service = Payload->HasField(TEXT("service")) ? CanonicalService(GetJsonStringField(Payload, TEXT("service"))) : Before.Service;
	if (Payload->HasField(TEXT("service")))
	{
		if (!IPluginManager::Get().FindPlugin(SubsystemPlugin(Service)))
		{
			return OsRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("This engine has no %s plugin for the %s subsystem."), *SubsystemPlugin(Service), *Service), TEXT("PLUGIN_NOT_FOUND"));
		}
		Writer.Set(TEXT("OnlineSubsystem"), TEXT("DefaultPlatformService"), Service);
		bool bEnabled = true;
		if (GConfig->GetBool(*(TEXT("OnlineSubsystem") + Service), TEXT("bEnabled"), bEnabled, GEngineIni) && !bEnabled)
		{
			Writer.Set(TEXT("OnlineSubsystem") + Service, TEXT("bEnabled"), TEXT("True"));
		}
		Writer.Enable(SubsystemPlugin(Service));
	}
	if (Payload->HasField(TEXT("onlineServices")))
	{
		// none takes the key out: Online Services are then not used by default.
		const FString Asked = GetJsonStringField(Payload, TEXT("onlineServices"));
		const FString Services = Asked.Equals(TEXT("epic"), ESearchCase::IgnoreCase) ? TEXT("Epic") : Asked.Equals(TEXT("null"), ESearchCase::IgnoreCase) ? TEXT("Null") : FString();
		Writer.Set(TEXT("OnlineServices"), TEXT("DefaultServices"), Services.IsEmpty() ? TArray<FString>() : TArray<FString>{Services}, Services.IsEmpty() ? TEXT("(removed)") : Services);
		Writer.Enable(Services.IsEmpty() ? FString() : ServicesPlugins(Services)[0]);
	}

	TArray<FArtifact> Artifacts = Before.Artifacts;
	bool bArtifacts = false;
	const TSharedPtr<FJsonObject>* Eos = nullptr;
	if (Payload->TryGetObjectField(TEXT("eos"), Eos))
	{
		const FString Name = GetJsonStringField(*Eos, TEXT("artifactName"), Before.DefaultArtifact.IsEmpty() ? FString(FApp::GetProjectName()) : Before.DefaultArtifact);
		FString Key = GetJsonStringField(*Eos, TEXT("encryptionKey"));
		Key = Key == TEXT("generate") ? NewEncryptionKey() : Key;
		if (!Key.IsEmpty() && !ValidEncryptionKey(Key))
		{
			return OsRefuse(Bridge, Socket, RequestId, TEXT("encryptionKey must be 64 hexadecimal characters, or 'generate'."), TEXT("INVALID_ARGUMENT"));
		}
		FArtifact* Into = Artifacts.FindByPredicate([&Name](const FArtifact& Each) { return Each.Name == Name; });
		Into = Into ? Into : &Artifacts.Add_GetRef({Name});
		for (const TPair<const TCHAR*, FString*>& Field : {TPair<const TCHAR*, FString*>{TEXT("productId"), &Into->ProductId}, {TEXT("sandboxId"), &Into->SandboxId},
			{TEXT("deploymentId"), &Into->DeploymentId}, {TEXT("clientId"), &Into->ClientId}, {TEXT("clientSecret"), &Into->ClientSecret}})
		{
			*Field.Value = GetJsonStringField(*Eos, Field.Key, *Field.Value);
		}
		Into->EncryptionKey = Key.IsEmpty() ? Into->EncryptionKey : Key;
		bArtifacts = true;
		Writer.Set(OsEos, TEXT("DefaultArtifactName"), Name);
		const FString Login = GetJsonStringField(*Eos, TEXT("login"));
		if (!Login.IsEmpty())
		{
			Writer.Set(OsEos, TEXT("bUseEAS"), Login == TEXT("eas") || Login == TEXT("both") ? TEXT("True") : TEXT("False"));
			Writer.Set(OsEos, TEXT("bUseEOSConnect"), Login == TEXT("connect") || Login == TEXT("both") ? TEXT("True") : TEXT("False"));
		}
	}
	const FString Removed = GetJsonStringField(Payload, TEXT("removeArtifact"));
	bArtifacts |= !Removed.IsEmpty() && Artifacts.RemoveAll([&Removed](const FArtifact& Each) { return Each.Name == Removed; }) > 0;
	if (bArtifacts)
	{
		Writer.Set(OsEos, TEXT("Artifacts"), ArtifactLines(Artifacts), FString::Printf(TEXT("%d artifact(s), secrets not shown"), Artifacts.Num()), true);
	}
	// EOS cannot log anyone in with neither login flag: Connect is the one every EOS game can use.
	if (Service == TEXT("EOS") && !Before.bUseEas && !Before.bUseConnect && !(Eos && (*Eos)->HasField(TEXT("login"))))
	{
		Writer.Set(OsEos, TEXT("bUseEOSConnect"), TEXT("True"));
	}
	if (Payload->HasField(TEXT("voice")))
	{
		const bool bVoice = GetJsonBoolField(Payload, TEXT("voice"));
		Writer.Set(TEXT("OnlineSubsystem"), TEXT("bHasVoiceEnabled"), bVoice ? TEXT("True") : TEXT("False"));
		if (bVoice && Service == TEXT("EOS"))
		{
			Writer.Enable(TEXT("EOSVoiceChat"));
			if (!Before.bEosRtc)
			{
				Writer.Set(OsEos, TEXT("bUseEOSRTC"), TEXT("True"));
			}
		}
	}
	if (GetJsonBoolField(Payload, TEXT("fixEncryptionKeys"), true))
	{
		for (const FString& Section : Before.DenylistedKeys)
		{
			FString Key, Existing;
			GConfig->GetString(*Section, TEXT("EncryptionKey"), Key, GEngineIni);
			// An empty ClientEncryptionKey holds nothing: the key is moved into it, never dropped.
			GConfig->GetString(*Section, TEXT("ClientEncryptionKey"), Existing, GEngineIni);
			const bool bKept = !Existing.TrimStartAndEnd().IsEmpty();
			if (!bKept)
			{
				Writer.Set(Section, TEXT("ClientEncryptionKey"), {Key}, TEXT("(moved from EncryptionKey, not shown)"));
			}
			Writer.Set(Section, TEXT("EncryptionKey"), {}, bKept && Existing != Key ? TEXT("(removed; the ClientEncryptionKey already set is the one used)") : TEXT("(removed)"));
		}
	}
	if (Writer.bFailed)
	{
		return OsRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("Could not write %s (read-only or locked?)."), *Writer.Failure), TEXT("WRITE_FAILED"));
	}
	const TSharedPtr<FJsonObject> Result = Verify(ReadFacts());
	Result->SetArrayField(TEXT("changed"), Writer.Changed);
	Result->SetArrayField(TEXT("pluginsEnabled"), Writer.Plugins);
	Result->SetBoolField(TEXT("restartRequired"), Writer.bRestart);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Online services configured (%d settings%s): %s."), Writer.Changed.Num(),
		Writer.bRestart ? TEXT(", restart the editor for the new plugins") : TEXT(""), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpOnlineServices
