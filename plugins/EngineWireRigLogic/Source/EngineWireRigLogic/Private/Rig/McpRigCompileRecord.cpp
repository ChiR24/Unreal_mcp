// Copyright (c) 2025 EngineWire Contributors
#include "Rig/McpRigCompileRecord.h"

#if MCP_HAS_RIGLOGIC
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogMcpRigCompileRecord, Log, All);

namespace McpRig
{
namespace
{
const TCHAR* const RecordName = TEXT("record.json");

FString RecordsFolder()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/RigCompiles"));
}

// A stamp as text: none, or each field (64-bit numbers as strings, the SHA-1 as hex).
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

// One recorded output put back as a failed compile's is, unless it is already as kept: true when it is (or nothing of
// this call's is there), else Why says what is left and why.
bool PutBackRecorded(const FString& Folder, const TSharedPtr<FJsonObject>& Entry, FString& Why)
{
	FKeptFile Kept;
	Kept.Path = Entry->GetStringField(TEXT("path"));
	Kept.bHad = Entry->GetBoolField(TEXT("had"));
	const FMcpProjectFileStamp KeptStamp = StampOf(Entry->GetObjectField(TEXT("kept")));
	FMcpProjectFileStamp CopyStamp;
	if (Kept.bHad && (!McpReadProjectFile(Folder / Entry->GetStringField(TEXT("copy")), Kept.Bytes, CopyStamp, Why) ||
						 FMemory::Memcmp(CopyStamp.Sha1, KeptStamp.Sha1, sizeof(CopyStamp.Sha1)) != 0))
	{
		Why = TEXT("its copy beside the record is not the file kept, so it was not put back");
		return false;
	}
	Kept.Kept = Kept.bHad ? FileStateOf(Kept.Bytes) : FFileState();
	const FFileState Now = FileStateAt(Kept.Path, nullptr, &Why);
	if (!Now.bUnread && (Kept.bHad ? Now == Kept.Kept : !Now.bThere)) return true; // already as it was
	Kept.Written = FileStateWritten(StampOf(Entry->GetObjectField(TEXT("written"))));
	if (Kept.Written.bThere) return PutBackFile(Kept, Why);
	if (!Entry->GetBoolField(TEXT("underWay"))) return true; // nothing of this call's was written there
	// A write under way when the editor stopped: nothing changed, or the bytes it was writing are there (then that file
	// is put back while it still is), or what is there cannot be told from another writer's.
	const FFileState Before = FileStateWritten(StampOf(Entry->GetObjectField(TEXT("beforeSave"))));
	if (Now == Before || (!Before.bThere && !Now.bThere && !Now.bUnread)) return true;
	if (Now.bThere && !Now.bUnread && Now.Hash.ToString() == Entry->GetStringField(TEXT("pending")))
	{
		Kept.Written = Now;
		return PutBackFile(Kept, Why);
	}
	Why = TEXT("the editor stopped while a write of it was under way, so whether the file there is this compile's is not known: left as it is");
	return false;
}

// The note left beside copies kept for recovery by hand: what could not be put back, then whose each copy is.
void WriteLeftNote(const FString& Folder, const TArray<FString>& Left, const TArray<TPair<FString, FString>>& Copies)
{
	FString Note = TEXT("Not put back:\n") + FString::Join(Left, TEXT("\n")) + TEXT("\n\nEach file as it was before the compile wrote it:\n");
	for (const TPair<FString, FString>& Copy : Copies) Note += FString::Printf(TEXT("%s -> %s\n"), *Copy.Key, *Copy.Value);
	FString Error;
	McpWriteProjectText(Folder / TEXT("left.txt"), Note, Error);
	IFileManager::Get().Delete(*(Folder / RecordName));
}

// A record found at Folder, put back; what could not be is logged and noted beside its copy, and the record goes.
void PutBackOne(const FString& Folder)
{
	FString Text;
	TSharedPtr<FJsonObject> Record;
	TArray<TSharedPtr<FJsonValue>> Entries;
	if (FFileHelper::LoadFileToString(Text, *(Folder / RecordName)) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Record) && Record)
		Entries = Record->GetArrayField(TEXT("files"));
	// The latest written first, so a file written twice (a package the mesh's save wrote again) goes back to as kept.
	Entries.Sort([](const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B)
		{ return A->AsObject()->GetIntegerField(TEXT("order")) > B->AsObject()->GetIntegerField(TEXT("order")); });
	TArray<FString> Left;
	TArray<TPair<FString, FString>> Copies;
	for (const TSharedPtr<FJsonValue>& Value : Entries)
	{
		FString Why;
		const TSharedPtr<FJsonObject> Entry = Value->AsObject();
		if (Entry->GetBoolField(TEXT("had"))) Copies.Emplace(Entry->GetStringField(TEXT("copy")), Entry->GetStringField(TEXT("path")));
		if (!PutBackRecorded(Folder, Entry, Why)) Left.Add(FString::Printf(TEXT("%s (%s)"), *Entry->GetStringField(TEXT("path")), *Why));
	}
	if (!Record) Left.Add(FString::Printf(TEXT("%s (its record could not be read)"), *Folder));
	if (Left.Num() == 0)
	{
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		return;
	}
	UE_LOG(LogMcpRigCompileRecord, Warning, TEXT("A compile_rig_profile the editor did not finish could not be put back in full (the files as kept are in %s): %s"),
		*Folder, *FString::Join(Left, TEXT(", ")));
	WriteLeftNote(Folder, Left, Copies);
}
} // namespace

bool FCompileRecord::Begin(const TArray<const FKeptFile*>& InFiles, FString& OutWhy)
{
	Folder = RecordsFolder() / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Files = InFiles;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
		if (Files[Index]->bHad && !McpWriteProjectFile(Folder / FString::Printf(TEXT("kept-%d"), Index), Files[Index]->Bytes, OutWhy)) return false;
	return Write(OutWhy);
}

bool FCompileRecord::Note(const FKeptFile& File, bool bUnderWay, FString& OutWhy, const FSHAHash* Pending)
{
	Order.Add(&File, ++Next);
	if (bUnderWay) UnderWay.Add(&File, Pending ? Pending->ToString() : FString());
	else UnderWay.Remove(&File);
	return Folder.IsEmpty() || Write(OutWhy);
}

bool FCompileRecord::Write(FString& OutWhy) const
{
	TArray<TSharedPtr<FJsonValue>> Entries;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		const FKeptFile& File = *Files[Index];
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("path"), File.Path);
		Entry->SetBoolField(TEXT("had"), File.bHad);
		Entry->SetStringField(TEXT("copy"), FString::Printf(TEXT("kept-%d"), Index));
		Entry->SetObjectField(TEXT("kept"), StampJson(File.Kept.Stamp));
		Entry->SetObjectField(TEXT("written"), StampJson(File.Written.bThere ? File.Written.Stamp : FMcpProjectFileStamp()));
		Entry->SetBoolField(TEXT("underWay"), UnderWay.Contains(&File));
		Entry->SetStringField(TEXT("pending"), UnderWay.FindRef(&File));
		Entry->SetObjectField(TEXT("beforeSave"), StampJson(File.BeforeSave.Stamp));
		Entry->SetNumberField(TEXT("order"), Order.FindRef(&File));
		Entries.Add(MakeShared<FJsonValueObject>(Entry));
	}
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetArrayField(TEXT("files"), Entries);
	FString Text;
	FJsonSerializer::Serialize(Record, TJsonWriterFactory<>::Create(&Text));
	return McpWriteProjectText(Folder / RecordName, Text, OutWhy);
}

FString FCompileRecord::Keep(const TArray<FString>& Left)
{
	TArray<TPair<FString, FString>> Copies;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
		if (Files[Index]->bHad) Copies.Emplace(FString::Printf(TEXT("kept-%d"), Index), Files[Index]->Path);
	const FString Kept = Copies.Num() ? Folder : FString();
	if (!Kept.IsEmpty()) WriteLeftNote(Folder, Left, Copies);
	else End();
	Folder.Reset();
	return Kept;
}

void FCompileRecord::End()
{
	if (!Folder.IsEmpty()) IFileManager::Get().DeleteDirectory(*Folder, false, true);
	Folder.Reset();
}

int32 PutBackUnfinishedCompiles()
{
	TArray<FString> Folders;
	IFileManager::Get().FindFiles(Folders, *(RecordsFolder() / TEXT("*")), false, true);
	int32 Count = 0;
	for (const FString& Name : Folders)
	{
		if (!FPaths::FileExists(RecordsFolder() / Name / RecordName)) continue; // one already put back as far as it could be
		PutBackOne(RecordsFolder() / Name);
		++Count;
	}
	if (Count > 0) UE_LOG(LogMcpRigCompileRecord, Display, TEXT("Put back %d compile_rig_profile runs the editor did not finish."), Count);
	return Count;
}
} // namespace McpRig
#endif
