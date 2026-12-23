// Copyright (c) 2025 EngineWire Contributors
#include "Rig/McpRigRecordFile.h"

#if MCP_HAS_RIGLOGIC
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpRig
{
namespace
{
const TCHAR* const RecordName = TEXT("record.json");
const TCHAR* const NextName = TEXT("record-next.json");
const TCHAR* const EndedName = TEXT("record-ended.txt");

bool HasFiles(const FString& Folder)
{
	return FPaths::FileExists(Folder / RecordName) || FPaths::FileExists(Folder / NextName);
}
} // namespace

TSharedRef<FJsonObject> StampJson(const FMcpProjectFileStamp& Stamp)
{
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetBoolField(TEXT("valid"), Stamp.bValid && Stamp.bHashed);
	Json->SetStringField(TEXT("dev"), FString::Printf(TEXT("%llu"), (unsigned long long)Stamp.Dev));
	Json->SetStringField(TEXT("ino"), FString::Printf(TEXT("%llu"), (unsigned long long)Stamp.Ino));
	Json->SetStringField(TEXT("size"), FString::Printf(TEXT("%lld"), (long long)Stamp.Size));
	Json->SetStringField(TEXT("mtime"), FString::Printf(TEXT("%lld.%09lld"), (long long)Stamp.MtimeSec, (long long)Stamp.MtimeNsec));
	Json->SetStringField(TEXT("sha1"), BytesToHex(Stamp.Sha1, sizeof(Stamp.Sha1)));
	return Json;
}

FMcpProjectFileStamp StampOf(const TSharedPtr<FJsonObject>& Json)
{
	FMcpProjectFileStamp Stamp;
	FString Sec, Nsec;
	if (!Json || !Json->GetBoolField(TEXT("valid")) || !Json->GetStringField(TEXT("mtime")).Split(TEXT("."), &Sec, &Nsec)) return Stamp;
	const FString Sha1 = Json->GetStringField(TEXT("sha1"));
	if (Sha1.Len() != 40 || HexToBytes(Sha1, Stamp.Sha1) != 20) return Stamp;
	Stamp.Dev = FCString::Strtoui64(*Json->GetStringField(TEXT("dev")), nullptr, 10);
	Stamp.Ino = FCString::Strtoui64(*Json->GetStringField(TEXT("ino")), nullptr, 10);
	Stamp.Size = FCString::Atoi64(*Json->GetStringField(TEXT("size")));
	Stamp.MtimeSec = FCString::Atoi64(*Sec), Stamp.MtimeNsec = FCString::Atoi64(*Nsec);
	Stamp.bValid = Stamp.bHashed = true;
	return Stamp;
}

bool WriteRecord(const FString& Folder, const TSharedRef<FJsonObject>& Record, FString& OutWhy)
{
	FString Text;
	FJsonSerializer::Serialize(Record, TJsonWriterFactory<>::Create(&Text));
	if (!McpWriteProjectText(Folder / NextName, Text, OutWhy)) return false;
	// The engine's move removes the record there first: stopped between the two, the next one is whole at its own name.
	const bool bPlaced = IFileManager::Get().Move(*(Folder / RecordName), *(Folder / NextName));
	if (!bPlaced) OutWhy = FString::Printf(TEXT("'%s' could not be put in place."), *(Folder / RecordName));
	return bPlaced;
}

bool HasRecord(const FString& Folder)
{
	return HasFiles(Folder) && !IsMarkedEnded(Folder);
}

TSharedPtr<FJsonObject> ReadRecord(const FString& Folder, ERecordFound& OutFound)
{
	bool bUnread = false;
	for (const TCHAR* const Name : {NextName, RecordName})
	{
		FString Text;
		TSharedPtr<FJsonObject> Record;
		const FString File = Folder / Name;
		if (!FPaths::FileExists(File)) continue;
		const bool bRead = FFileHelper::LoadFileToString(Text, *File);
		bUnread = bUnread || !bRead;
		if (!bRead || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Record) || !Record) continue;
		OutFound = ERecordFound::Whole;
		return Record;
	}
	OutFound = bUnread ? ERecordFound::Unread : FPaths::FileExists(Folder / RecordName) ? ERecordFound::Damaged : ERecordFound::PartOfFirst;
	return nullptr;
}

bool IsMarkedEnded(const FString& Folder)
{
	return FPaths::FileExists(Folder / EndedName);
}

ERecordEnd EndRecord(const FString& Folder, FString& OutWhy)
{
	// The next one first: stopped between the two, the record there still tells all. What said it ended goes last.
	const auto Remove = [&Folder](const TCHAR* Name) { IFileManager::Get().Delete(*(Folder / Name), false, true, true); };
	Remove(NextName);
	Remove(RecordName);
	if (!HasFiles(Folder)) return Remove(EndedName), ERecordEnd::Gone;
	const bool bMarked = IsMarkedEnded(Folder) || McpWriteProjectText(Folder / EndedName, TEXT("The compile recorded here has ended: nothing of it is to be put back.\n"), OutWhy);
	return bMarked ? ERecordEnd::Marked : ERecordEnd::Standing;
}
} // namespace McpRig
#endif
