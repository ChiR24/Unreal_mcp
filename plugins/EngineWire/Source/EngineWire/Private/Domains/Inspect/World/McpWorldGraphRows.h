// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Inspect/World/McpWorldGraph.h"

// The rows inspect query_world answers with (McpWorldGraphQuery.cpp): objects, rooms and areas as JSON.
namespace McpWorldGraph
{
TArray<TSharedPtr<FJsonValue>> Vec(const FVector& V);

struct FQuery
{
    FGraph& Graph;
    const TSharedPtr<FJsonObject>& Payload;
    bool bRooms = false; // add room and area to each row
    FString ClassName, Tag, Filter;

    bool Keep(const FObject& Object) const;
    TSharedPtr<FJsonObject> Row(int32 Index, double Distance = -1.0) const;
    TArray<TSharedPtr<FJsonValue>> Rows(const TArray<int32>& Indices) const;
};

TSharedPtr<FJsonObject> SpaceRow(const FGraph& Graph, int32 Space, int32 Objects);

/** query rooms or areas: every room (or area) with the objects that pass the filters counted in it. */
FString ListSpaces(FQuery& Q, const FString& Kind, int32 Limit, const TSharedPtr<FJsonObject>& Out);

/** The layers' sizes and the call's timing, on every answer; the summary's message. */
FString AddLayersAndTiming(const FGraph& Graph, double StartSeconds, const TSharedPtr<FJsonObject>& Out);
}
