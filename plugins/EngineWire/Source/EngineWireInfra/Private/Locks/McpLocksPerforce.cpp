// Copyright (c) 2025 EngineWire Contributors
//
// Perforce file types: whether a checkout is exclusive. Perforce lets several users open the same file unless its type
// carries +l (binary+l), and binary assets cannot be merged, so a .uasset without +l can be edited twice at once. A file
// on the server has its head type (p4 fstat); a file not there yet gets the type the typemap gives its depot path (p4
// where, p4 typemap: the last line matching it wins, a '-' line excluding it), else the server's guess (binary, shared).

#include "Locks/McpLocks.h"

#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SourceControlHelpers.h"

namespace McpLocks
{
namespace
{
FString LkFindP4()
{
	TArray<FString> Dirs;
	FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")).ParseIntoArray(Dirs, FPlatformMisc::GetPathVarDelimiter());
	for (const FString& Dir : Dirs)
	{
		for (const TCHAR* Name : {TEXT("p4"), TEXT("p4.exe")})
		{
			const FString Candidate = FPaths::Combine(Dir, Name);
			if (FPaths::FileExists(Candidate))
			{
				return Candidate;
			}
		}
	}
	return FString();
}
} // namespace

bool RunWithTimeLimit(const FString& Exe, const FString& Args, double Seconds, FString& OutStdOut, int32& OutCode)
{
	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	FPlatformProcess::CreatePipe(ReadPipe, WritePipe);
	FProcHandle Proc = FPlatformProcess::CreateProc(*Exe, *Args, false, true, true, nullptr, 0, nullptr, WritePipe);
	bool bInTime = true;
	OutCode = -1;
	if (Proc.IsValid())
	{
		const double Deadline = FPlatformTime::Seconds() + Seconds;
		while (FPlatformProcess::IsProcRunning(Proc))
		{
			OutStdOut += FPlatformProcess::ReadPipe(ReadPipe);
			// the editor quitting ends it too: the module shuts down while a worker waits for it
			if (FPlatformTime::Seconds() > Deadline || IsEngineExitRequested())
			{
				FPlatformProcess::TerminateProc(Proc, true);
				bInTime = false;
				break;
			}
			FPlatformProcess::Sleep(0.01f);
		}
		OutStdOut += FPlatformProcess::ReadPipe(ReadPipe);
		if (bInTime)
		{
			FPlatformProcess::GetProcReturnCode(Proc, &OutCode);
		}
		FPlatformProcess::CloseProc(Proc);
	}
	FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	return bInTime;
}

namespace
{
// The longest one p4 command may take: Perforce's own wait for the server is bounded too (net.maxwait), and a command
// still running then is ended, so a server that does not answer costs this much on the worker thread, and nothing on the
// game thread (see ReadPerforceTypes).
constexpr double LkP4Seconds = 20.0;

// p4 -ztag with the given connection, the file list through -x; stderr comes with stdout (-ztag records are the lines
// starting "... ", which the parse keeps).
bool LkRunP4(const FString& P4, const FString& Connection, const FString& Command, const TArray<FString>& Files, FString& OutStdOut, FString& OutError)
{
	FString Args = TEXT("-vnet.maxwait=10 -ztag") + Connection;
	FString ListFile;
	if (!Files.IsEmpty())
	{
		ListFile = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("McpP4"), TEXT(".txt"));
		FFileHelper::SaveStringToFile(FString::Join(Files, TEXT("\n")), *ListFile);
		Args += FString::Printf(TEXT(" -x \"%s\""), *ListFile);
	}
	int32 Code = -1;
	const bool bTimedOut = !RunWithTimeLimit(P4, Args + TEXT(" ") + Command, LkP4Seconds, OutStdOut, Code);
	if (!ListFile.IsEmpty())
	{
		IFileManager::Get().Delete(*ListFile);
	}
	if (bTimedOut)
	{
		OutError = FString::Printf(TEXT("p4 %s did not answer within %.0f s (is the server reachable?)"), *Command, LkP4Seconds);
		return false;
	}
	// fstat answers 1 when some files are not on the server; their lines are not records and the rest still comes.
	if (Code != 0 && ParseZtag(OutStdOut).IsEmpty())
	{
		OutError = FString::Printf(TEXT("p4 %s failed (%d): %s"), *Command, Code, *OutStdOut.TrimStartAndEnd().Left(500));
		return false;
	}
	return true;
}

FString LkKey(const FString& File)
{
	FString Key = FPaths::ConvertRelativePathToFull(File);
	FPaths::NormalizeFilename(Key);
	return Key.ToLower();
}
} // namespace

FString PerforceConnection()
{
	const FString Ini = SourceControlHelpers::GetSettingsIni();
	const TCHAR* Section = TEXT("PerforceSourceControl.PerforceSourceControlSettings");
	FString Args;
	bool bP4Config = false;
	GConfig->GetBool(Section, TEXT("UseP4Config"), bP4Config, Ini);
	if (!bP4Config)
	{
		const TCHAR* const Keys[][2] = {{TEXT("Port"), TEXT("-p")}, {TEXT("UserName"), TEXT("-u")}, {TEXT("Workspace"), TEXT("-c")}};
		for (const auto& Each : Keys)
		{
			FString Value;
			if (GConfig->GetString(Section, Each[0], Value, Ini) && !Value.IsEmpty())
			{
				Args += FString::Printf(TEXT(" %s \"%s\""), Each[1], *Value);
			}
		}
	}
	return Args;
}

bool ReadPerforceTypes(TArray<FFile>& Files, const FString& Connection, FString& OutError)
{
	const FString P4 = LkFindP4();
	if (P4.IsEmpty())
	{
		OutError = TEXT("no p4 command line on the PATH: file types (exclusive checkout) were not read");
		return false;
	}
	FString Info, Stat, Where, Map;
	if (!LkRunP4(P4, Connection, TEXT("info"), {}, Info, OutError))
	{
		return false;
	}
	const TArray<TMap<FString, FString>> InfoRecords = ParseZtag(Info);
	const bool bCaseSensitive = !InfoRecords.IsEmpty() && InfoRecords[0].FindRef(TEXT("caseHandling")) == TEXT("sensitive");
	TMap<FString, int32> ByKey;
	TArray<FString> Paths;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		ByKey.Add(LkKey(Files[Index].File), Index);
		Paths.Add(FPaths::ConvertRelativePathToFull(Files[Index].File));
	}
	if (!LkRunP4(P4, Connection, TEXT("fstat -T clientFile,depotFile,headType,type"), Paths, Stat, OutError))
	{
		return false;
	}
	TSet<int32> Typed;
	for (const TMap<FString, FString>& Record : ParseZtag(Stat))
	{
		const int32* Index = ByKey.Find(LkKey(Record.FindRef(TEXT("clientFile"))));
		const FString Type = Record.Contains(TEXT("type")) ? Record.FindRef(TEXT("type")) : Record.FindRef(TEXT("headType"));
		if (Index && !Type.IsEmpty())
		{
			Files[*Index].FileType = Type;
			Files[*Index].bExclusive = IsExclusiveType(Type);
			Typed.Add(*Index);
		}
	}
	TArray<FString> Untyped;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		if (!Typed.Contains(Index))
		{
			Untyped.Add(Paths[Index]);
		}
	}
	if (Untyped.IsEmpty() || !LkRunP4(P4, Connection, TEXT("where"), Untyped, Where, OutError) || !LkRunP4(P4, Connection, TEXT("typemap -o"), {}, Map, OutError))
	{
		return Untyped.IsEmpty();
	}
	const TArray<FTypeMapLine> Lines = ParseTypeMap(Map);
	for (const TMap<FString, FString>& Record : ParseZtag(Where))
	{
		const int32* Index = ByKey.Find(LkKey(Record.FindRef(TEXT("path"))));
		if (Index)
		{
			const FString Type = TypeMapType(Lines, Record.FindRef(TEXT("depotFile")), bCaseSensitive);
			Files[*Index].FileType = Type.IsEmpty() ? FString(TEXT("binary (no typemap line: the server's guess)")) : Type;
			Files[*Index].bExclusive = IsExclusiveType(Type);
		}
	}
	return true;
}
} // namespace McpLocks
