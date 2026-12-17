// Copyright (c) 2025 EngineWire Contributors
//
// Which process wrote a restart record (McpChangeJournalRestartRecord.cpp), and whether it still runs. A record names its
// writer's pid, instance, program and start time. The system gives a gone process's pid to another process later, so a
// pid alone names no editor: a process at that pid is the writer only while it is still the program that wrote the record
// and, where the system tells when a process started, one started when the writer did. Where it does not (or the record
// is older than that field), the program alone decides, so no live editor's record is ever taken from it.

#include "Core/Journal/McpChangeJournalRestartRecord.h"

#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/CString.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_MAC
#include <libproc.h>
#include <sys/proc_info.h>
#elif PLATFORM_LINUX
#include <stdio.h>
#include <string.h>
#endif

namespace McpChangeJournal
{
namespace RestartParts
{
bool SameProgram(const FString& Running, const FString& Recorded)
{
    const FString Name = FPaths::GetBaseFilename(Running);
    return Name.IsEmpty() || Name.Equals(FPaths::GetBaseFilename(Recorded), ESearchCase::IgnoreCase);
}

FString OwnInstance()
{
    return FApp::GetInstanceId().ToString(EGuidFormats::Digits);
}

FString OwnProgram()
{
    return FPaths::GetBaseFilename(FPlatformProcess::ExecutablePath());
}

uint64 ProcessStart(uint32 Pid)
{
#if PLATFORM_WINDOWS
    uint64 Start = 0;
    if (const HANDLE Process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, Pid))
    {
        FILETIME Created, Exited, Kernel, User;
        if (::GetProcessTimes(Process, &Created, &Exited, &Kernel, &User))
        {
            Start = (static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime;
        }
        ::CloseHandle(Process);
    }
    return Start;
#elif PLATFORM_MAC
    struct proc_bsdinfo Info;
    return proc_pidinfo(static_cast<int>(Pid), PROC_PIDTBSDINFO, 0, &Info, sizeof(Info)) == static_cast<int>(sizeof(Info))
        ? static_cast<uint64>(Info.pbi_start_tvsec) * 1000000ull + Info.pbi_start_tvusec
        : 0;
#elif PLATFORM_LINUX
    // Field 22 of /proc/<pid>/stat, in clock ticks since boot; the fields before it follow the program's name, which is in
    // parentheses and may hold any character.
    FILE* Stat = fopen(TCHAR_TO_ANSI(*FString::Printf(TEXT("/proc/%u/stat"), Pid)), "r");
    char Line[1024] = {};
    const bool bRead = Stat && fgets(Line, sizeof(Line), Stat);
    if (Stat)
    {
        fclose(Stat);
    }
    const char* Field = bRead ? strrchr(Line, ')') : nullptr;
    for (int32 Index = 2; Field && Index < 22; ++Index)
    {
        Field = strchr(Field + 1, ' ');
    }
    return Field ? FCStringAnsi::Strtoui64(Field + 1, nullptr, 10) : 0;
#else
    return 0;
#endif
}

FString OwnStart()
{
    static const uint64 Start = ProcessStart(FPlatformProcess::GetCurrentProcessId());
    return Start != 0 ? LexToString(Start) : FString();
}

uint64 StartOf(const TSharedPtr<FJsonObject>& Record)
{
    FString Start;
    return Record.IsValid() && Record->TryGetStringField(TEXT("processStart"), Start) ? FCString::Strtoui64(*Start, nullptr, 10) : 0;
}

bool OwnerLives(uint32 Pid, const FString& Program, uint64 Start)
{
    if (Pid == 0 || Pid == FPlatformProcess::GetCurrentProcessId() || !FPlatformProcess::IsApplicationRunning(Pid) ||
        !SameProgram(FPlatformProcess::GetApplicationName(Pid), Program.IsEmpty() ? FPlatformProcess::ExecutablePath() : Program))
    {
        return false;
    }
    const uint64 Running = Start != 0 ? ProcessStart(Pid) : 0;
    return Running == 0 || Running == Start;
}
} // namespace RestartParts
} // namespace McpChangeJournal
