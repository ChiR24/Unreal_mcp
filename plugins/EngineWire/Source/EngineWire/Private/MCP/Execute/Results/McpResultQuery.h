// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "MCP/Execute/Results/McpResultTables.h"

namespace McpDatalog
{
struct FFactSet;
}

// A query on a kept result table (McpResultTables.h), run on the Datalog engine (Foundation/Datalog, Soufflé syntax).
// The table goes in as facts, one row each in row(r), every scalar as text in t(r, field, value), every number and
// bool also in n(r, field, value) (a bool as 0 or 1), and every element of a list in e(r, field, element); a field one
// object down is named field.inner. The where conditions and a caller's own rules (rule: Soufflé rules over row, t, n
// and e deriving pick(r)) become one rule for keep(r); groupBy and the aggregates become Soufflé aggregates over
// keep; a diff against a second table becomes added, removed and changed relations over the rows' key. Sorting,
// paging and the fields shown are applied to the kept rows afterwards.
namespace McpResultQuery
{
struct FCondition
{
    FString Field;
    FString Op; // eq ne lt le gt ge contains matches in exists missing
    TSharedPtr<FJsonValue> Value;
};

struct FAggregate
{
    FString Op; // count sum min max mean
    FString Field; // needed by all but count
};

struct FOrder
{
    FString Field;
    bool bDescending = false;
};

struct FQuery
{
    TArray<FCondition> Where;
    FString Rule;
    FString GroupBy;
    TArray<FAggregate> Aggregates;
    TArray<FOrder> OrderBy;
    TArray<FString> Select;
    int32 Offset = 0;
    int32 Limit = 50;
    FString DiffKey;     // with a second table: the field that names a row in both
    FString DiffAgainst; // and that table's handle
};

// The record's bounds (system-control/results.ts), refused past them by every door alike.
constexpr int32 MaxLimit = 500;
constexpr int32 MaxConditions = 32;
constexpr int32 MaxRuleChars = 8000;
constexpr int32 MaxAggregates = 8;
constexpr int32 MaxOrderBy = 4;
constexpr int32 MaxFields = 32;
constexpr int32 MaxHandleChars = 64;
// The work one query may do on the game thread (McpDatalog::FEngine::FBudget, its steps weighed by their time); past it
// the query is refused with why (INVALID_QUERY): a rule that derives without end, a join of every row with every row, a
// text built ever longer. 40,000,000 steps is under a second of evaluation on a desktop editor, whatever the rule.
constexpr int64 MaxSteps = 40000000;
constexpr int64 MaxDerived = 1000000;
constexpr int64 MaxNewText = 16000000;

/** Reads the query from Payload (where, rule, groupBy, aggregates, orderBy, fields, offset, limit, diff); false with
 *  OutError and OutCode for a malformed one: INVALID_QUERY for a field of the wrong shape, OUT_OF_RANGE for a count,
 *  length or number past the record's bounds (as the schema refuses it through /mcp). Nothing malformed is skipped. */
bool Parse(const TSharedPtr<FJsonObject>& Payload, FQuery& Out, FString& OutError, FString* OutCode = nullptr);

/** Table's rows as facts: row, t, n and e, each name followed by Suffix ("2" for the table a diff compares with).
 *  (McpResultQueryProgram.cpp) */
void AddFacts(const McpResultTables::FTable& Table, const FString& Suffix, McpDatalog::FFactSet& Out);

/** The Soufflé program the query runs over Table (and Against, for a diff); empty with OutError when a condition names
 *  an operation its column's type cannot take. (McpResultQueryProgram.cpp) */
FString Program(const FQuery& Query, const McpResultTables::FTable& Table, const McpResultTables::FTable* Against, FString& OutError);

/** Runs Query on Table (and Against) and writes the answer into Out: matched (rows kept), rows (sorted, paged, the
 *  fields selected), groups with their aggregates, or added, removed and changed for a diff. False with OutError when
 *  the query cannot run (an op its column's type cannot take, a rule that does not load or derives a relation the rows
 *  fill, an evaluation past MaxSteps, MaxDerived or MaxNewText): an invalid query. */
bool Run(const FQuery& Query, const McpResultTables::FTable& Table, const McpResultTables::FTable* Against,
         const TSharedPtr<FJsonObject>& Out, FString& OutError);

/** The value of Field (dotted: one object down) in Row; null when the row has none. */
TSharedPtr<FJsonValue> FieldOf(const TSharedPtr<FJsonValue>& Row, const FString& Field);
} // namespace McpResultQuery
