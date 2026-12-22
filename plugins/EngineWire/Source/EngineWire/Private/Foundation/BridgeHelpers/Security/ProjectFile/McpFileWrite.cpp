#if !defined(_WIN32)
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocolPrivate.h"

#include <stdio.h>

namespace McpFileProtocol
{
namespace Detail
{
namespace
{
FReport& Refuse(FReport& Report, EOutcome Outcome, const char* Why, int Error = 0)
{
	Report.Outcome = Outcome, Report.Why = Why, Report.Error = Error;
	return Report;
}

bool InGroup(gid_t Group)
{
	gid_t Groups[256];
	const int Count = getgroups(256, Groups);
	for (int Index = 0; Index < Count; ++Index)
		if (Groups[Index] == Group) return true;
	return getegid() == Group;
}

// Where a write that asks for nothing at the name is done over the file in place (as before this protocol): a file
// another user owns (its owner could not be kept on new bytes) or with more than one name (a new file would split them).
// Such a write is not all-or-nothing across a stop; it is still made only through a descriptor on a plain file.
bool InPlaceOnly(const struct stat& At)
{
	return S_ISREG(At.st_mode) && (At.st_nlink > 1 || (geteuid() != 0 && (At.st_uid != geteuid() || !InGroup(At.st_gid))));
}

FReport& WriteInPlace(int Folder, const char* Leaf, const uint8_t* Bytes, size_t Size, FReport& Report)
{
	const int File = openat(Folder, Leaf, O_WRONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	bool bPlain = false;
	IdentityOf(File, false, &bPlain);
	const bool bWritten = File >= 0 && bPlain && ftruncate(File, 0) == 0 && WriteAll(File, Bytes, Size) && fsync(File) == 0;
	Step("in place");
	if (bWritten) Report.Written = IdentityOf(File, false);
	if (bWritten && Hash) Hash(Bytes, Size, Report.Written.Sha1), Report.Written.bHashed = true;
	if (File >= 0) close(File);
	return bWritten ? Refuse(Report, EOutcome::Written, "") : !bPlain ? Refuse(Report, EOutcome::NotPlain, "the name holds no plain file")
		: Refuse(Report, EOutcome::Failed, "it could not be written", errno);
}
} // namespace
} // namespace Detail

FReport Write(int Folder, const char* Leaf, const uint8_t* Bytes, size_t Size, EWant Want, const FIdentity& Expected, unsigned CreateMode)
{
	using namespace Detail;
	FReport Report;
	if (!IsLeaf(Leaf)) return Refuse(Report, EOutcome::Failed, "it is not one name in its folder", EINVAL);
	FLock Lock(Folder);
	if (Lock.bBusy) return Refuse(Report, EOutcome::Busy, "another write in its folder held it past the wait");
	if (Lock.Error) return Refuse(Report, EOutcome::Failed, "its folder could not be locked against other writes", Lock.Error);
	Lock.bHeld ? RecoverHeld(Folder, Report) : NameLeft(Folder, Report);
	Step("recovered");
	struct stat At;
	if (Want == EWant::Any && fstatat(Folder, Leaf, &At, AT_SYMLINK_NOFOLLOW) == 0 && InPlaceOnly(At)) return WriteInPlace(Folder, Leaf, Bytes, Size, Report);
	FOpFolder Op;
	if (!Op.Make(Folder)) return Refuse(Report, EOutcome::Failed, "a folder for its new bytes could not be made beside it", errno);
	Step("mkop");
	FJournal Journal;
	Journal.Kind = EKind::Write, Journal.Want = Want, Journal.Expected = Expected;
	snprintf(Journal.Leaf, sizeof(Journal.Leaf), "%s", Leaf);
	const int New = WriteJournal(Op.Fd, Journal) ? openat(Op.Fd, NewName, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
	Step("journal");
	const bool bStaged = New >= 0 && OwnOnly(New) && WriteAll(New, Bytes, Size) && fsync(New) == 0;
	if (!bStaged)
	{
		const int Error = errno;
		if (New >= 0) close(New);
		Op.Drop(Report);
		return Refuse(Report, EOutcome::Failed, "its new bytes could not be written beside it", Error);
	}
	Step("stage");
	bool bHad = false, bRefused = false, bPlain = false;
	if (Want != EWant::Absent && renameat(Folder, Leaf, Op.Fd, OldName) == 0) bHad = true;
	else if (Want == EWant::Expected || (Want == EWant::Any && errno != ENOENT))
		bRefused = true, Refuse(Report, errno == ENOENT ? EOutcome::Gone : EOutcome::Failed,
			errno == ENOENT ? "the expected file is not there" : "the file there could not be moved aside to be checked", errno);
	Step("aside");
	const int Old = bHad ? openat(Op.Fd, OldName, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC) : -1;
	if (bHad)
	{
		const FIdentity Now = Old >= 0 ? IdentityOf(Old, Want == EWant::Expected && Expected.bHashed, &bPlain) : FIdentity();
		if (!bPlain) bRefused = true, Refuse(Report, EOutcome::NotPlain, "the name holds no plain file");
		else if (Want == EWant::Expected && !Now.Same(Expected)) bRefused = true, Refuse(Report, EOutcome::OtherFile, "the file there is not the one expected");
		Step("check");
		if (const char* Why = bRefused ? nullptr : KeepAccess(Old, New)) bRefused = true, Refuse(Report, EOutcome::Failed, Why);
	}
	else if (const char* Why = bRefused ? nullptr : CreateAccess(Folder, New, CreateMode))
		bRefused = true, Refuse(Report, EOutcome::Failed, Why);
	if (!bRefused) Step("access");
	struct stat Made, Now;
	if (!bRefused && fstat(New, &Made) != 0) bRefused = true, Refuse(Report, EOutcome::Failed, "its new file could not be read back", errno);
	const int Placed = bRefused ? -1 : PlaceWhereNone(Op.Fd, NewName, Folder, Leaf);
	if (Placed == 0)
	{
		Step("publish");
		fsync(Folder);
		Report.Written = IdentityOf(New, false);
		if (Hash) Hash(Bytes, Size, Report.Written.Sha1), Report.Written.bHashed = true;
		const bool bThere = fstatat(Folder, Leaf, &Now, AT_SYMLINK_NOFOLLOW) == 0 && Now.st_dev == Made.st_dev && Now.st_ino == Made.st_ino;
		Refuse(Report, bThere ? EOutcome::Written : EOutcome::Superseded, bThere ? "" : "another program put another file at the name since");
		Step("verify");
		// The file it replaced goes while it is still the one expected (any, where none was asked), else it is kept.
		if (bHad && (Want != EWant::Expected || IdentityOf(Old, Expected.bHashed).Same(Expected))) unlinkat(Op.Fd, OldName, 0);
		else if (bHad) KeepBeside(Op.Fd, OldName, Folder, Leaf, Report);
		Step("cleanup");
	}
	else if (Placed > 0)
		Refuse(Report, Placed == EEXIST ? EOutcome::Taken : Placed == ENOTSUP ? EOutcome::CannotPlace : EOutcome::Failed,
			Placed == EEXIST ? "a file was put at the name as the new one was to be" : Placed == ENOTSUP ? "this file system cannot put a file where none is without replacing one" : "the new file could not be put in place", Placed);
	if (Placed != 0 && bHad)
	{
		PutBackOld(Folder, Op.Fd, Leaf, Report);
		Step("put back");
	}
	close(New);
	if (Old >= 0) close(Old);
	Op.Drop(Report);
	Step("done");
	return Report;
}

FReport Remove(int Folder, const char* Leaf, const FIdentity& Made)
{
	using namespace Detail;
	FReport Report;
	if (!IsLeaf(Leaf)) return Refuse(Report, EOutcome::Failed, "it is not one name in its folder", EINVAL);
	FLock Lock(Folder);
	if (Lock.bBusy) return Refuse(Report, EOutcome::Busy, "another write in its folder held it past the wait");
	if (Lock.Error) return Refuse(Report, EOutcome::Failed, "its folder could not be locked against other writes", Lock.Error);
	Lock.bHeld ? RecoverHeld(Folder, Report) : NameLeft(Folder, Report);
	Step("recovered");
	FOpFolder Op;
	if (!Op.Make(Folder)) return Refuse(Report, EOutcome::Failed, "a folder to check it in could not be made beside it", errno);
	FJournal Journal;
	Journal.Kind = EKind::Remove, Journal.Want = EWant::Expected, Journal.Expected = Made;
	snprintf(Journal.Leaf, sizeof(Journal.Leaf), "%s", Leaf);
	const bool bJournal = WriteJournal(Op.Fd, Journal);
	Step("journal");
	const bool bAside = bJournal && renameat(Folder, Leaf, Op.Fd, OldName) == 0;
	const int Error = errno;
	Step("aside");
	if (!bAside)
	{
		Op.Drop(Report);
		return !bJournal ? Refuse(Report, EOutcome::Failed, "its journal could not be written", Error)
			: Error == ENOENT ? Refuse(Report, EOutcome::Gone, "") : Refuse(Report, EOutcome::Failed, "it could not be moved aside to be checked", Error);
	}
	const int Old = openat(Op.Fd, OldName, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	const bool bMade = Old >= 0 && IdentityOf(Old, Made.bHashed).Same(Made);
	if (Old >= 0) close(Old);
	Step("check");
	if (bMade && unlinkat(Op.Fd, OldName, 0) == 0) Refuse(Report, EOutcome::Written, "");
	else
	{
		Refuse(Report, bMade ? EOutcome::Failed : EOutcome::OtherFile, bMade ? "it could not be removed" : "the file there is not the one this call made", bMade ? errno : 0);
		PutBackOld(Folder, Op.Fd, Leaf, Report);
		Step("put back");
	}
	Op.Drop(Report);
	Step("done");
	return Report;
}

FIdentity IdentityOfFile(int File, bool bHash, bool* bPlain)
{
	return Detail::IdentityOf(File, bHash, bPlain);
}

FIdentity IdentityAt(int Folder, const char* Leaf, bool bHash)
{
	const int File = Detail::IsLeaf(Leaf) ? openat(Folder, Leaf, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC) : -1;
	const FIdentity Out = File >= 0 ? Detail::IdentityOf(File, bHash) : FIdentity();
	if (File >= 0) close(File);
	return Out;
}
} // namespace McpFileProtocol
#endif // !_WIN32
