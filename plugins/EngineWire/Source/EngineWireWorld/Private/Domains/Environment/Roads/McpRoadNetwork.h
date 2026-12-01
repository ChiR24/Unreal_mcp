// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// The part of plan_road_network that never touches the engine: the shortest network of roads joining sites, over the
// roads that can be built. Candidate roads join each site to its nearest few; Kruskal takes them shortest first, each
// road's length found only when it is the next candidate (a straight line is never longer than its road, so a candidate
// whose road is known and shorter than every other's line is the next edge of the minimum spanning tree: lazy Kruskal,
// exact over the candidates with the fewest searches). Groups the candidates leave apart are then offered the nearest
// pair between them not yet tried, until they join or no pair is left.
namespace McpRoadNetwork
{
struct FPair
{
    int32 A = 0;
    int32 B = 0;
};

class FPlanner
{
public:
    FPlanner(const TArray<FVector2D>& InSites, int32 Nearest);
    /** The next road whose length is wanted; false when the network is settled. */
    bool Next(FPair& OutPair);
    /** The wanted road's length (cm), or a negative one when no road can be built. */
    void Resolve(double LengthCm);
    const TArray<FPair>& Chosen() const { return Taken; }
    const TArray<FPair>& Failed() const { return Refused; }
    /** Sites by group: one group when the network joins them all. */
    TArray<TArray<int32>> Groups();
    int32 Searches() const { return Searched; }

private:
    struct FCandidate
    {
        double Key = 0.0;      // the line's length until the road is known, then the road's
        FPair Pair;
        bool bKnown = false;
    };
    static bool Sooner(const FCandidate& L, const FCandidate& R) { return L.Key < R.Key; }
    static uint64 Id(int32 A, int32 B) { return static_cast<uint64>(FMath::Min(A, B)) << 32 | static_cast<uint32>(FMath::Max(A, B)); }
    int32 Find(int32 Site);
    void Offer(int32 A, int32 B);
    bool Bridge();

    TArray<FVector2D> Sites;
    TArray<int32> Parent;
    TArray<FCandidate> Heap;
    TSet<uint64> Offered;
    TArray<FPair> Taken, Refused;
    FCandidate Pending;
    bool bPending = false;
    int32 Searched = 0;
};

// build_environment plan_road_network (McpEnvRoadNetwork.cpp).
bool HandlePlanRoadNetwork(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpRoadNetwork
