// Copyright (c) 2025 EngineWire Contributors
//
// verify_iris and configure_iris: the requests. A configure sets the variables for this editor (they take on net
// drivers made after it: the next Play or session), with persist the project's too ([SystemSettings] in
// DefaultEngine.ini, each line written in place and read back), and answers with verify_iris's checks.

#include "Iris/McpIris.h"
#include "Config/McpIniEdit.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"

namespace McpIris
{
namespace
{
TArray<FString> Strings(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
	TArray<FString> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Payload->TryGetArrayField(Field, Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			Out.Add(Value->AsString());
		}
	}
	return Out;
}

FFacts Read(const TSharedPtr<FJsonObject>& Payload)
{
	TArray<FString> Paths = Strings(Payload, TEXT("paths"));
	Paths = Payload->HasField(TEXT("paths")) ? Paths : TArray<FString>{TEXT("/Game")};
	return ReadFacts(Paths, Strings(Payload, TEXT("classPaths")), Strings(Payload, TEXT("structs")));
}

// One line of an ini section written in place (the rest of the file kept as it is) and read back.
bool WriteLine(const FString& File, const TCHAR* Section, const TCHAR* Key, const FString& Value)
{
	FConfigFile Line;
	Line.SetString(Section, Key, *Value);
	Line.UpdateSinglePropertyInSection(*File, Key, Section);
	FConfigFile OnDisk;
	OnDisk.Read(File);
	FString Stored;
	return OnDisk.GetString(Section, Key, Stored) && Stored == Value;
}
} // namespace

bool HandleVerifyIris(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const TSharedPtr<FJsonObject> Result = Verify(Read(Payload));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Replication checked for Iris (%s, %d replicated classes): %s."),
		Result->GetBoolField(TEXT("irisEnabled")) ? TEXT("on") : TEXT("off"), static_cast<int32>(Result->GetNumberField(TEXT("replicatedClasses"))),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleConfigureIris(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const bool bEnable = GetJsonBoolField(Payload, TEXT("enable"), true);
	if (bEnable && !IrisBuilt())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("This target is built without Iris: build it with Iris (bUseIris in its Target.cs) first."), TEXT("IRIS_NOT_BUILT"));
		return true;
	}
	// Iris replicates subobjects from the registered list and is built for push model; both follow it unless asked.
	TArray<TPair<const TCHAR*, FString>> Lines = {{TEXT("net.Iris.UseIrisReplication"), bEnable ? TEXT("1") : TEXT("0")}};
	if (Payload->HasField(TEXT("pushModel")) || bEnable)
	{
		Lines.Add({TEXT("net.IsPushModelEnabled"), GetJsonBoolField(Payload, TEXT("pushModel"), true) ? TEXT("1") : TEXT("0")});
	}
	if (Payload->HasField(TEXT("subObjectList")) || bEnable)
	{
		Lines.Add({TEXT("net.SubObjects.DefaultUseSubObjectReplicationList"), GetJsonBoolField(Payload, TEXT("subObjectList"), true) ? TEXT("1") : TEXT("0")});
	}
	// Every variable is found before the first is set; a persist that fails then puts every value and the file back.
	for (const TPair<const TCHAR*, FString>& Line : Lines)
	{
		if (!IConsoleManager::Get().FindConsoleVariable(Line.Key))
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is not a console variable of this engine. Nothing was changed."), Line.Key), TEXT("CVAR_UNAVAILABLE"));
			return true;
		}
	}
	TArray<TSharedPtr<FJsonValue>> Changed;
	TArray<TPair<IConsoleVariable*, FString>> Before;
	for (const TPair<const TCHAR*, FString>& Line : Lines)
	{
		IConsoleVariable* Found = IConsoleManager::Get().FindConsoleVariable(Line.Key);
		const FString Was = Found->GetString();
		Before.Emplace(Found, Was);
		const uint32 Held = static_cast<uint32>(Found->GetFlags()) & ECVF_SetByMask;
		Found->Set(*Line.Value, static_cast<EConsoleVariableFlags>(FMath::Max<uint32>(Held, ECVF_SetByCode)));
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("variable"), Line.Key);
		Row->SetStringField(TEXT("from"), Was);
		Row->SetStringField(TEXT("to"), Found->GetString());
		Changed.Add(MakeShared<FJsonValueObject>(Row));
	}
	TArray<TSharedPtr<FJsonValue>> Persisted;
	if (GetJsonBoolField(Payload, TEXT("persist"), false))
	{
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("DefaultEngine.ini"));
		const auto PutBack = [&Before]()
		{
			for (const TPair<IConsoleVariable*, FString>& Each : Before)
			{
				const uint32 Held = static_cast<uint32>(Each.Key->GetFlags()) & ECVF_SetByMask;
				Each.Key->Set(*Each.Value, static_cast<EConsoleVariableFlags>(FMath::Max<uint32>(Held, ECVF_SetByCode)));
			}
		};
		McpIniEdit::FFileBefore FileBefore;
		FString Why;
		if (!FileBefore.Take(File, Why))
		{
			PutBack();
			Bridge.SendAutomationError(Socket, RequestId, Why + TEXT(", so nothing was written to it and every setting was put back."), TEXT("CONFIG_UNREADABLE"));
			return true;
		}
		for (const TPair<const TCHAR*, FString>& Line : Lines)
		{
			if (!WriteLine(File, TEXT("SystemSettings"), Line.Key, Line.Value))
			{
				PutBack();
				const bool bRestored = FileBefore.Restore(Why);
				Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s could not be written to DefaultEngine.ini (read-only or locked?), so every setting was put back%s."), Line.Key,
					bRestored ? TEXT(" and the file with them") : *FString::Printf(TEXT(", but the file was not: %s"), *Why)), TEXT("PERSIST_FAILED"));
				return true;
			}
			Persisted.Add(MakeShared<FJsonValueString>(Line.Key));
		}
	}
	// Iris filters and prioritises by itself; a Replication Graph named beside it is cleared on request.
	if (GetJsonBoolField(Payload, TEXT("clearReplicationGraph"), false))
	{
		const TCHAR* Section = TEXT("/Script/OnlineSubsystemUtils.IpNetDriver");
		GConfig->SetString(Section, TEXT("ReplicationDriverClassName"), TEXT(""), GEngineIni);
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("DefaultEngine.ini"));
		if (!WriteLine(File, Section, TEXT("ReplicationDriverClassName"), FString()))
		{
			Bridge.SendAutomationError(Socket, RequestId, TEXT("The Replication Graph was cleared for this session but DefaultEngine.ini could not be written (read-only or locked?)."), TEXT("PERSIST_FAILED"));
			return true;
		}
		Persisted.Add(MakeShared<FJsonValueString>(TEXT("ReplicationDriverClassName")));
	}
	const TSharedPtr<FJsonObject> Result = Verify(Read(Payload));
	Result->SetArrayField(TEXT("changed"), Changed);
	Result->SetArrayField(TEXT("persisted"), Persisted);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Iris %s (takes on the next session's net drivers): %s."), bEnable ? TEXT("on") : TEXT("off"),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpIris
