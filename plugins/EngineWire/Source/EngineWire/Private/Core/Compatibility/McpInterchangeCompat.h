// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

namespace McpCompat
{
// The uids of the nodes an Interchange factory node is made after. UE 5.7 fills an array, later engines answer a set: the
// first of these is taken where the call without an argument is there.
template <typename TNode>
auto FactoryDependencies(const TNode& Node, int) -> decltype(TSet<FString>(Node.GetFactoryDependencies()))
{
    return Node.GetFactoryDependencies();
}

template <typename TNode>
TSet<FString> FactoryDependencies(const TNode& Node, long)
{
    TArray<FString> Uids;
    Node.GetFactoryDependencies(Uids);
    return TSet<FString>(Uids);
}
} // namespace McpCompat
