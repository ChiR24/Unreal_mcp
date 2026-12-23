#if !defined(_WIN32)
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocolPrivate.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <time.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif

namespace McpFileProtocol
{
#if defined(__linux__)
// renameat2's number, for a toolchain whose headers name none (its libc has no wrapper either).
#if defined(SYS_renameat2)
static constexpr long RenameAt2 = SYS_renameat2;
#elif defined(__x86_64__)
static constexpr long RenameAt2 = 316;
#elif defined(__aarch64__)
static constexpr long RenameAt2 = 276;
#endif
#endif

FHashFn Hash = nullptr;
thread_local FStepFn OnStep = nullptr;
thread_local int LockWaitMs = 10000;

static void CopyName(char (*Names)[FReport::NameBytes], int& Count, const char* Name)
{
	if (Count < FReport::MaxNames) snprintf(Names[Count], FReport::NameBytes, "%s", Name);
	++Count;
}
void FReport::Keep(const char* Name) { CopyName(Kept, NumKept, Name); }
void FReport::Leave(const char* Name) { CopyName(Left, NumLeft, Name); }

namespace Detail
{
bool WriteAll(int File, const uint8_t* Bytes, size_t Size)
{
	for (size_t Done = 0; Done < Size;)
	{
		const ssize_t Put = write(File, Bytes + Done, Size - Done);
		if (Put < 0 && errno == EINTR) continue;
		if (Put <= 0) return false;
		Done += size_t(Put);
	}
	return true;
}

static FIdentity FromStat(const struct stat& Stat)
{
	FIdentity Out;
	Out.bValid = true;
	Out.Dev = uint64_t(Stat.st_dev);
	Out.Ino = uint64_t(Stat.st_ino);
	Out.Size = int64_t(Stat.st_size);
#if defined(__APPLE__)
	Out.MtimeSec = Stat.st_mtimespec.tv_sec, Out.MtimeNsec = Stat.st_mtimespec.tv_nsec;
#else
	Out.MtimeSec = Stat.st_mtim.tv_sec, Out.MtimeNsec = Stat.st_mtim.tv_nsec;
#endif
	return Out;
}

static bool SameStat(const struct stat& A, const struct stat& B)
{
#if defined(__APPLE__)
	const bool bTimes = A.st_ctimespec.tv_sec == B.st_ctimespec.tv_sec && A.st_ctimespec.tv_nsec == B.st_ctimespec.tv_nsec;
#else
	const bool bTimes = A.st_ctim.tv_sec == B.st_ctim.tv_sec && A.st_ctim.tv_nsec == B.st_ctim.tv_nsec;
#endif
	return bTimes && FromStat(A).Same(FromStat(B));
}

FIdentity IdentityOf(int File, bool bHash, bool* bPlain)
{
	struct stat Before, After;
	if (bPlain) *bPlain = false;
	if (fstat(File, &Before) != 0 || !S_ISREG(Before.st_mode)) return FIdentity();
	if (bPlain) *bPlain = true;
	FIdentity Out = FromStat(Before);
	if (!bHash) return Out;
	uint8_t* const Bytes = static_cast<uint8_t*>(malloc(Before.st_size > 0 ? size_t(Before.st_size) : 1));
	size_t Done = 0;
	while (Bytes && Done < size_t(Before.st_size))
	{
		const ssize_t Got = pread(File, Bytes + Done, size_t(Before.st_size) - Done, off_t(Done));
		if (Got < 0 && errno == EINTR) continue;
		if (Got <= 0) break;
		Done += size_t(Got);
	}
	const bool bSteady = Bytes && Done == size_t(Before.st_size) && Hash && fstat(File, &After) == 0 && SameStat(Before, After);
	if (bSteady) Hash(Bytes, Done, Out.Sha1);
	free(Bytes);
	Out.bHashed = bSteady;
	Out.bValid = bSteady;
	return Out;
}

int PlaceWhereNone(int FromDir, const char* From, int ToDir, const char* To)
{
#if defined(__linux__)
	if (syscall(RenameAt2, FromDir, From, ToDir, To, 1u /* RENAME_NOREPLACE */) == 0) return 0;
	if (errno != EINVAL && errno != ENOSYS && errno != EOPNOTSUPP) return errno;
#elif defined(__APPLE__)
	if (renameatx_np(FromDir, From, ToDir, To, RENAME_EXCL) == 0) return 0;
	if (errno != ENOTSUP && errno != EINVAL) return errno;
#endif
	// No such move here: a second name made only where none is, then the first removed. Stopped between, or the first not
	// removed, the file is at both names, which recovery tells by the inode at To; when another program has removed it there
	// by then, it reads as never put in place, and the old file goes back.
	if (linkat(FromDir, From, ToDir, To, 0) != 0) return errno == EPERM || errno == EOPNOTSUPP || errno == ENOSYS ? ENOTSUP : errno;
	Step("linked");
	unlinkat(FromDir, From, 0);
	return 0;
}

uint64_t Random64()
{
	uint64_t Out = 0;
	const int Source = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	const bool bRead = Source >= 0 && read(Source, &Out, sizeof(Out)) == ssize_t(sizeof(Out));
	if (Source >= 0) close(Source);
	if (!bRead)
	{
		struct timespec Now;
		clock_gettime(CLOCK_REALTIME, &Now);
		Out = (uint64_t(Now.tv_sec) << 32) ^ uint64_t(Now.tv_nsec) ^ (uint64_t(getpid()) << 48);
	}
	return Out;
}

bool KeepBeside(int FromDir, const char* From, int Folder, const char* Leaf, FReport& Report)
{
	char Name[FReport::NameBytes];
	for (int Try = 0; Try < 8; ++Try)
	{
		snprintf(Name, sizeof(Name), ".%.200s.mcp-kept-%016llx", Leaf, static_cast<unsigned long long>(Random64()));
		const int Error = PlaceWhereNone(FromDir, From, Folder, Name);
		if (Error == 0)
		{
			Report.Keep(Name);
			return true;
		}
		if (Error != EEXIST) break;
	}
	Report.Leave(From);
	return false;
}

bool IsLeaf(const char* Leaf)
{
	const size_t Length = Leaf ? strlen(Leaf) : 0;
	return Length > 0 && Length < 256 && strcmp(Leaf, ".") != 0 && strcmp(Leaf, "..") != 0 && !strchr(Leaf, '/') &&
		strncmp(Leaf, OpPrefix, sizeof(OpPrefix) - 1) != 0;
}

FLock::FLock(int InFolder) : Folder(InFolder)
{
	for (int Waited = 0;; Waited += 10)
	{
		if (flock(Folder, LOCK_EX | LOCK_NB) == 0)
		{
			bHeld = true;
			return;
		}
		if (errno == EINTR) continue;
		if (errno == ENOLCK || errno == EOPNOTSUPP || errno == ENOTSUP || errno == EINVAL) return; // no such lock here
		if (errno != EWOULDBLOCK || Waited >= LockWaitMs)
		{
			bBusy = errno == EWOULDBLOCK;
			Error = errno;
			return;
		}
		usleep(10000);
	}
}
FLock::~FLock()
{
	if (bHeld) flock(Folder, LOCK_UN);
}
} // namespace Detail

const char* OutcomeName(EOutcome Outcome)
{
	static const char* const Names[] = {"written", "superseded", "gone", "taken", "other file", "not plain", "busy", "cannot place", "failed"};
	return Names[int(Outcome)];
}
} // namespace McpFileProtocol
#endif // !_WIN32
