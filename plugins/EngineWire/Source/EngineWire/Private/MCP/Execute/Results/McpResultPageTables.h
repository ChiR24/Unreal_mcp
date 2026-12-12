// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

struct FMcpPageOwner;
struct FMcpResultPage;

// What a paged reply says about the tables kept behind it (McpNativeResultPages.cpp): each paged list's handle, its
// columns on the first page, and on that page too the system_control query_result call that reads them, so that a
// question about every row is one call instead of reading every page.
namespace McpResultPageTables
{
/** The handle query_result reads list List of Lists paged lists by: the kept result's id, and with several lists the
 *  list's place too. */
FString Handle(const FString& Id, int32 Lists, int32 List);

/** Keeps each list (Starts: where each begins in Items; Sizes: each item's serialized size) whole as a typed table
 *  under its handle, for Owner. Whether the first list's table is held (one larger than the whole budget is not). */
bool Keep(const FString& Id, const FMcpPageOwner& Owner, const TArray<FString>& Fields, const TArray<int32>& Starts,
          const TArray<TSharedPtr<FJsonValue>>& Items, const TArray<int64>& Sizes);

/** Row's handle: list List of Lists under Id, named only while its table is held, so a page never offers one that
 *  query_result cannot read. */
void NameHandle(FJsonObject& Row, const FString& Id, int32 Lists, int32 List);

/** What the first page carries beyond a later one, and what that costs it. */
struct FFirstPage
{
    TArray<TSharedPtr<FJsonObject>> Columns; // per list: schema, or schemaColumns when the schemas are too wide
    TSharedPtr<FJsonObject> QueryCall;       // null when the page has no room for it
    int64 Chars = 0;

    /** Each list's columns: their schemas, or only their column counts when the schemas together are wider than a
     *  quarter of Budget (query_result names every column). Returns Chars. */
    int64 Name(const TArray<TSharedPtr<FJsonValue>>& Items, const TArray<int32>& Starts, int64 Budget);

    /** The query_result call on Handle, kept when Room (the page's room for items, less Chars) still fits the largest
     *  item beside it; otherwise the page goes without (its handle is still named). */
    void OfferQuery(const FString& Handle, int64 Room, const TArray<int64>& Sizes);

    /** Puts them on the first page: one list's columns in the page block, several lists' each in its row of lists. */
    void Put(FMcpResultPage& Out) const;
};
} // namespace McpResultPageTables
