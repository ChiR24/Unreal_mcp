// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpLiveStateRevisions.h"

// Big results kept as handles. A list too large for one reply is kept here as a typed, versioned table:
// its rows as the handler gave them, the columns its rows carry with their types, the exact total, the call that made
// it and the editor's state revisions when it was made. The reply carries the head, the total, the schema and the
// handle; system_control query_result then filters, sorts, groups, aggregates or diffs the rows with a small query on
// the Datalog engine (McpResultQuery.h) instead of running the call again. Tables are held per principal, for
// KeepSeconds after their last use, within a character budget (the oldest go first).
namespace McpResultTables
{
constexpr double KeepSeconds = 1800.0;
constexpr int64 BudgetChars = 64ll * 1024 * 1024;
constexpr int32 MaxTables = 64;

enum class EColumnType : uint8
{
    Text,
    Number,
    Bool,
    List,   // an array of scalars: each element readable as text
    Object, // an object nested deeper than one level, or an array of objects: kept, compared as JSON text
};

struct FColumn
{
    FString Name;       // a field, or a dotted field one object down (location.x)
    EColumnType Type = EColumnType::Text;
    int32 Present = 0;  // rows that carry it
    bool bMixed = false; // rows disagree on its type (read as text)
};

struct FTable
{
    FString Handle;
    FString Principal;
    FString CapabilityId;
    FString Field;     // the reply field the rows came from
    TSharedPtr<FJsonObject> Call; // the call's routing and params
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<FColumn> Columns;
    TArray<FString> Prefixes; // the content paths its caller is held to (none: not held): Revisions are counted within them
    FMcpLiveStateRevisionSnapshot Revisions;
    FDateTime Made;
    int64 Chars = 0;
};

/** The columns Rows carry: each scalar field of an object row, and each scalar field of an object one level down under
 *  a dotted name, typed; a row that is no object is one column, "value". In first-seen order. */
TArray<FColumn> SchemaOf(const TArray<TSharedPtr<FJsonValue>>& Rows);

/** The schema as the reply says it: [{name, type, present}]. */
TArray<TSharedPtr<FJsonValue>> SchemaJson(const TArray<FColumn>& Columns);

/** Keeps Rows (Field of the result the call made) under Handle for Principal, held to Prefixes (none: not held); Chars
 *  is their serialized size. The oldest tables go to make room for it, never it. False, and nothing kept or dropped,
 *  when it alone is larger than the whole budget: its reply then names no handle for it. */
bool Keep(const FString& Handle, const FString& Principal, const FString& CapabilityId, const FString& Field,
          const TSharedPtr<FJsonObject>& Call, const TArray<TSharedPtr<FJsonValue>>& Rows, int64 Chars,
          const TArray<FString>& Prefixes = {});

/** Whether a table is held under Handle now (whoever kept it). */
bool Holds(const FString& Handle);

/** The table under Handle, when Principal kept it and it is still held (its keep time starts again); else null with
 *  OutCode RESULT_HANDLE_EXPIRED (gone or never made) or RESULT_HANDLE_FORBIDDEN (another principal's). */
TSharedPtr<const FTable> Find(const FString& Handle, const FString& Principal, FString& OutCode);

/** The editor states that changed since Table was made (selection, level, assetRegistry, package), within the paths its
 *  caller is held to: another team's edits make no table of theirs stale. */
TArray<FString> ChangedSince(const FTable& Table);

/** Drops every table (automation tests). */
void Reset();
} // namespace McpResultTables
