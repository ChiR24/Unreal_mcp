#if !defined(_WIN32)
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocolPrivate.h"

#include <stdio.h>
#include <stdlib.h>
#if defined(__linux__)
#include <sys/xattr.h>
#elif defined(__APPLE__)
#include <sys/acl.h>
#endif

namespace McpFileProtocol
{
namespace Detail
{
namespace
{
constexpr size_t MaxList = 4096;

// The access list of File as stored (Linux: the xattr; Apple: its text), empty where it has none beyond the mode bits.
bool ReadList(int File, char* Out, size_t& Size)
{
	Size = 0;
#if defined(__linux__)
	const ssize_t Got = fgetxattr(File, "system.posix_acl_access", Out, MaxList);
	if (Got < 0) return errno == ENODATA || errno == ENOTSUP || errno == EOPNOTSUPP;
	Size = size_t(Got);
	return true;
#elif defined(__APPLE__)
	const acl_t Entries = acl_get_fd_np(File, ACL_TYPE_EXTENDED);
	if (!Entries) return errno == ENOENT || errno == ENOTSUP;
	char* const Text = acl_to_text(Entries, nullptr);
	acl_free(Entries);
	const bool bFits = Text && strlen(Text) < MaxList;
	Size = bFits ? strlen(Text) : 0;
	if (bFits) memcpy(Out, Text, Size);
	if (Text) acl_free(Text);
	return bFits;
#else
	return true;
#endif
}

bool SetList(int File, const char* List, size_t Size)
{
	if (Size == 0) return true;
#if defined(__linux__)
	return fsetxattr(File, "system.posix_acl_access", List, Size, 0) == 0;
#elif defined(__APPLE__)
	char Text[MaxList + 1];
	memcpy(Text, List, Size);
	Text[Size] = '\0';
	const acl_t Entries = acl_from_text(Text);
	const bool bSet = Entries && acl_set_fd_np(File, Entries, ACL_TYPE_EXTENDED) == 0;
	if (Entries) acl_free(Entries);
	return bSet;
#else
	return true;
#endif
}

// One state of a file's access: its list, then owner, group, mode and change time, then the list again, steady only
// where both lists agree (a mode change moves the list's mask, so a change of either between the reads shows).
struct FAccess
{
	struct stat Stat = {};
	char List[MaxList] = {};
	size_t Size = 0;
	bool bRead = false, bSteady = false;
	explicit FAccess(int File)
	{
		char First[MaxList];
		size_t FirstSize = 0;
		bRead = ReadList(File, First, FirstSize) && fstat(File, &Stat) == 0;
		if (bRead) Step("sampled");
		bRead = bRead && ReadList(File, List, Size);
		bSteady = bRead && Size == FirstSize && memcmp(List, First, Size) == 0;
	}
	bool Same(const FAccess& Other) const
	{
#if defined(__APPLE__)
		const bool bTime = Stat.st_ctimespec.tv_sec == Other.Stat.st_ctimespec.tv_sec && Stat.st_ctimespec.tv_nsec == Other.Stat.st_ctimespec.tv_nsec;
#else
		const bool bTime = Stat.st_ctim.tv_sec == Other.Stat.st_ctim.tv_sec && Stat.st_ctim.tv_nsec == Other.Stat.st_ctim.tv_nsec;
#endif
		return bSteady && Other.bSteady && bTime && Stat.st_uid == Other.Stat.st_uid && Stat.st_gid == Other.Stat.st_gid &&
			Stat.st_mode == Other.Stat.st_mode && Size == Other.Size && memcmp(List, Other.List, Size) == 0;
	}
};

mode_t ProcessUmask()
{
#if defined(__linux__)
	FILE* const Status = fopen("/proc/self/status", "re");
	char Line[128];
	unsigned Mask = 022;
	while (Status && fgets(Line, sizeof(Line), Status))
		if (sscanf(Line, "Umask: %o", &Mask) == 1) break;
	if (Status) fclose(Status);
	return mode_t(Mask);
#else
	static const mode_t Read = [] { const mode_t Mask = umask(022); umask(Mask); return Mask; }(); // once, at load
	return Read;
#endif
}
} // namespace

bool OwnOnly(int File)
{
#if defined(__linux__)
	const bool bAccess = fremovexattr(File, "system.posix_acl_access") == 0 || errno == ENODATA || errno == ENOTSUP || errno == EOPNOTSUPP;
	const bool bDefault = fremovexattr(File, "system.posix_acl_default") == 0 || errno == ENODATA || errno == ENOTSUP || errno == EOPNOTSUPP || errno == EACCES;
	return bAccess && bDefault;
#elif defined(__APPLE__)
	const acl_t None = acl_init(0);
	const bool bCleared = None && (acl_set_fd_np(File, None, ACL_TYPE_EXTENDED) == 0 || errno == ENOTSUP);
	if (None) acl_free(None);
	return bCleared;
#else
	return true;
#endif
}

const char* KeepAccess(int From, int To)
{
	const char* const Refused = "the new bytes could not be given the access of the file there";
	const FAccess Was(From);
	struct stat Now;
	if (Was.bRead && !Was.bSteady) return "the access of the file there changed as it was read";
	if (!Was.bRead || fstat(To, &Now) != 0) return Refused;
	if ((Was.Stat.st_uid != Now.st_uid || Was.Stat.st_gid != Now.st_gid) && fchown(To, Was.Stat.st_uid, Was.Stat.st_gid) != 0) return Refused;
	if (!SetList(To, Was.List, Was.Size)) return Refused; // the list before the mode: the mode alone would open the mask
	Step("listed");
	if (fchmod(To, Was.Stat.st_mode & 07777) != 0) return Refused;
	return FAccess(From).Same(Was) ? nullptr : "the access of the file there changed as it was given to the new bytes";
}

const char* CreateAccess(int Folder, int To, unsigned CreateMode)
{
	const char* const Refused = "the new file could not be given the access a file made there gets";
	mode_t Mode = mode_t(CreateMode & 0777);
#if defined(__linux__)
	// A folder with a default access list: the new file's list is that list, its owner, other and mask (or group, with
	// no mask) entries narrowed to the mode asked for, and the umask not applied (as the kernel does at a create).
	uint8_t List[MaxList];
	const ssize_t Size = fgetxattr(Folder, "system.posix_acl_default", List, sizeof(List));
	if (Size < 0 && errno != ENODATA && errno != ENOTSUP && errno != EOPNOTSUPP) return Refused;
	if (Size >= 4 && (Size - 4) % 8 == 0)
	{
		ssize_t GroupAt = -1, MaskAt = -1;
		bool bExtended = false;
		unsigned User = 0, Other = 0;
		auto Narrow = [&List](ssize_t At, unsigned Allowed) {
			uint16_t Perm;
			memcpy(&Perm, List + At + 2, 2);
			Perm = uint16_t(Perm & Allowed);
			memcpy(List + At + 2, &Perm, 2);
			return unsigned(Perm);
		};
		for (ssize_t At = 4; At < Size; At += 8)
		{
			uint16_t Tag;
			memcpy(&Tag, List + At, 2);
			if (Tag == 0x01) User = Narrow(At, (Mode >> 6) & 7);
			else if (Tag == 0x20) Other = Narrow(At, Mode & 7);
			else if (Tag == 0x04) GroupAt = At;
			else if (Tag == 0x10) MaskAt = At, bExtended = true;
			else bExtended = true;
		}
		const ssize_t ClassAt = MaskAt >= 0 ? MaskAt : GroupAt;
		if (ClassAt < 0) return Refused;
		Mode = mode_t(User << 6 | Narrow(ClassAt, (Mode >> 3) & 7) << 3 | Other);
		if (bExtended && fsetxattr(To, "system.posix_acl_access", List, size_t(Size), 0) != 0) return Refused;
		return fchmod(To, Mode) == 0 ? nullptr : Refused;
	}
#elif defined(__APPLE__)
	// Entries the folder hands to files made in it (file_inherit) given to the new file, marked as inherited.
	const acl_t FolderList = acl_get_fd_np(Folder, ACL_TYPE_EXTENDED);
	acl_t FileList = FolderList ? acl_init(4) : nullptr;
	acl_entry_t Entry = nullptr, Made = nullptr;
	for (int Which = ACL_FIRST_ENTRY; FileList && acl_get_entry(FolderList, Which, &Entry) == 0; Which = ACL_NEXT_ENTRY)
	{
		acl_flagset_t Flags = nullptr;
		if (acl_get_flagset_np(Entry, &Flags) != 0 || !acl_get_flag_np(Flags, ACL_ENTRY_FILE_INHERIT)) continue;
		if (acl_create_entry(&FileList, &Made) != 0 || acl_copy_entry(Made, Entry) != 0) return Refused;
		acl_flagset_t MadeFlags = nullptr;
		acl_get_flagset_np(Made, &MadeFlags);
		acl_clear_flags_np(MadeFlags);
		acl_add_flag_np(MadeFlags, ACL_ENTRY_INHERITED);
		acl_set_flagset_np(Made, MadeFlags);
	}
	const bool bSet = !FileList || acl_set_fd_np(To, FileList, ACL_TYPE_EXTENDED) == 0;
	if (FileList) acl_free(FileList);
	if (FolderList) acl_free(FolderList);
	if (!bSet) return Refused;
#endif
	return fchmod(To, Mode & ~ProcessUmask()) == 0 ? nullptr : Refused;
}
} // namespace Detail

bool IsOwnFolder(int Folder)
{
	struct stat At;
	if (fstat(Folder, &At) != 0 || At.st_uid != geteuid() || (At.st_mode & (S_IWGRP | S_IWOTH)) != 0) return false;
#if defined(__APPLE__)
	// An entry of its access list may let another user write whatever the mode says (on Linux the mode's group bits bound
	// the list), so a folder with any is not this user's alone: one MakeOwnFolder made has none.
	const acl_t Entries = acl_get_fd_np(Folder, ACL_TYPE_EXTENDED);
	if (!Entries) return errno == ENOENT || errno == ENOTSUP;
	acl_entry_t Entry = nullptr;
	const bool bNone = acl_get_entry(Entries, ACL_FIRST_ENTRY, &Entry) != 0;
	acl_free(Entries);
	return bNone;
#else
	return true;
#endif
}
} // namespace McpFileProtocol
#endif // !_WIN32
