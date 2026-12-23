#pragma once

// The protocol of the project-file writer (McpProjectFileWrite.h) on POSIX: a file at the name that this user may not
// write, or that is plainly not the one expected, is refused where it is. Then the new bytes go to a folder of their own
// (.mcp-op-<n>, only this user enters it, with a journal naming the name and the file expected there), the file at the
// name is moved in beside them and compared there, the new file gets its access, and is then put at the name where none
// is. The folder is locked (flock) for the whole of it, so an op folder found while it is held was left by a writer that
// stopped, and is put right by what it holds:
//   new and old : never put in place  -> old goes back where none is, else kept under a name the report gives
//   old, no new : put in place        -> old goes when it is still the expected file and this user may write it, else kept
//   no old      : nothing at the name was touched -> what is left goes
// Engine-free (system calls only) so a harness can stop it at every step and check what each stop leaves.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace McpFileProtocol
{
// Which file this is: device, inode, size, write time, and the SHA-1 of its bytes where read. The change time is not
// compared: moving a file sets it.
struct FIdentity
{
	bool bValid = false, bHashed = false;
	uint64_t Dev = 0, Ino = 0;
	int64_t Size = 0, MtimeSec = 0, MtimeNsec = 0;
	uint8_t Sha1[20] = {};
	// Inline: the stamp is compared on every platform and in the modules that call the writer.
	bool Same(const FIdentity& Other) const
	{
		return bValid && Other.bValid && Dev == Other.Dev && Ino == Other.Ino && Size == Other.Size && MtimeSec == Other.MtimeSec &&
			MtimeNsec == Other.MtimeNsec && (!bHashed || !Other.bHashed || memcmp(Sha1, Other.Sha1, sizeof(Sha1)) == 0);
	}
};

// What the name must hold for the write to go on: anything (or nothing), nothing, or the Expected file.
enum class EWant : uint8_t { Any, Absent, Expected };

enum class EOutcome : uint8_t
{
	Written,     // the new file is at the name
	Superseded,  // it was put there, and another program has replaced or removed it since
	Gone,        // the expected file is not there (for a remove: nothing to remove)
	Taken,       // a file is at the name where none was wanted, or one was put there as ours was to be
	OtherFile,   // the file there is not the expected one: put back, nothing written
	NotPlain,    // the name holds no plain file (a link, a folder, a pipe): put back, nothing written
	Busy,        // another write held the folder past the wait
	CannotPlace, // this file system cannot put a file where none is without replacing one
	Failed       // a call failed: Why and Error say which; anything moved was put back or is named
};

struct FReport
{
	static constexpr int MaxNames = 8, NameBytes = 288;
	EOutcome Outcome = EOutcome::Failed;
	const char* Why = "";
	int Error = 0;
	FIdentity Written;
	bool bChanged = false;                 // the file that was at the name is not there as it was any more
	bool bUnlisted = false;                // the folder could not be listed whole: op folders may be left in it unnamed
	int Recovered = 0;                     // op folders a stopped writer left, put right
	int NumKept = 0, NumLeft = 0;          // every one counted; the first MaxNames of each named below
	char Kept[MaxNames][NameBytes] = {};   // files kept under a name of their own, beside the name
	char Left[MaxNames][NameBytes] = {};   // what could not be put right, left as it is
	void Keep(const char* Name);
	void Leave(const char* Name);
};

using FHashFn = void (*)(const uint8_t* Data, size_t Size, uint8_t Out[20]);
using FStepFn = void (*)(const char* Step);
// What a call asks its caller on the way, each where given.
struct FCaller
{
	// An op folder is about to be made here: null once the caller has named the folder for recovery, or why it could not
	// (the call is then refused with it). Not asked by a write in place, which leaves nothing to recover.
	const char* (*UnderWay)(void* Context) = nullptr;
	// Which file (New) is about to be put at the name, before anything there changes: false refuses the write.
	bool (*Staged)(void* Context, const FIdentity& New) = nullptr;
	void* Context = nullptr;
};

// SHA-1, set by whoever links this in (the editor: FSHA1).
extern FHashFn Hash;
// Called after each step (tests stop the writer there or act as another program); null otherwise.
extern thread_local FStepFn OnStep;
// How long a write waits for another one in the same folder, in milliseconds (per thread: a test may shorten its own).
extern thread_local int LockWaitMs;

// Writes Bytes at Leaf in the folder open as Folder (O_DIRECTORY | O_NOFOLLOW), as Want says. CreateMode: the mode an
// ordinary create there asks for (the folder's default access list or the umask then apply, as for an ordinary create).
FReport Write(int Folder, const char* Leaf, const uint8_t* Bytes, size_t Size, EWant Want, const FIdentity& Expected, unsigned CreateMode, const FCaller& Caller = FCaller());
// Removes Leaf only while it is Made.
FReport Remove(int Folder, const char* Leaf, const FIdentity& Made, const FCaller& Caller = FCaller());
// Whether a write over Leaf, or a removal of it, would be begun now: it is Expected, this user may write it, and the folder
// takes an op folder. Nothing is changed. False with Report saying why.
bool MayChange(int Folder, const char* Leaf, const FIdentity& Expected, FReport& Report);
// Puts right what writers that stopped left in the folder (the editor's start). Written only when all of it was looked at.
FReport Recover(int Folder);
// A new folder at Name in Folder that only this user may enter (0700, no access list), open: -1 with errno otherwise.
int MakeOwnFolder(int Folder, const char* Name);
// Whether the folder open as Folder is this user's and only this user may write in it.
bool IsOwnFolder(int Folder);
// The identity of the plain file at Leaf (bHash: with its bytes' SHA-1, read steady); invalid when none.
FIdentity IdentityAt(int Folder, const char* Leaf, bool bHash);
// The same of the file open as File; bPlain false when it is not a plain file.
FIdentity IdentityOfFile(int File, bool bHash, bool* bPlain = nullptr);
const char* OutcomeName(EOutcome Outcome);
} // namespace McpFileProtocol
