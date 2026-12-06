// Copyright (c) 2025 EngineWire Contributors
#pragma once

// LiveOps hotfixes as the engine's hotfix manager (UOnlineHotfixManager) applies them: an ini file served from title
// storage is layered onto the config branch its name says (DefaultGame.ini -> Game), every loaded object of a config
// class whose section changed reloads its config properties, [ConsoleVariables] are set at hotfix priority, and
// [AssetHotfix] lines in the Game file edit data tables and curves (+DataTable=<path>;RowUpdate;<row>;<column>;<value>,
// AddRow, TableUpdate, CurveUpdate). A hotfix line that names a missing class, a property that is not config, a value
// its type cannot take, a cvar held above hotfix priority, or a row or column the table lacks changes nothing in the
// live game, silently. Inspect reads the engine; the judge is pure.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpHotfix
{
struct FLine
{
	int32 Number = 0;
	FString Section, Op, Key, Value;
};

// One thing a line does wrong or worth knowing: its check and where (line, section, key).
struct FFinding
{
	FString Check, At;
};

struct FInspection
{
	FString File, Branch;
	bool bKnownBranch = false;
	int32 Settings = 0, Cvars = 0, Rows = 0;
	TArray<FFinding> Findings;
};

/** The lines of an ini text, each with its section and its array operator (+, -, !, . or none). */
TArray<FLine> Parse(const FString& Content);

/** The config branch a hotfix file layers onto: DefaultGame.ini, WindowsGame.ini or Game.ini -> Game. */
FString BranchName(const FString& FileName);

/** The loaded config file of a branch (GGameIni for Game ...), or empty when it is no branch this engine names. */
FString BranchFile(const FString& Branch);

FInspection Inspect(const FString& FileName, const TArray<FLine>& Lines);

/** Whether a check is a problem (the line changes nothing, or not what was meant) rather than a note. */
bool IsProblem(const FString& Check);

TSharedPtr<FJsonObject> Verify(const FInspection& Inspection);

/** The priority a hotfix sets console variables at: hotfix where the engine has one, code before that. */
inline EConsoleVariableFlags CvarPriority()
{
#if MCP_HAS_CVAR_SET_BY_HOTFIX
	return ECVF_SetByHotfix;
#else
	return ECVF_SetByCode;
#endif
}

/** Whether a console variable is held above that priority, so a hotfix's Set is ignored. */
inline bool CvarOutranked(const IConsoleVariable& Cvar)
{
	return (static_cast<uint32>(Cvar.GetFlags()) & ECVF_SetByMask) > static_cast<uint32>(CvarPriority());
}

/** Applies a verified hotfix to this editor session, as the hotfix manager would: the count of changes made. */
int32 Apply(const FInspection& Inspection, const TArray<FLine>& Lines);

bool HandleVerifyHotfix(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeHotfix(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpHotfix
