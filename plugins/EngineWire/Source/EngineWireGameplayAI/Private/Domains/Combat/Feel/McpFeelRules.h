// Copyright (c) 2025 EngineWire Contributors
// The audit's checks of the moveset as data (McpFeelRules.cpp), and the way into each move from idle.
#pragma once

#include "Domains/Combat/Feel/McpFeel.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

namespace McpFeel {
// The presses that bring a move about from idle: Start from idle, then each hop's input inside its move's window.
struct FPath {
  int32 Start = INDEX_NONE;
  TArray<TPair<int32, int32>> Hops; // (the move cancelled out of, the input pressed)
  bool bReachable = false;
};

// The shortest way into every move (breadth first over starts and chains).
TArray<FPath> Paths(const FSpec &Spec);

// frames, chains, hitstop, buffer and shake: the moveset as numbers, judged by the rules a fighting game is tuned by.
void JudgeData(const FSpec &Spec, const TArray<FPath> &Ways, FMcpRuleJudge &Judge);
} // namespace McpFeel
