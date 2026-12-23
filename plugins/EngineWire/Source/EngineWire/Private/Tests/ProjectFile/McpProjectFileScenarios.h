#pragma once

// The writes the race and stop tests run, each from the same start, and a hook at the writer's steps (McpFileProtocol's
// OnStep, this thread only) that counts them and acts at one.

#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Tests/ProjectFile/McpProjectFileTestFolder.h"

#if !PLATFORM_WINDOWS
namespace McpProjectFileTest
{
enum class EScenario : uint8 { Replace, Create, Write, Remove };
inline const TCHAR* const ScenarioNames[] = {TEXT("replace"), TEXT("create"), TEXT("write"), TEXT("remove")};
inline const TCHAR* const Leaf = TEXT("Rig.dna");

inline const TArray<uint8>& Initial()
{
	static const TArray<uint8> Bytes = BytesOf("INITIAL-BYTES-0123456789");
	return Bytes;
}

inline const TArray<uint8>& Ours()
{
	static const TArray<uint8> Bytes = BytesOf("NEW-BYTES-abcdefghijklmnopqrstuvwxyz");
	return Bytes;
}

inline const TArray<uint8>& Theirs()
{
	static const TArray<uint8> Bytes = BytesOf("ANOTHER-PROGRAM-ZYX");
	return Bytes;
}

// The folder as each run starts: the initial file at the name (none for a create), and its stamp.
inline FMcpProjectFileStamp Start(const FString& Folder, EScenario Scenario)
{
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	IFileManager::Get().MakeDirectory(*Folder, true);
	FString Error;
	TArray<uint8> Read;
	FMcpProjectFileStamp Stamp;
	if (Scenario != EScenario::Create && McpWriteProjectFile(Folder / Leaf, Initial(), Error)) McpReadProjectFile(Folder / Leaf, Read, Stamp, Error);
	return Stamp;
}

// The scenario's call: true when the writer says it did what it was asked. bChanged: what a refused replace says of the
// file that was there.
inline bool Run(const FString& Folder, EScenario Scenario, const FMcpProjectFileStamp& Stamp, FString& Error, bool* bChanged = nullptr)
{
	FMcpProjectFileStamp Written;
	switch (Scenario)
	{
	case EScenario::Replace: return McpReplaceProjectFile(Folder / Leaf, Ours(), Stamp, Written, Error, bChanged);
	case EScenario::Create: return McpReplaceProjectFile(Folder / Leaf, Ours(), FMcpProjectFileStamp(), Written, Error);
	case EScenario::Write: return McpWriteProjectFile(Folder / Leaf, Ours(), Error);
	default: return McpRemoveProjectFile(Folder / Leaf, Stamp, Error);
	}
}

// The writer's steps counted on this thread; at step At (counted from 0), or at the first step named AtName, Act runs once.
struct FStepHook
{
	static FStepHook*& Current()
	{
		static FStepHook* Hook = nullptr;
		return Hook;
	}
	int32 Count = 0, At = -1;
	const char* AtName = nullptr;
	bool bActed = false;
	TFunction<void(const char*)> Act;
	explicit FStepHook(int32 InAt, TFunction<void(const char*)> InAct, const char* InAtName = nullptr) : At(InAt), AtName(InAtName), Act(MoveTemp(InAct))
	{
		Current() = this;
		McpFileProtocol::OnStep = [](const char* Step)
		{
			FStepHook& Hook = *Current();
			const bool bHere = Hook.AtName ? FCStringAnsi::Strcmp(Step, Hook.AtName) == 0 : Hook.Count == Hook.At;
			++Hook.Count;
			if (bHere && !Hook.bActed && Hook.Act) Hook.bActed = true, Hook.Act(Step);
		};
	}
	~FStepHook()
	{
		McpFileProtocol::OnStep = nullptr;
		Current() = nullptr;
	}
};
} // namespace McpProjectFileTest
#endif
