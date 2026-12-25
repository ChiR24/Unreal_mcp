// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Tarjan's strongly connected components: the number of the group each node of a directed graph belongs to, where Out[V]
// holds the nodes V's edges lead to. Nodes that reach each other share a group; an edge between groups leads to the lower one.
inline TArray<int32> McpStrongComponents(const TArray<TArray<int32>>& Out)
{
    TArray<int32> Index, Low, Group, Stack;
    Index.Init(INDEX_NONE, Out.Num());
    Low.Init(0, Out.Num());
    Group.Init(INDEX_NONE, Out.Num());
    int32 Counter = 0, Groups = 0;
    TFunction<void(int32)> Visit = [&](int32 V)
    {
        Index[V] = Low[V] = Counter++;
        Stack.Push(V);
        for (const int32 W : Out[V])
        {
            if (Index[W] == INDEX_NONE)
            {
                Visit(W);
                Low[V] = FMath::Min(Low[V], Low[W]);
            }
            else if (Group[W] == INDEX_NONE) // still on the stack
            {
                Low[V] = FMath::Min(Low[V], Index[W]);
            }
        }
        if (Low[V] == Index[V])
        {
            int32 W;
            do
            {
                W = Stack.Pop();
                Group[W] = Groups;
            } while (W != V);
            ++Groups;
        }
    };
    for (int32 V = 0; V < Out.Num(); ++V)
    {
        if (Index[V] == INDEX_NONE)
        {
            Visit(V);
        }
    }
    return Group;
}
