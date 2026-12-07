// Copyright (c) 2025 EngineWire Contributors
//
// verify_online_services and configure_online_services: the requests. A configure writes DefaultEngine.ini (each key
// in place, and into the loaded config) and enables the plugins the services need in the project file; a newly
// enabled plugin starts at the next editor start. Secrets (client secret, encryption key) are written, never echoed.

#include "Services/McpOnlineServices.h"

#include "Config/McpIniEdit.h"
#include "Services/McpOnlineServicesWriter.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
// OpenSSL names a type UI, as the engine names its UI namespace: renamed while its header is read, as the engine does.
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/rand.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace McpOnlineServices
{
namespace
{
const TCHAR* const OsEos = TEXT("/Script/OnlineSubsystemEOS.EOSSettings");


// 32 bytes from the operating system's secure random source, as 64 hexadecimal characters; empty if it fails.
FString NewEncryptionKey()
{
	uint8 Bytes[32];
	return RAND_bytes(Bytes, sizeof(Bytes)) == 1 ? BytesToHex(Bytes, sizeof(Bytes)) : FString();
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
	// Every value is checked before the first write; a write that still fails puts back every one before it.
	const FString AskedServices = GetJsonStringField(Payload, TEXT("onlineServices"));
	if (Payload->HasField(TEXT("onlineServices")) && !AskedServices.Equals(TEXT("epic"), ESearchCase::IgnoreCase) && !AskedServices.Equals(TEXT("null"), ESearchCase::IgnoreCase)
		&& !AskedServices.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		return OsRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("onlineServices '%s' is none of epic, null or none. Nothing was changed."), *AskedServices), TEXT("INVALID_ARGUMENT"));
	}
	// Each text written to the ini: one that would break its line (and so write a section or key of its own) is refused.
	TArray<FString> Texts{GetJsonStringField(Payload, TEXT("service"))};
	const TSharedPtr<FJsonObject>* EosFields = nullptr;
	if (Payload->TryGetObjectField(TEXT("eos"), EosFields))
	{
		for (const auto& Field : (*EosFields)->Values)
		{
			Texts.Add(Field.Value.IsValid() && Field.Value->Type == EJson::String ? Field.Value->AsString() : FString());
		}
	}
	if (Texts.ContainsByPredicate([](const FString& Text) { return !McpIniEdit::IsLineSafe(Text); }))
	{
		return OsRefuse(Bridge, Socket, RequestId, TEXT("A value holds a line break or another control character, which the ini file cannot hold. Nothing was changed."), TEXT("INVALID_ARGUMENT"));
	}
	FWriter Writer;
	const FString Service = Payload->HasField(TEXT("service")) ? CanonicalService(GetJsonStringField(Payload, TEXT("service"))) : Before.Service;
	if (Payload->HasField(TEXT("service")))
	{
		if (!IPluginManager::Get().FindPlugin(SubsystemPlugin(Service)))
		{
			return OsRefuse(Bridge, Socket, RequestId, FString::Printf(TEXT("This engine has no %s plugin for the %s subsystem. Nothing was changed."), *SubsystemPlugin(Service), *Service), TEXT("PLUGIN_NOT_FOUND"));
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
		const bool bGenerate = Key == TEXT("generate");
		Key = bGenerate ? NewEncryptionKey() : Key;
		if (bGenerate && Key.IsEmpty())
		{
			return OsRefuse(Bridge, Socket, RequestId, TEXT("The system's secure random source gave no key. ") + Writer.UndoSaying(), TEXT("KEY_GENERATION_FAILED"));
		}
		if (!Key.IsEmpty() && !ValidEncryptionKey(Key))
		{
			return OsRefuse(Bridge, Socket, RequestId, TEXT("encryptionKey must be 64 hexadecimal characters, or 'generate'. ") + Writer.UndoSaying(), TEXT("INVALID_ARGUMENT"));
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
		const FString What = !Writer.Unreadable.IsEmpty() ? Writer.Unreadable + TEXT(", so nothing was written to it.")
		                                                  : FString::Printf(TEXT("Could not write %s (read-only or locked?)."), *Writer.Failure);
		return OsRefuse(Bridge, Socket, RequestId, What + TEXT(" ") + Writer.UndoSaying(), Writer.Unreadable.IsEmpty() ? TEXT("WRITE_FAILED") : TEXT("CONFIG_UNREADABLE"));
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
