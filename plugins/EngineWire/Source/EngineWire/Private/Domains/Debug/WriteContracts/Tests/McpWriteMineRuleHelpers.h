// Copyright (c) 2025 EngineWire Contributors
//
// Small builders the miner's rule tests share (McpWriteMineRulesTests.cpp, McpWriteMineReadBackTests.cpp).

#pragma once

#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

namespace McpWriteContracts::RuleTests
{
inline TSharedPtr<FJsonValue> RuleNum(double V) { return MakeShared<FJsonValueNumber>(V); }
inline TSharedPtr<FJsonValue> RuleStr(const FString& V) { return MakeShared<FJsonValueString>(V); }
inline TSharedPtr<FJsonValue> RuleFlag(bool V) { return MakeShared<FJsonValueBoolean>(V); }

inline TArray<const FStoredSample*> RulePointers(const TArray<FStoredSample>& Samples)
{
    TArray<const FStoredSample*> Out;
    for (const FStoredSample& Sample : Samples) Out.Add(&Sample);
    return Out;
}

inline bool RuleHas(const TArray<FContract>& All, const TCHAR* Kind, const TCHAR* Var, const TCHAR* Other = nullptr)
{
    return All.ContainsByPredicate([&](const FContract& C) { return C.Kind == Kind && C.Var == Var && (!Other || C.Other == Other); });
}
} // namespace McpWriteContracts::RuleTests
