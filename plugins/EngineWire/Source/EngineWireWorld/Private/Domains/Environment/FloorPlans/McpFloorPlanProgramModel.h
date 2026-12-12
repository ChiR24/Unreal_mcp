// Copyright (c) 2025 EngineWire Contributors
// The room program's CP-SAT model (McpFloorPlanProgramModel.cpp), shared with the Benders loop that solves it
// (McpFloorPlanProgramSolve.cpp).
#pragma once

#include "Domains/Environment/FloorPlans/McpFloorPlanProgram.h"
#include "Foundation/Solvers/CpSat/McpCpSat.h"

namespace McpFloorPlan
{
namespace Program
{
struct FVars
{
    int32 X = 0, Y = 0, W = 0, H = 0, A = 0;
};

struct FBuild
{
    McpCpSat::FModel M;
    TArray<FVars> R;
    TMap<FIntPoint, int32> Adj; // a same-storey pair (lower index first): they share a wall a door wide
    TArray<TArray<int32>> Outer; // per room: its four outer-side literals
    TArray<int32> Entry;         // the entrance door on each outer side of its room
    McpCpSat::FExpr Misses;
};

/** The model of Ask on a footprint Wc x Hc cells, with the cuts so far, hinted with the last layout. */
FBuild Build(const FAsk& Ask, int32 Wc, int32 Hc, const TArray<TArray<int32>>& Cuts, const TArray<FIntRect>& Hint);
} // namespace Program
} // namespace McpFloorPlan
