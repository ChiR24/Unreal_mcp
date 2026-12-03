// Copyright (c) 2025 EngineWire Contributors
//
// The livelock half of McpModelCheck (McpModelCheck.h): where a play can circle forever without reaching an end.

#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"

namespace McpModelCheck
{
// The first state, in breadth-first order, that a play can circle through forever without reaching an end: of the states
// that cannot reach one, those left once every state with no move into or out of the rest is peeled away. A state that
// only runs into a deadlock is no livelock; the deadlock is reported as one.
int32 FirstLooping(int32 Num, const TArray<int32>& EdgeFrom, const TArray<int32>& EdgeTo, const TBitArray<>& CanEnd)
{
    TArray<int32> Out, In;
    Out.Init(0, Num);
    In.Init(0, Num);
    TArray<TArray<int32>> Next, Prev;
    Next.SetNum(Num);
    Prev.SetNum(Num);
    for (int32 Edge = 0; Edge < EdgeFrom.Num(); ++Edge)
    {
        const int32 From = EdgeFrom[Edge], To = EdgeTo[Edge];
        if (!CanEnd[From] && !CanEnd[To])
        {
            ++Out[From], ++In[To];
            Next[From].Add(To);
            Prev[To].Add(From);
        }
    }
    TBitArray<> Gone(CanEnd);
    TArray<int32> Queue;
    for (int32 At = 0; At < Num; ++At)
    {
        if (!CanEnd[At] && (Out[At] == 0 || In[At] == 0))
        {
            Queue.Add(At);
        }
    }
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 At = Queue[Head];
        if (Gone[At])
        {
            continue;
        }
        Gone[At] = true;
        for (const int32 To : Next[At])
        {
            if (!Gone[To] && --In[To] == 0)
            {
                Queue.Add(To);
            }
        }
        for (const int32 From : Prev[At])
        {
            if (!Gone[From] && --Out[From] == 0)
            {
                Queue.Add(From);
            }
        }
    }
    return Gone.Find(false);
}
} // namespace McpModelCheck
