#pragma once

// Pieces of the project-file protocol shared by its write, remove and recovery (McpFileProtocol.h).

#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocol.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace McpFileProtocol
{
namespace Detail
{
inline constexpr const char OpPrefix[] = ".mcp-op-";
inline constexpr const char NewName[] = "new";
inline constexpr const char OldName[] = "old";
inline constexpr const char JournalName[] = "journal";

inline void Step(const char* Name)
{
	if (OnStep) OnStep(Name);
}

bool WriteAll(int File, const uint8_t* Bytes, size_t Size);
// The plain file open as File: its identity read steady (stat, bytes, stat again agree), hashed when bHash. bPlain
// false when it is not a plain file; an identity that changed as it was read is invalid.
FIdentity IdentityOf(int File, bool bHash, bool* bPlain = nullptr);
// From (in FromDir) moved to To (in ToDir) only where nothing is at To: 0, EEXIST when a file is there, ENOTSUP when
// this file system cannot move without replacing (nothing moved), else the error. 0 is that the file is at To: where it
// got there by a second name, the first may be left (in an op folder, which then stays until recovery removes it).
int PlaceWhereNone(int FromDir, const char* From, int ToDir, const char* To);
// From (in FromDir) moved beside Leaf under a name of its own, .<leaf>.mcp-kept-<n>, named in the report: true, or false
// with it left where it was (named too).
bool KeepBeside(int FromDir, const char* From, int Folder, const char* Leaf, FReport& Report);
uint64_t Random64();
// Whether Leaf is one name in the folder (not empty, ".", "..", a path, or an op folder's name).
bool IsLeaf(const char* Leaf);

// Access (McpFileAccess.cpp): the new file closed to all but this user; then the access of the file it replaces, read
// as one state of it; or the access an ordinary create in the folder gives. nullptr, or why not.
bool OwnOnly(int File);
const char* KeepAccess(int From, int To);
const char* CreateAccess(int Folder, int To, unsigned CreateMode);

enum class EKind : uint8_t { Write = 1, Remove = 2 };
struct FJournal
{
	EKind Kind = EKind::Write;
	EWant Want = EWant::Any;
	FIdentity Expected;
	char Leaf[256] = {};
};
// The journal written in the op folder and flushed with it; read back by recovery.
bool WriteJournal(int Op, const FJournal& Journal);
bool ReadJournal(int Op, FJournal& Out);

// An op folder made in Folder, only this user entering it: .mcp-op-<random 64-bit>.
struct FOpFolder
{
	int Folder = -1, Fd = -1;
	char Name[32] = {};
	bool Make(int InFolder);
	// Its journal, new and folder removed (old is the caller's): false when any of it stays (named).
	bool Drop(FReport& Report);
	~FOpFolder();
};

// The folder locked against other writes (flock, waiting up to LockWaitMs). bHeld false with no error where the file
// system has no such lock; bBusy when the wait ran out; Error for any other failure.
struct FLock
{
	int Folder = -1, Error = 0;
	bool bHeld = false, bBusy = false;
	explicit FLock(int InFolder);
	~FLock();
};

// The op folder's old back at Leaf where none is (already there: only the op's name for it goes), else kept beside it.
// True when it is at Leaf.
bool PutBackOld(int Folder, int Op, const char* Leaf, FReport& Report);
// Recovery with the lock held: every op folder found was left by a writer that stopped.
void RecoverHeld(int Folder, FReport& Report);
// No lock to be had: op folders found are named, never acted on (one may be a live write's).
void NameLeft(int Folder, FReport& Report);
} // namespace Detail
} // namespace McpFileProtocol
