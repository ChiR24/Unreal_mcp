#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProjectFile/McpProjectFileTestFolder.h"

#if !PLATFORM_WINDOWS
#include <sys/file.h>
#endif

// What each call of the project-file writer does with what it finds at the name: the expected file replaced, any other
// refused and left as it is; a file made only where none is; a removal only of the file named; a read-only file refused
// by every call that would change it; whether a call would take a file told beforehand, nothing changed; a read whole with
// its stamp. On Linux and Mac also: the file's access kept, a
// first file's given as an ordinary create's, a file with two names written in place, a name holding no plain file
// refused, a folder held by another write refused once the wait runs out, and so is a write that could not be named for
// the editor's next start (one in place needs no name); a folder made for this user alone, and told from one others may
// write in; and no folder of the writer's own left beside the name.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpProjectFileOutcomeTest, "EngineWire.Foundation.ProjectFile.Outcomes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpProjectFileOutcomeTest::RunTest(const FString&)
{
	using namespace McpProjectFileTest;
	const FString Folder = FreshFolder(TEXT("Outcomes"));
	const FString File = Folder / TEXT("Out.bin");
	const TArray<uint8> First = BytesOf("first"), Second = BytesOf("second bytes"), Theirs = BytesOf("theirs");
	FString Error;
	TArray<uint8> Read;
	FMcpProjectFileStamp Stamp, Written, Again;

	TestTrue(TEXT("no file reads as none"), McpReadProjectFile(File, Read, Stamp, Error) && !Stamp.bValid && Read.Num() == 0);
	TestTrue(TEXT("removing where none is has nothing to do"), McpRemoveProjectFile(File, Stamp, Error) && !FPaths::FileExists(File));
	FMcpProjectFileStamp Phantom;
	Phantom.bValid = true;
	TestFalse(TEXT("an expected file not there is refused"), McpReplaceProjectFile(File, First, Phantom, Written, Error));
	TestTrue(TEXT("and nothing is made"), !FPaths::FileExists(File) && Error.Contains(TEXT("not there")));
	TestTrue(TEXT("a first file is made where none is"), McpReplaceProjectFile(File, First, FMcpProjectFileStamp(), Written, Error) && Holds(File, First));
	TestTrue(TEXT("the stamp it gives is the file read back"), McpReadProjectFile(File, Read, Stamp, Error) && Read == First && Stamp.bHashed && Stamp.Same(Written));
	TestFalse(TEXT("not made again where one is"), McpReplaceProjectFile(File, Second, FMcpProjectFileStamp(), Again, Error));
	TestTrue(TEXT("the file there stays"), Holds(File, First));
	TestTrue(TEXT("whether a call would take it is told, nothing changed"), McpMayChangeProjectFile(File, Stamp, Error) &&
		McpReadProjectFile(File, Read, Again, Error) && Again.Same(Stamp) && Read == First);
	TestTrue(TEXT("the expected file is replaced"), McpReplaceProjectFile(File, Second, Stamp, Written, Error) && Holds(File, Second));
	TestFalse(TEXT("a file no longer the one expected is not replaced"), McpReplaceProjectFile(File, Theirs, Stamp, Again, Error));
	TestTrue(TEXT("it stays, and the refusal says so"), Holds(File, Second) && Error.Contains(TEXT("not the one expected")));
	TestTrue(TEXT("nor would one be taken"), !McpMayChangeProjectFile(File, Stamp, Error) && Error.Contains(TEXT("not the one expected")));
	TestFalse(TEXT("another file is not removed"), McpRemoveProjectFile(File, Stamp, Error));
	TestTrue(TEXT("it stays, and the refusal says so"), Holds(File, Second) && Error.Contains(TEXT("not the one this call made")));
	TestTrue(TEXT("the file named is removed"), McpRemoveProjectFile(File, Written, Error) && !FPaths::FileExists(File));
	TestTrue(TEXT("and would not be taken now"), !McpMayChangeProjectFile(File, Written, Error) && Error.Contains(TEXT("not there")));
	TestTrue(TEXT("a write puts its bytes whatever is there"), McpWriteProjectFile(File, First, Error) && McpWriteProjectFile(File, Second, Error) && Holds(File, Second));
	TestFalse(TEXT("a file outside the project is refused"), McpWriteProjectFile(FPaths::ConvertRelativePathToFull(FPaths::RootDir()) / TEXT("Outside.bin"), First, Error));
	TestTrue(TEXT("the refusal says why"), Error.Contains(TEXT("not a file inside the project")));
	// A read-only file (one source control has not checked out, say): refused as an ordinary write of it is.
	const FString Locked = Folder / TEXT("Locked.bin");
	IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
	TestTrue(TEXT("a read-only file"), McpWriteProjectFile(Locked, First, Error) && McpReadProjectFile(Locked, Read, Stamp, Error) && Disk.SetReadOnly(*Locked, true));
	TestFalse(TEXT("is not written over"), McpWriteProjectFile(Locked, Second, Error));
	TestTrue(TEXT("the refusal says it could not be opened for writing"), Error.Contains(TEXT("could not be opened for writing")));
	TestFalse(TEXT("nor replaced, though it is the file expected"), McpReplaceProjectFile(Locked, Second, Stamp, Written, Error));
	TestTrue(TEXT("saying so"), Error.Contains(TEXT("could not be opened for writing")));
	TestTrue(TEXT("told beforehand too"), !McpMayChangeProjectFile(Locked, Stamp, Error) && Error.Contains(TEXT("could not be opened for writing")));
	TestFalse(TEXT("nor removed"), McpRemoveProjectFile(Locked, Stamp, Error));
	TestTrue(TEXT("it stays the same file, read-only"), McpReadProjectFile(Locked, Read, Again, Error) && Read == First && Again.Same(Stamp) && Disk.IsReadOnly(*Locked));
	TestTrue(TEXT("written once it is writable again"), Disk.SetReadOnly(*Locked, false) && McpWriteProjectFile(Locked, Second, Error) && Holds(Locked, Second));
#if !PLATFORM_WINDOWS
	// Access: kept across a write; a first file gets what an ordinary create there gives (the umask, or the folder's
	// default access list, applied), as one made here by open shows.
	const int Plain = open(TCHAR_TO_UTF8(*(Folder / TEXT("Plain.bin"))), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0664);
	if (Plain >= 0) close(Plain);
	chmod(TCHAR_TO_UTF8(*File), 0640);
	TestTrue(TEXT("written over a file only its group may read"), McpWriteProjectFile(File, First, Error) && Holds(File, First));
	TestEqual(TEXT("its access is kept"), ModeOf(File), 0640);
	TestTrue(TEXT("a first file"), McpWriteProjectFile(Folder / TEXT("Made.bin"), First, Error));
	TestEqual(TEXT("gets an ordinary create's access"), ModeOf(Folder / TEXT("Made.bin")), ModeOf(Folder / TEXT("Plain.bin")));
	// A file with a second name is written in place, so both names keep one file.
	TestTrue(TEXT("a second name"), link(TCHAR_TO_UTF8(*File), TCHAR_TO_UTF8(*(Folder / TEXT("Twin.bin")))) == 0);
	TestTrue(TEXT("written through one"), McpWriteProjectFile(File, Theirs, Error) && Holds(File, Theirs) && Holds(Folder / TEXT("Twin.bin"), Theirs));
	chmod(TCHAR_TO_UTF8(*File), 0440);
	TestFalse(TEXT("not when it is read-only"), McpWriteProjectFile(File, First, Error));
	TestTrue(TEXT("saying it could not be opened for writing, and why"), Error.Contains(TEXT("could not be opened for writing (")) && Holds(File, Theirs));
	chmod(TCHAR_TO_UTF8(*File), 0640);
	// A file this user may write but not read: written whatever is there, as an ordinary write of it is.
	const FString Unread = Folder / TEXT("Unread.bin");
	TestTrue(TEXT("a file only to be written"), McpWriteProjectFile(Unread, First, Error) && chmod(TCHAR_TO_UTF8(*Unread), 0200) == 0);
	TestTrue(TEXT("is written"), McpWriteProjectFile(Unread, Second, Error) && ModeOf(Unread) == 0200);
	TestTrue(TEXT("whole"), chmod(TCHAR_TO_UTF8(*Unread), 0600) == 0 && Holds(Unread, Second) && unlink(TCHAR_TO_UTF8(*Unread)) == 0);
	// A write that could not be named for the editor's next start is refused before anything is moved; one done in place
	// leaves nothing to put right, so it needs no name.
	const FString Registry = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/FileOps"));
	const int Access = ModeOf(Registry);
	TestTrue(TEXT("the registry closed"), Access > 0 && chmod(TCHAR_TO_UTF8(*Registry), 0500) == 0);
	TestTrue(TEXT("a file with two names is written"), McpWriteProjectFile(File, Second, Error) && McpWriteProjectFile(File, Theirs, Error));
	TestFalse(TEXT("a write that makes a new file is refused"), McpWriteProjectFile(Folder / TEXT("Made.bin"), Second, Error));
	chmod(TCHAR_TO_UTF8(*Registry), mode_t(Access));
	TestTrue(TEXT("saying so, the file as it was"), Error.Contains(TEXT("could not be named in Saved/EngineWire/FileOps")) && Holds(Folder / TEXT("Made.bin"), First));
	// So is a file in a folder that takes no new entries, and that is told beforehand.
	const FString Closed = Folder / TEXT("Closed"), Inside = Closed / TEXT("In.bin");
	TestTrue(TEXT("a file in a folder closed to new entries"), McpWriteProjectFile(Inside, First, Error) && McpReadProjectFile(Inside, Read, Stamp, Error) && chmod(TCHAR_TO_UTF8(*Closed), 0500) == 0);
	TestTrue(TEXT("would not be taken"), !McpMayChangeProjectFile(Inside, Stamp, Error) && Error.Contains(TEXT("could not be made beside it")));
	TestTrue(TEXT("nor is it, and it stays"), !McpReplaceProjectFile(Inside, Second, Stamp, Written, Error) && Error.Contains(TEXT("could not be made beside it")) && Holds(Inside, First));
	TestTrue(TEXT("taken once the folder is open"), chmod(TCHAR_TO_UTF8(*Closed), 0700) == 0 && McpMayChangeProjectFile(Inside, Stamp, Error) && McpRemoveProjectFile(Inside, Stamp, Error) && rmdir(TCHAR_TO_UTF8(*Closed)) == 0);
	const int32 Named = NamesIn(Registry).Num();
	// A folder for copies of files others may not read.
	TestTrue(TEXT("a folder of its own"), McpMakeOwnProjectFolder(Folder / TEXT("Own"), Error) && ModeOf(Folder / TEXT("Own")) == 0700);
	TestFalse(TEXT("not made where one is"), McpMakeOwnProjectFolder(Folder / TEXT("Own"), Error));
	TestTrue(TEXT("told as this user's own"), McpIsOwnProjectFolder(Folder / TEXT("Own"), Error));
	TestTrue(TEXT("let its group write in it"), chmod(TCHAR_TO_UTF8(*(Folder / TEXT("Own"))), 0770) == 0);
	TestFalse(TEXT("it is not any more"), McpIsOwnProjectFolder(Folder / TEXT("Own"), Error));
	TestTrue(TEXT("and why"), Error.Contains(TEXT("only this user may write in")));
	rmdir(TCHAR_TO_UTF8(*(Folder / TEXT("Own"))));
	// A name holding no plain file is refused, and what is there stays.
	TestTrue(TEXT("a pipe at the name"), mkfifo(TCHAR_TO_UTF8(*(Folder / TEXT("Pipe"))), 0600) == 0);
	TestFalse(TEXT("is not written"), McpWriteProjectFile(Folder / TEXT("Pipe"), First, Error));
	TestTrue(TEXT("it stays a pipe, and the refusal says so"), Error.Contains(TEXT("no plain file")) && S_ISFIFO([&] { struct stat At = {}; lstat(TCHAR_TO_UTF8(*(Folder / TEXT("Pipe"))), &At); return At.st_mode; }()));
	TestFalse(TEXT("a pipe is not read"), McpReadProjectFile(Folder / TEXT("Pipe"), Read, Stamp, Error));
	// One of 3 GiB (with no bytes on disk) is refused by its size.
	const FString Large = Folder / TEXT("Large.bin");
	TestTrue(TEXT("a file too large to give"), McpWriteProjectFile(Large, First, Error) && truncate(TCHAR_TO_UTF8(*Large), off_t(3) << 30) == 0);
	TestTrue(TEXT("is refused as that"), !McpReadProjectFile(Large, Read, Stamp, Error) && !Stamp.bValid && Read.Num() == 0 && Error.Contains(TEXT("too large to be read whole")) && unlink(TCHAR_TO_UTF8(*Large)) == 0);
	TestTrue(TEXT("a folder at the name"), IFileManager::Get().MakeDirectory(*(Folder / TEXT("Sub")), false));
	TestFalse(TEXT("is not written"), McpWriteProjectFile(Folder / TEXT("Sub"), First, Error));
	TestTrue(TEXT("and stays"), IFileManager::Get().DirectoryExists(*(Folder / TEXT("Sub"))));
	// Another write holding the folder: refused once the wait runs out, nothing changed.
	const int Held = open(TCHAR_TO_UTF8(*Folder), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	TestTrue(TEXT("the folder held as another write holds it"), Held >= 0 && flock(Held, LOCK_EX | LOCK_NB) == 0);
	const int Wait = McpFileProtocol::LockWaitMs;
	McpFileProtocol::LockWaitMs = 100;
	TestFalse(TEXT("a write there waits, then is refused"), McpWriteProjectFile(File, First, Error));
	TestTrue(TEXT("saying so, the file as it was"), Error.Contains(TEXT("held it past the wait")) && Holds(File, Theirs));
	McpFileProtocol::LockWaitMs = Wait;
	if (Held >= 0) close(Held);
	TestTrue(TEXT("written once the other write let go"), McpWriteProjectFile(File, First, Error) && Holds(File, First));
	TestEqual(TEXT("no folder of the writer's own is left"), OpFoldersIn(Folder), 0);
	TestEqual(TEXT("nor anything beside the files written"), NamesIn(Folder).Num(), 7);
	// More op folders than a refusal names, none of them readable: each is looked at and left, and all are counted.
	const FString Many = Folder / TEXT("Many");
	for (int32 Index = 0; Index < 40; ++Index)
		TestTrue(TEXT("a file in an op folder with no journal"), FFileHelper::SaveArrayToFile(First, *(Many / FString::Printf(TEXT(".mcp-op-%016x/old"), Index))));
	TestTrue(TEXT("a folder at the name"), IFileManager::Get().MakeDirectory(*(Many / TEXT("Sub")), false));
	TestFalse(TEXT("is not written"), McpWriteProjectFile(Many / TEXT("Sub"), First, Error));
	TestTrue(TEXT("the refusal names eight op folders and counts the rest"), Error.Contains(TEXT("left as they are: .mcp-op-")) && Error.EndsWith(TEXT(" and 32 more.")));
	TestEqual(TEXT("and every one is left as it was"), OpFoldersIn(Many), 40);
	TestEqual(TEXT("none of these writes is still named for the next start"), NamesIn(Registry).Num(), Named);
#endif
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}
#endif
