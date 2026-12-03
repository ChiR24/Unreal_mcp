// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

struct FMcpPageOwner;
struct FMcpResultPage;

// What a paged reply says about the tables kept behind it (McpNativeResultPages.cpp): each paged list's handle, and its
// columns on the first page, for system_control query_result.
namespace McpResultPageTables
{
/** The handle query_result reads list List of Lists paged lists by: the kept result's id, and with several lists the
 *  list's place too. */
FString Handle(const FString& Id, int32 Lists, int32 List);

/** Keeps each list (Starts: where each begins in Items; Sizes: each item's serialized size) whole as a typed table
 *  under its handle, for Owner. */
void Keep(const FString& Id, const FMcpPageOwner& Owner, const TArray<FString>& Fields, const TArray<int32>& Starts,
          const TArray<TSharedPtr<FJsonValue>>& Items, const TArray<int64>& Sizes);

/** What the first page carries beyond a later one, and what that costs it. */
struct FFirstPage
{
    TArray<TSharedPtr<FJsonObject>> Columns; // per list: schema, or schemaColumns when the schemas are too wide
    int64 Chars = 0;

    /** Each list's columns: their schemas, or only their column counts when the schemas together are wider than a
     *  quarter of Budget (query_result names every column). Returns Chars. */
    int64 Name(const TArray<TSharedPtr<FJsonValue>>& Items, const TArray<int32>& Starts, int64 Budget);

    /** Puts them on the first page: one list's columns in the page block, several lists' each in its row of lists. */
    void Put(FMcpResultPage& Out) const;
};
} // namespace McpResultPageTables
