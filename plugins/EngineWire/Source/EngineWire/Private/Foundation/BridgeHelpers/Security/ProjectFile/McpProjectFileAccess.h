#pragma once

// Who may read and write a file a replace takes the place of (POSIX): the new bytes closed to all but this user before
// a byte is in them, then given the owner, group, access list and mode bits of the file there, read as one state of it.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileOpen.h"

#if !PLATFORM_WINDOWS
#if PLATFORM_LINUX
#include <sys/xattr.h>
#elif PLATFORM_APPLE
#include <sys/acl.h>
#endif

namespace McpProjectFileOpen
{
// The new file open, before any byte is in it, closed to all but this user: an access list it took from its folder's
// default one goes (on Linux the mode set later would open its entries, on Apple they apply at once). False when it
// cannot be.
inline bool OwnOnly(int File)
{
#if PLATFORM_LINUX
	return fremovexattr(File, "system.posix_acl_access") == 0 || errno == ENODATA || errno == ENOTSUP;
#elif PLATFORM_APPLE
	const acl_t None = acl_init(0);
	const bool bCleared = None && (acl_set_fd_np(File, None, ACL_TYPE_EXTENDED) == 0 || errno == ENOTSUP);
	if (None) acl_free(None);
	return bCleared;
#else
	return true;
#endif
}

// The access list of the file open as File where the file system keeps one (Linux: the list as stored; Apple: as text),
// empty when it has none beyond the mode bits. False when it could not be read.
inline bool ReadAccessList(int File, TArray<uint8>& OutList)
{
	OutList.Reset();
#if PLATFORM_LINUX
	const ssize_t Size = fgetxattr(File, "system.posix_acl_access", nullptr, 0);
	if (Size < 0) return errno == ENODATA || errno == ENOTSUP; // none beyond the mode bits
	OutList.SetNumUninitialized(int32(Size));
	const ssize_t Got = Size == 0 ? 0 : fgetxattr(File, "system.posix_acl_access", OutList.GetData(), OutList.Num());
	OutList.SetNum(int32(FMath::Max<ssize_t>(Got, 0)));
	return Got >= 0;
#elif PLATFORM_APPLE
	const acl_t Entries = acl_get_fd_np(File, ACL_TYPE_EXTENDED);
	if (!Entries) return errno == ENOENT || errno == ENOTSUP; // none beyond the mode bits
	char* const Text = acl_to_text(Entries, nullptr);
	acl_free(Entries);
	if (Text) OutList.Append(reinterpret_cast<const uint8*>(Text), int32(FCStringAnsi::Strlen(Text)));
	if (Text) acl_free(Text);
	return Text != nullptr;
#else
	return true;
#endif
}

// The access of the file open as File as one state of it: its owner, group, mode bits and change time, read between
// two reads of its access list (Step "sampled" before the second, with the new file's name Made), and bSteady only
// where both reads agree, so the mode and the list were the file's at the same moment (a change of either moves the
// list: on Linux a mode change sets its mask). bRead false when any of it could not be read.
struct FAccessRead
{
	struct stat Stat = {};
	TArray<uint8> List;
	bool bRead = false, bSteady = false;
	explicit FAccessRead(int File, const FString& Made = FString())
	{
		TArray<uint8> First;
		bRead = ReadAccessList(File, First) && fstat(File, &Stat) == 0;
		if (bRead) Step(TEXT("sampled"), Made);
		bRead = bRead && ReadAccessList(File, List);
		bSteady = bRead && List == First;
	}
	// Whether Other read the same access, its change time too (a change made and undone between the reads moves it).
	bool Same(const FAccessRead& Other) const
	{
#if PLATFORM_APPLE
		const bool bSameTime = Stat.st_ctimespec.tv_sec == Other.Stat.st_ctimespec.tv_sec && Stat.st_ctimespec.tv_nsec == Other.Stat.st_ctimespec.tv_nsec;
#else
		const bool bSameTime = Stat.st_ctim.tv_sec == Other.Stat.st_ctim.tv_sec && Stat.st_ctim.tv_nsec == Other.Stat.st_ctim.tv_nsec;
#endif
		return bSteady && Other.bSteady && bSameTime && Stat.st_uid == Other.Stat.st_uid && Stat.st_gid == Other.Stat.st_gid && Stat.st_mode == Other.Stat.st_mode && List == Other.List;
	}
};

// Who may read and write the file held as From (its owner and group, its access list where the file system keeps one,
// then its mode bits) given to the new file To (named Made) before To takes its place: nullptr, or why it could not be
// all of it. Only access read as one state of From is given (FAccessRead): one that changed as it was read is refused
// before To gets any of it, To still closed to other users. The list goes on before the mode, so To never lets anyone
// in that From does not: the mode alone would open the group's class to the list's mask, wider than a group entry the
// list keeps tighter. From's access is read again once it is copied: one that changed meanwhile (its mode, list, owner
// or change time) leaves To with an earlier state of it, so the replace is refused.
inline const TCHAR* KeepAccess(int From, int To, const FString& Made)
{
	const TCHAR* const Refused = TEXT("the new bytes could not be given the access the file there has, so it is left as it is");
	const FAccessRead Was(From, Made);
	struct stat Now;
	if (Was.bRead && !Was.bSteady) return TEXT("the access of the file there changed as it was read, so none of it was given to the new bytes, and it is left as it is");
	if (!Was.bRead || fstat(To, &Now) != 0) return Refused;
	if ((Was.Stat.st_uid != Now.st_uid || Was.Stat.st_gid != Now.st_gid) && fchown(To, Was.Stat.st_uid, Was.Stat.st_gid) != 0) return Refused;
#if PLATFORM_LINUX
	if (Was.List.Num() > 0 && fsetxattr(To, "system.posix_acl_access", Was.List.GetData(), size_t(Was.List.Num()), 0) != 0) return Refused;
#elif PLATFORM_APPLE
	TArray<ANSICHAR> Text(reinterpret_cast<const ANSICHAR*>(Was.List.GetData()), Was.List.Num()); // the list read, not read again
	Text.Add('\0');
	const acl_t Entries = Was.List.Num() > 0 ? acl_from_text(Text.GetData()) : nullptr;
	if (Was.List.Num() > 0 && !Entries) return Refused;
	const bool bSet = !Entries || acl_set_fd_np(To, Entries, ACL_TYPE_EXTENDED) == 0;
	if (Entries) acl_free(Entries);
	if (!bSet) return Refused;
#endif
	Step(TEXT("access"), Made);
	if (fchmod(To, Was.Stat.st_mode & 07777) != 0) return Refused;
	return FAccessRead(From).Same(Was) ? nullptr : TEXT("the access of the file there changed as it was given to the new bytes, so it is left as it is");
}
} // namespace McpProjectFileOpen
#endif
