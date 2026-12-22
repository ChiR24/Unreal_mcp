#if !defined(_WIN32)
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocolPrivate.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>

namespace McpFileProtocol
{
namespace Detail
{
namespace
{
constexpr char Magic[8] = {'M', 'C', 'P', 'O', 'P', '1', '\n', '\0'};

// The journal as stored: magic, kind, want, the expected identity, the leaf's length and bytes.
struct FStored
{
	char Magic[8];
	uint8_t Kind, Want, bValid, bHashed;
	uint32_t LeafLength;
	uint64_t Dev, Ino;
	int64_t Size, MtimeSec, MtimeNsec;
	uint8_t Sha1[20];
	char Leaf[256];
};

bool Entry(int Op, const char* Name, struct stat& Out)
{
	return fstatat(Op, Name, &Out, AT_SYMLINK_NOFOLLOW) == 0;
}

// Leaf holds the inode Op's Name holds (a move that linked it there and stopped before removing the first name).
bool AtLeafAlready(int Folder, const char* Leaf, int Op, const char* Name)
{
	struct stat AtLeaf, InOp;
	return fstatat(Folder, Leaf, &AtLeaf, AT_SYMLINK_NOFOLLOW) == 0 && Entry(Op, Name, InOp) && AtLeaf.st_dev == InOp.st_dev && AtLeaf.st_ino == InOp.st_ino;
}

bool IsExpected(int Op, const FJournal& Journal)
{
	const int File = openat(Op, OldName, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	const FIdentity Now = File >= 0 ? IdentityOf(File, Journal.Expected.bHashed) : FIdentity();
	if (File >= 0) close(File);
	return Now.Same(Journal.Expected);
}

// One op folder a stopped writer left, put right by what it holds (see McpFileProtocol.h).
void RecoverOne(int Folder, const char* Name, FReport& Report)
{
	FOpFolder Left;
	Left.Folder = Folder;
	memcpy(Left.Name, Name, strlen(Name) + 1); // shorter than Names[0], as listed
	Left.Fd = openat(Folder, Name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	FJournal Journal;
	struct stat Stat;
	const bool bOld = Left.Fd >= 0 && Entry(Left.Fd, OldName, Stat), bNew = Left.Fd >= 0 && Entry(Left.Fd, NewName, Stat);
	if (Left.Fd < 0 || ((bOld || bNew) && !ReadJournal(Left.Fd, Journal)))
	{
		Report.Leave(Name); // not one this writer made, or its journal is unreadable: left as it is
		Left.Fd >= 0 ? (void)close(Left.Fd) : (void)0;
		Left.Fd = -1;
		return;
	}
	if (bOld)
	{
		const bool bPutInPlace = Journal.Kind == EKind::Write && (!bNew || AtLeafAlready(Folder, Journal.Leaf, Left.Fd, NewName));
		const bool bRemoving = Journal.Kind == EKind::Remove;
		if ((bPutInPlace || bRemoving) && (Journal.Want != EWant::Expected || IsExpected(Left.Fd, Journal)))
			unlinkat(Left.Fd, OldName, 0);
		else if (bPutInPlace)
			KeepBeside(Left.Fd, OldName, Folder, Journal.Leaf, Report);
		else
			PutBackOld(Folder, Left.Fd, Journal.Leaf, Report);
		Step("recovered old");
	}
	Left.Drop(Report) ? ++Report.Recovered : 0;
}

template <typename FVisit>
void EachOpFolder(int Folder, FVisit&& Visit)
{
	char (*Names)[32] = nullptr;
	int Count = 0, Room = 0;
	const int Listing = dup(Folder);
	DIR* const Dir = Listing >= 0 ? fdopendir(Listing) : nullptr;
	if (!Dir && Listing >= 0) close(Listing);
	if (Dir) rewinddir(Dir); // a duplicate shares its read position with Folder's other descriptors
	for (struct dirent* Item = Dir ? readdir(Dir) : nullptr; Item; Item = readdir(Dir))
	{
		if (strncmp(Item->d_name, OpPrefix, sizeof(OpPrefix) - 1) != 0 || strlen(Item->d_name) >= sizeof(Names[0])) continue;
		if (Count == Room)
		{
			void* const Grown = realloc(Names, sizeof(Names[0]) * size_t(Room + 32));
			if (!Grown) break; // the rest is put right on the next write here
			Names = static_cast<char (*)[32]>(Grown);
			Room += 32;
		}
		memcpy(Names[Count++], Item->d_name, strlen(Item->d_name) + 1);
	}
	if (Dir) closedir(Dir);
	for (int Index = 0; Index < Count; ++Index) Visit(Names[Index]);
	free(Names);
}
} // namespace

// old back at Leaf where none is (already there: only the op's name goes), else kept under a name of its own.
void PutBackOld(int Folder, int Op, const char* Leaf, FReport& Report)
{
	if (AtLeafAlready(Folder, Leaf, Op, OldName))
	{
		unlinkat(Op, OldName, 0);
		return;
	}
	const int Error = PlaceWhereNone(Op, OldName, Folder, Leaf);
	if (Error == EEXIST || Error == ENOTSUP) KeepBeside(Op, OldName, Folder, Leaf, Report);
	else if (Error != 0) Report.Leave(Leaf);
}

bool WriteJournal(int Op, const FJournal& Journal)
{
	FStored Stored = {};
	memcpy(Stored.Magic, Magic, sizeof(Magic));
	Stored.Kind = uint8_t(Journal.Kind), Stored.Want = uint8_t(Journal.Want);
	Stored.bValid = Journal.Expected.bValid, Stored.bHashed = Journal.Expected.bHashed;
	Stored.Dev = Journal.Expected.Dev, Stored.Ino = Journal.Expected.Ino, Stored.Size = Journal.Expected.Size;
	Stored.MtimeSec = Journal.Expected.MtimeSec, Stored.MtimeNsec = Journal.Expected.MtimeNsec;
	memcpy(Stored.Sha1, Journal.Expected.Sha1, sizeof(Stored.Sha1));
	Stored.LeafLength = uint32_t(strlen(Journal.Leaf));
	memcpy(Stored.Leaf, Journal.Leaf, Stored.LeafLength);
	const int File = openat(Op, JournalName, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	const bool bWritten = File >= 0 && WriteAll(File, reinterpret_cast<const uint8_t*>(&Stored), sizeof(Stored)) && fsync(File) == 0;
	if (File >= 0) close(File);
	return bWritten && fsync(Op) == 0;
}

bool ReadJournal(int Op, FJournal& Out)
{
	FStored Stored = {};
	const int File = openat(Op, JournalName, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	const bool bRead = File >= 0 && read(File, &Stored, sizeof(Stored)) == ssize_t(sizeof(Stored));
	if (File >= 0) close(File);
	if (!bRead || memcmp(Stored.Magic, Magic, sizeof(Magic)) != 0 || Stored.LeafLength == 0 || Stored.LeafLength >= sizeof(Stored.Leaf)) return false;
	Out.Kind = EKind(Stored.Kind), Out.Want = EWant(Stored.Want);
	Out.Expected.bValid = Stored.bValid, Out.Expected.bHashed = Stored.bHashed;
	Out.Expected.Dev = Stored.Dev, Out.Expected.Ino = Stored.Ino, Out.Expected.Size = Stored.Size;
	Out.Expected.MtimeSec = Stored.MtimeSec, Out.Expected.MtimeNsec = Stored.MtimeNsec;
	memcpy(Out.Expected.Sha1, Stored.Sha1, sizeof(Stored.Sha1));
	memcpy(Out.Leaf, Stored.Leaf, Stored.LeafLength);
	Out.Leaf[Stored.LeafLength] = '\0';
	return IsLeaf(Out.Leaf) && (Out.Kind == EKind::Write || Out.Kind == EKind::Remove);
}

bool FOpFolder::Make(int InFolder)
{
	Folder = InFolder;
	for (int Try = 0; Try < 8 && Fd < 0; ++Try)
	{
		snprintf(Name, sizeof(Name), "%s%016llx", OpPrefix, static_cast<unsigned long long>(Random64()));
		if (mkdirat(Folder, Name, 0700) != 0)
		{
			if (errno == EEXIST) continue;
			return false;
		}
		Fd = openat(Folder, Name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (Fd >= 0 && OwnOnly(Fd)) break;
		if (Fd >= 0) close(Fd);
		Fd = -1;
		unlinkat(Folder, Name, AT_REMOVEDIR); // made by this call, still empty
		return false;
	}
	return Fd >= 0;
}

bool FOpFolder::Drop(FReport& Report)
{
	struct stat Stat;
	if (Fd < 0) return true;
	if (Entry(Fd, OldName, Stat))
	{
		Report.Leave(Name); // the file that was at the name is still in it: kept, journal and all
		return false;
	}
	unlinkat(Fd, NewName, 0);
	unlinkat(Fd, JournalName, 0);
	close(Fd);
	Fd = -1;
	const bool bGone = unlinkat(Folder, Name, AT_REMOVEDIR) == 0 || errno == ENOENT;
	if (!bGone) Report.Leave(Name);
	fsync(Folder);
	return bGone;
}

FOpFolder::~FOpFolder()
{
	if (Fd >= 0) close(Fd);
}

void RecoverHeld(int Folder, FReport& Report)
{
	EachOpFolder(Folder, [&](const char* Name) { RecoverOne(Folder, Name, Report); });
}

void NameLeft(int Folder, FReport& Report)
{
	EachOpFolder(Folder, [&](const char* Name) { Report.Leave(Name); });
}
} // namespace Detail

FReport Recover(int Folder)
{
	FReport Report;
	Detail::FLock Lock(Folder);
	if (Lock.bHeld) Detail::RecoverHeld(Folder, Report);
	else Detail::NameLeft(Folder, Report);
	Report.Outcome = Lock.bBusy ? EOutcome::Busy : Lock.Error ? EOutcome::Failed : EOutcome::Written;
	Report.Error = Lock.Error;
	return Report;
}
} // namespace McpFileProtocol
#endif // !_WIN32
