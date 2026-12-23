#if !defined(_WIN32)
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocolPrivate.h"

#include <stdio.h>
#include <stdlib.h>

namespace McpFileProtocol
{
namespace Detail
{
namespace
{
const char* const NotExpected = "the file there is not the one expected";
const char* const NotMade = "the file there is not the one this call made";

FReport& Refuse(FReport& Report, EOutcome Outcome, const char* Why, int Error = 0)
{
	Report.Outcome = Outcome, Report.Why = Why, Report.Error = Error;
	return Report;
}

// Whether this user is in Group, however many it is in. True where that cannot be told: the staged write then refuses the
// file if its group cannot be kept.
bool InGroup(gid_t Group)
{
	if (getegid() == Group) return true;
	const int Count = getgroups(0, nullptr);
	if (Count == 0) return false;
	gid_t* const Groups = Count > 0 ? static_cast<gid_t*>(malloc(size_t(Count) * sizeof(gid_t))) : nullptr;
	const int Listed = Groups ? getgroups(Count, Groups) : -1;
	bool bIn = Listed < 0;
	for (int Index = 0; Index < Listed; ++Index) bIn = bIn || Groups[Index] == Group;
	free(Groups);
	return bIn;
}

// Where a write that asks for nothing at the name is done over the file in place (as before this protocol): a file
// another user owns (its owner could not be kept on new bytes) or with more than one name (a new file would split them).
// Such a write is not all-or-nothing across a stop; it is still made only through a descriptor on a plain file.
bool InPlaceOnly(const struct stat& At)
{
	return S_ISREG(At.st_mode) && (At.st_nlink > 1 || (geteuid() != 0 && (At.st_uid != geteuid() || !InGroup(At.st_gid))));
}

// The plain file at Leaf open for writing (Flags: O_WRONLY, or O_RDWR to compare it first), so a file this user may not
// write (read-only, such as one source control has not checked out) is refused as an ordinary write of it is. -1 with
// Report saying why otherwise.
int OpenToWrite(int Folder, const char* Leaf, int Flags, FReport& Report)
{
	const int File = openat(Folder, Leaf, Flags | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	const int Error = File < 0 ? errno : 0;
	struct stat At;
	const bool bPlain = (File >= 0 ? fstat(File, &At) : fstatat(Folder, Leaf, &At, AT_SYMLINK_NOFOLLOW)) == 0 && S_ISREG(At.st_mode);
	if (File >= 0 && bPlain) return File;
	if (File >= 0) close(File);
	if (Error == ENOENT) Refuse(Report, EOutcome::Gone, "the expected file is not there", Error);
	else Refuse(Report, bPlain ? EOutcome::Failed : EOutcome::NotPlain, bPlain ? "it could not be opened for writing" : "the name holds no plain file", bPlain ? Error : 0);
	return -1;
}

// Looked at before anything is moved: a file at Leaf this user may not write, no plain one, or plainly not the one
// expected (all but its bytes) never leaves its name. False with Report saying why. It may still change until it is
// moved aside, where it is looked at again, its bytes too.
bool MayTake(int Folder, const char* Leaf, const FIdentity* Expected, const char* Other, FReport& Report)
{
	const int File = OpenToWrite(Folder, Leaf, Expected ? O_RDWR : O_WRONLY, Report);
	if (File < 0) return !Expected && Report.Outcome == EOutcome::Gone; // nothing there: made
	const bool bSame = !Expected || IdentityOf(File, false).Same(*Expected);
	close(File);
	if (!bSame) Refuse(Report, EOutcome::OtherFile, Other);
	return bSame;
}

// Whether a call may make its op folder: Leaf is one to take (Expected: only that one), and the caller has named the
// folder for recovery.
bool MayBegin(int Folder, const char* Leaf, bool bTake, const FIdentity* Expected, const char* Other, const FCaller& Caller, FReport& Report)
{
	if (bTake && !MayTake(Folder, Leaf, Expected, Other, Report)) return false;
	errno = 0;
	const char* const Why = Caller.UnderWay ? Caller.UnderWay(Caller.Context) : nullptr;
	if (Why) Refuse(Report, EOutcome::Failed, Why, errno);
	return Why == nullptr;
}

FReport& WriteInPlace(int Folder, const char* Leaf, const uint8_t* Bytes, size_t Size, FReport& Report)
{
	const int File = OpenToWrite(Folder, Leaf, O_WRONLY, Report);
	if (File < 0) return Report;
	const bool bWritten = ftruncate(File, 0) == 0 && WriteAll(File, Bytes, Size) && fsync(File) == 0;
	const int Error = bWritten ? 0 : errno;
	Report.bChanged = true;
	Step("in place");
	if (bWritten) Report.Written = IdentityOf(File, false);
	if (bWritten && Hash) Hash(Bytes, Size, Report.Written.Sha1), Report.Written.bHashed = true;
	close(File);
	return bWritten ? Refuse(Report, EOutcome::Written, "") : Refuse(Report, EOutcome::Failed, "it could not be written", Error);
}
} // namespace
} // namespace Detail

FReport Write(int Folder, const char* Leaf, const uint8_t* Bytes, size_t Size, EWant Want, const FIdentity& Expected, unsigned CreateMode, const FCaller& Caller)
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
	if (!MayBegin(Folder, Leaf, Want != EWant::Absent, Want == EWant::Expected ? &Expected : nullptr, NotExpected, Caller, Report)) return Report;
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
	// Its identity is final now: giving it its access and moving it set only its change time.
	FIdentity Put = IdentityOf(New, false);
	if (Hash) Hash(Bytes, Size, Put.Sha1), Put.bHashed = true;
	if (Caller.Staged && !Caller.Staged(Caller.Context, Put))
	{
		close(New);
		Op.Drop(Report);
		return Refuse(Report, EOutcome::Failed, "its caller could not record the file it was to be");
	}
	bool bHad = false, bRefused = false;
	if (Want != EWant::Absent && renameat(Folder, Leaf, Op.Fd, OldName) == 0) bHad = true;
	else if (Want == EWant::Expected || (Want == EWant::Any && errno != ENOENT))
		bRefused = true, Refuse(Report, errno == ENOENT ? EOutcome::Gone : EOutcome::Failed,
			errno == ENOENT ? "the expected file is not there" : "the file there could not be moved aside to be checked", errno);
	Step("aside");
	const int Old = bHad ? OpenToWrite(Op.Fd, OldName, Want == EWant::Expected ? O_RDWR : O_WRONLY, Report) : -1;
	if (bHad)
	{
		bRefused = Old < 0; // Report says why
		if (!bRefused && Want == EWant::Expected && !IdentityOf(Old, Expected.bHashed).Same(Expected))
			bRefused = true, Refuse(Report, EOutcome::OtherFile, NotExpected);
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
		Report.Written = Put, Report.bChanged = true;
		const bool bThere = fstatat(Folder, Leaf, &Now, AT_SYMLINK_NOFOLLOW) == 0 && Now.st_dev == Made.st_dev && Now.st_ino == Made.st_ino;
		Refuse(Report, bThere ? EOutcome::Written : EOutcome::Superseded, bThere ? "" : "it was put at the name, and another program has replaced or removed it since");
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
		Report.bChanged = !PutBackOld(Folder, Op.Fd, Leaf, Report);
		Step("put back");
	}
	close(New);
	if (Old >= 0) close(Old);
	Op.Drop(Report);
	Step("done");
	return Report;
}

FReport Remove(int Folder, const char* Leaf, const FIdentity& Made, const FCaller& Caller)
{
	using namespace Detail;
	FReport Report;
	if (!IsLeaf(Leaf)) return Refuse(Report, EOutcome::Failed, "it is not one name in its folder", EINVAL);
	FLock Lock(Folder);
	if (Lock.bBusy) return Refuse(Report, EOutcome::Busy, "another write in its folder held it past the wait");
	if (Lock.Error) return Refuse(Report, EOutcome::Failed, "its folder could not be locked against other writes", Lock.Error);
	Lock.bHeld ? RecoverHeld(Folder, Report) : NameLeft(Folder, Report);
	Step("recovered");
	if (!MayBegin(Folder, Leaf, true, &Made, NotMade, Caller, Report)) return Report;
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
	const int Old = OpenToWrite(Op.Fd, OldName, O_RDWR, Report);
	const bool bOpened = Old >= 0, bMade = bOpened && IdentityOf(Old, Made.bHashed).Same(Made);
	if (bOpened) close(Old);
	Step("check");
	if (bMade && unlinkat(Op.Fd, OldName, 0) == 0) Refuse(Report, EOutcome::Written, "");
	else
	{
		if (bMade) Refuse(Report, EOutcome::Failed, "it could not be removed", errno);
		else if (bOpened) Refuse(Report, EOutcome::OtherFile, NotMade);
		Report.bChanged = !PutBackOld(Folder, Op.Fd, Leaf, Report);
		Step("put back");
	}
	Op.Drop(Report);
	Step("done");
	return Report;
}

bool MayChange(int Folder, const char* Leaf, const FIdentity& Expected, FReport& Report)
{
	using namespace Detail;
	const bool bLeaf = IsLeaf(Leaf);
	if (!bLeaf) Refuse(Report, EOutcome::Failed, "it is not one name in its folder", EINVAL);
	if (!bLeaf || !MayTake(Folder, Leaf, &Expected, NotExpected, Report)) return false;
	const bool bTakes = faccessat(Folder, ".", W_OK | X_OK, 0) == 0;
	if (!bTakes) Refuse(Report, EOutcome::Failed, "a folder for its new bytes could not be made beside it", errno);
	return bTakes;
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
