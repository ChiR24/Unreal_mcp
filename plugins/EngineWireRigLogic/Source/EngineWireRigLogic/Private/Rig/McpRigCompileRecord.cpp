// Copyright (c) 2025 EngineWire Contributors
#include "Rig/McpRigCompileRecord.h"

#if MCP_HAS_RIGLOGIC
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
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

enum class EOutput : uint8
{
	AsKept, // or nothing of this compile's is there
	Ours,   // the file there is the one this compile left
	Other,  // it is not, or it cannot be told
};

// What one recorded output holds now, nothing changed: OutKept ready for PutBackFile where it is Ours, OutWhy said where
// it is Other.
EOutput JudgeRecorded(const FString& Folder, const TSharedPtr<FJsonObject>& Entry, FKeptFile& OutKept, FString& OutWhy)
{
	OutKept.Path = Entry->GetStringField(TEXT("path"));
	OutKept.bHad = Entry->GetBoolField(TEXT("had"));
	const FFileState Written = FileStateWritten(StampOf(Entry->GetObjectField(TEXT("written"))));
	const bool bUnderWay = Entry->GetBoolField(TEXT("underWay"));
	if (!Written.bThere && !bUnderWay) return EOutput::AsKept;
	if (!OutKept.Path.EndsWith(TEXT(".dna")) && !FPackageName::IsPackageFilename(OutKept.Path))
	{
		OutWhy = TEXT("it is not a file a compile writes");
		return EOutput::Other;
	}
	const FFileState Kept = FileStateWritten(StampOf(Entry->GetObjectField(TEXT("kept"))));
	const FFileState Now = FileStateAt(OutKept.Path, nullptr, &OutWhy);
	if (Now.bUnread) return EOutput::Other;
	// One this compile put there is gone only where its folder can be looked in: a folder not there now may be back with it.
	const FMcpProjectFileStamp Made = bUnderWay ? StampOf(Entry->GetObjectField(TEXT("staged"))) : Written.Stamp;
	if ((Written.bThere || Made.bValid) && !Now.bThere && !FPaths::DirectoryExists(FPaths::GetPath(OutKept.Path)))
	{
		OutWhy = TEXT("its folder is not there");
		return EOutput::Other;
	}
	if (OutKept.bHad ? Now == Kept : !Now.bThere) return EOutput::AsKept;
	// A write under way when the editor stopped: it had changed nothing yet, or the very file it was about to put there is
	// there, or what is there is not known to be this compile's (the same bytes may be another writer's).
	const FFileState Before = FileStateWritten(StampOf(Entry->GetObjectField(TEXT("beforeSave"))));
	if (bUnderWay && (Before.bThere ? Now == Before : !Now.bThere)) return EOutput::AsKept;
	if (!Now.bThere || !Now.Stamp.Same(Made))
	{
		OutWhy = bUnderWay ? TEXT("the editor stopped while a write of it was under way, and the file there is not known to be this compile's")
			: TEXT("the file there is not the one this compile left");
		return EOutput::Other;
	}
	OutKept.Written = Now;
	// Looked at for every output before the first goes back: one that could not (read-only, say) keeps them all.
	if (!McpMayChangeProjectFile(OutKept.Path, Now.Stamp, OutWhy))
	{
		OutWhy.RemoveFromEnd(TEXT("."));
		return EOutput::Other;
	}
	FMcpProjectFileStamp Copy;
	if (!OutKept.bHad || (McpReadProjectFile(Folder / Entry->GetStringField(TEXT("copy")), OutKept.Bytes, Copy, OutWhy) && FileStateOf(OutKept.Bytes) == Kept))
		return EOutput::Ours;
	OutWhy = TEXT("its copy beside the record is not the file kept");
	return EOutput::Other;
}

// The note left for recovery by hand, beside the copies where any file was there before: what could not be put back,
// then whose each copy is. The record goes once the note is there, not before: it is all that says so until then. False
// where the note could not be written: the record and the copies stay.
bool WriteLeftNote(const FString& Folder, const TArray<FString>& Left, const TArray<TPair<FString, FString>>& Copies)
{
	FString Note = TEXT("Not put back:\n") + FString::Join(Left, TEXT("\n")) +
		(Copies.Num() ? TEXT("\n\nEach file as it was before the compile wrote it:\n") : TEXT("\n\nNone of the compile's files was there before it, so none is kept here.\n"));
	for (const TPair<FString, FString>& Copy : Copies) Note += FString::Printf(TEXT("%s -> %s\n"), *Copy.Key, *Copy.Value);
	FString Error;
	const bool bNoted = McpWriteProjectText(Folder / TEXT("left.txt"), Note, Error);
	if (bNoted) IFileManager::Get().Delete(*(Folder / RecordName));
	else UE_LOG(LogMcpRigCompileRecord, Warning, TEXT("%s The record beside the kept files stays, and is tried again at the next start."), *Error);
	return bNoted;
}

// The record's folder removed: the record first, then the hold on it, then the rest, so an editor that takes the hold
// after this one finds no record to act on.
void RemoveRecord(const FString& Folder, FRecordHold& Hold)
{
	IFileManager::Get().Delete(*(Folder / RecordName), false, true, true);
	Hold.LetGo();
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
}

// A record found at Folder and held: its compile put back whole, or left whole where one of its outputs is no longer the
// file it left, cannot be told or could not be changed now (then, and where another writer took a file as it was put
// back, logged and noted beside the copies). True when all of it was put back.
bool PutBackOne(const FString& Folder, FRecordHold& Hold)
{
	FString Text;
	TSharedPtr<FJsonObject> Record;
	TArray<TSharedPtr<FJsonValue>> Entries;
	if (FFileHelper::LoadFileToString(Text, *(Folder / RecordName)) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Record) && Record)
		Entries = Record->GetArrayField(TEXT("files"));
	// The latest written first: a file written twice (a package the mesh's save wrote again) is the later write's, or
	// where that one changed nothing the earlier's.
	Entries.Sort([](const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B)
		{ return A->AsObject()->GetIntegerField(TEXT("order")) > B->AsObject()->GetIntegerField(TEXT("order")); });
	TArray<FString> Left;
	TArray<TPair<FString, FString>> Copies;
	TArray<FKeptFile> Ours;
	TSet<FString> Judged;
	const auto Leave = [&Left](const FString& Path, const FString& Why) { Left.Add(FString::Printf(TEXT("%s (%s)"), *Path, *Why)); };
	for (const TSharedPtr<FJsonValue>& Value : Entries)
	{
		FString Why;
		FKeptFile Kept;
		const TSharedPtr<FJsonObject> Entry = Value->AsObject();
		const FString Path = Entry->GetStringField(TEXT("path"));
		if (Entry->GetBoolField(TEXT("had"))) Copies.Emplace(Entry->GetStringField(TEXT("copy")), Path);
		const EOutput Output = Judged.Contains(Path) ? EOutput::AsKept : JudgeRecorded(Folder, Entry, Kept, Why);
		if (Output != EOutput::AsKept) Judged.Add(Path);
		if (Output == EOutput::Ours) Ours.Add(MoveTemp(Kept));
		if (Output == EOutput::Other) Leave(Path, Why);
	}
	if (!Record) Leave(Folder, TEXT("its record could not be read"));
	const bool bTried = Left.Num() == 0;
	for (const FKeptFile& Kept : Ours)
	{
		FString Why = TEXT("as this compile wrote it, to stay with the others");
		if (!bTried || !PutBackFile(Kept, Why)) Leave(Kept.Path, Why);
	}
	if (Left.Num() == 0) RemoveRecord(Folder, Hold);
	else
	{
		const FString Noted = WriteLeftNote(Folder, Left, Copies) ? FString::Printf(TEXT(" (noted in %s, with each file as it was kept)"), *Folder) : FString();
		UE_LOG(LogMcpRigCompileRecord, Warning, TEXT("A compile_rig_profile the editor did not finish was %s%s: %s"),
			bTried ? TEXT("not put back in full") : TEXT("left as it is"), *Noted, *FString::Join(Left, TEXT(", ")));
	}
	return Left.Num() == 0;
}
} // namespace

bool FCompileRecord::Begin(const TArray<const FKeptFile*>& InFiles, FString& OutWhy)
{
	Folder = RecordsFolder() / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Files = InFiles;
	// Held before the record is there, so no other editor ever finds it unheld. Where the file system has no locks it
	// goes on unheld: another editor cannot hold it either, and acts on no record it does not hold.
	if (!McpMakeOwnProjectFolder(Folder, OutWhy) || Hold.Take(Folder, OutWhy) == ERecordHold::Refused) return false;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
		if (Files[Index]->bHad && !McpWriteProjectFile(Folder / FString::Printf(TEXT("kept-%d"), Index), Files[Index]->Bytes, OutWhy)) return false;
	return Write(OutWhy);
}

bool FCompileRecord::Note(const FKeptFile& File, bool bUnderWay, FString& OutWhy, const FMcpProjectFileStamp& Staged)
{
	Order.Add(&File, ++Next);
	// One saved that could not be shown to be this compile's stays under way: at a start it is not known either.
	if (bUnderWay || File.bUnproved) UnderWay.Add(&File, Staged);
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
		Entry->SetObjectField(TEXT("staged"), StampJson(UnderWay.FindRef(&File)));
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
	if (Folder.IsEmpty()) return FString();
	TArray<TPair<FString, FString>> Copies;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
		if (Files[Index]->bHad) Copies.Emplace(FString::Printf(TEXT("kept-%d"), Index), Files[Index]->Path);
	FString Kept = Folder;
	if (!WriteLeftNote(Folder, Left, Copies)) Kept.Reset(); // no note there to tell of
	else FPaths::MakePathRelativeTo(Kept, *FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
	Hold.LetGo();
	Folder.Reset();
	return Kept;
}

void FCompileRecord::End()
{
	if (!Folder.IsEmpty()) RemoveRecord(Folder, Hold);
	Folder.Reset();
}

int32 PutBackUnfinishedCompiles()
{
	TArray<FString> Folders;
	IFileManager::Get().FindFiles(Folders, *(RecordsFolder() / TEXT("*")), false, true);
	int32 Count = 0;
	for (const FString& Name : Folders)
	{
		const FString Folder = RecordsFolder() / Name, Record = Folder / RecordName;
		if (!FPaths::FileExists(Record)) continue; // one already put back as far as it could be
		FString Why;
		if (!McpIsOwnProjectFolder(Folder, Why))
		{
			UE_LOG(LogMcpRigCompileRecord, Warning, TEXT("Left a recorded compile_rig_profile as it is, as another user may have written it: %s"), *Why);
			continue;
		}
		FRecordHold Hold;
		const bool bHeld = Hold.Take(Folder, Why) == ERecordHold::Held;
		if (!FPaths::FileExists(Record))
		{
			// Finished by its editor since: the file this hold made goes again, and the folder if that was all it held.
			Hold.LetGo();
			IFileManager::Get().DeleteDirectory(*Folder, false, false);
			continue;
		}
		if (!bHeld)
		{
			UE_LOG(LogMcpRigCompileRecord, Display, TEXT("Left the compile_rig_profile recorded in %s as it is: another editor is running it, or no lock can be had there to tell (%s)"), *Folder, *Why);
			continue;
		}
		Count += PutBackOne(Folder, Hold) ? 1 : 0;
	}
	if (Count > 0) UE_LOG(LogMcpRigCompileRecord, Display, TEXT("Put back %d compile_rig_profile runs the editor did not finish."), Count);
	return Count;
}
} // namespace McpRig
#endif
