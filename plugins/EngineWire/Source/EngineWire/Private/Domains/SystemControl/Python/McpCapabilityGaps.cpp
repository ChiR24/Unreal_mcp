// The capability gap log: each Python run, what it did that capabilities do and what they do not (McpPythonCoverage.h).

#include "Domains/SystemControl/Python/McpPythonCoverage.h"

#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpPythonCoverage
{
namespace
{
constexpr int32 MaxPurposesPerCall = 3;
constexpr int32 DefaultRecent = 10;
constexpr int32 MaxRecent = 100;

FString GapLogPath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("CapabilityGaps.jsonl")));
}

struct FCount
{
	int32 Runs = 0;
	TArray<FString> Purposes;
};

TArray<TSharedPtr<FJsonValue>> Ranked(const TMap<FString, FCount>& Counts, const TCHAR* Key)
{
	TArray<TPair<FString, FCount>> Rows;
	for (const TPair<FString, FCount>& Each : Counts) Rows.Add(Each);
	Rows.Sort([](const TPair<FString, FCount>& L, const TPair<FString, FCount>& R)
	{
		return L.Value.Runs != R.Value.Runs ? L.Value.Runs > R.Value.Runs : L.Key < R.Key;
	});
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const TPair<FString, FCount>& Each : Rows)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(Key, Each.Key);
		Row->SetNumberField(TEXT("runs"), Each.Value.Runs);
		if (Each.Value.Purposes.Num() > 0) Row->SetArrayField(TEXT("purposes"), McpHandlerUtils::ToJsonStringArray(Each.Value.Purposes));
		Out.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Out;
}

void Count(TMap<FString, FCount>& Counts, const FString& Name, const FString& Purpose)
{
	FCount& Entry = Counts.FindOrAdd(Name);
	++Entry.Runs;
	if (!Purpose.IsEmpty() && Entry.Purposes.Num() < MaxPurposesPerCall) Entry.Purposes.AddUnique(Purpose);
}
} // namespace

void RecordRun(const FString& Purpose, const FString& CodeSha256, bool bSucceeded,
	const TArray<TSharedPtr<FJsonValue>>& Covered, const TArray<FString>& Uncovered)
{
	TSharedPtr<FJsonObject> Run = MakeShared<FJsonObject>();
	Run->SetStringField(TEXT("time"), FDateTime::UtcNow().ToIso8601());
	Run->SetStringField(TEXT("purpose"), Purpose.Left(500));
	Run->SetStringField(TEXT("codeSha256"), CodeSha256);
	Run->SetBoolField(TEXT("succeeded"), bSucceeded);
	Run->SetArrayField(TEXT("coveredBy"), Covered);
	Run->SetArrayField(TEXT("uncovered"), McpHandlerUtils::ToJsonStringArray(Uncovered));
	FString Line;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
	FJsonSerializer::Serialize(Run.ToSharedRef(), Writer);
	FFileHelper::SaveStringToFile(Line + TEXT("\n"), *GapLogPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
		&IFileManager::Get(), FILEWRITE_Append);
}

bool HandleListGaps(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	int32 RecentLimit = DefaultRecent;
	double Requested = 0;
	if (Payload.IsValid() && Payload->TryGetNumberField(TEXT("recent"), Requested)) RecentLimit = FMath::Clamp(static_cast<int32>(Requested), 0, MaxRecent);

	TArray<FString> Lines;
	FFileHelper::LoadFileToStringArray(Lines, *GapLogPath());
	TMap<FString, FCount> Uncovered;
	TMap<FString, FCount> PassedBy;
	TArray<TSharedPtr<FJsonValue>> Recent;
	int32 Runs = 0;
	int32 RunsWithGaps = 0;
	for (const FString& Line : Lines)
	{
		TSharedPtr<FJsonObject> Run;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Run) || !Run.IsValid()) continue;
		++Runs;
		const FString Purpose = Run->GetStringField(TEXT("purpose"));
		const TArray<TSharedPtr<FJsonValue>>* Calls = nullptr;
		if (Run->TryGetArrayField(TEXT("uncovered"), Calls) && Calls->Num() > 0)
		{
			++RunsWithGaps;
			for (const TSharedPtr<FJsonValue>& Call : *Calls) Count(Uncovered, Call->AsString(), Purpose);
		}
		const TArray<TSharedPtr<FJsonValue>>* Covered = nullptr;
		TSet<FString> Seen;
		if (Run->TryGetArrayField(TEXT("coveredBy"), Covered))
		{
			for (const TSharedPtr<FJsonValue>& Row : *Covered)
			{
				// The log is a file on disk: a row that is not an object is skipped, not read through a null object.
				const TSharedPtr<FJsonObject>* Object = nullptr;
				FString Capability;
				if (!Row.IsValid() || !Row->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("capability"), Capability))
				{
					continue;
				}
				if (!Seen.Contains(Capability)) { Seen.Add(Capability); Count(PassedBy, Capability, FString()); }
			}
		}
		Recent.Add(MakeShared<FJsonValueObject>(Run));
	}
	if (Recent.Num() > RecentLimit) Recent.RemoveAt(0, Recent.Num() - RecentLimit);

	TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
	Data->SetNumberField(TEXT("runs"), Runs);
	Data->SetNumberField(TEXT("runsWithGaps"), RunsWithGaps);
	Data->SetArrayField(TEXT("uncovered"), Ranked(Uncovered, TEXT("call")));
	Data->SetArrayField(TEXT("passedBy"), Ranked(PassedBy, TEXT("capability")));
	Data->SetArrayField(TEXT("recent"), Recent);
	Data->SetStringField(TEXT("logPath"), GapLogPath());
	Subsystem.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("%d Python run(s), %d with editor calls no capability covers (%d distinct)"), Runs,
			RunsWithGaps, Uncovered.Num()),
		Data);
	return true;
}
} // namespace McpPythonCoverage
