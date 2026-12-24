#include "Domains/AssetWorkflow/DataTables/McpAssetDataTableShared.h"


// Split out of McpAssetDataTableRows.cpp: the merge fix on update_row pushed that shard past the
// 250 pure-line ceiling, and bulk import/clear is a separate responsibility from
// the single-row verbs anyway. The anonymous-namespace helpers below moved with
// it wholesale, so no name is defined twice in this Unity-merged folder.
namespace
{
    TSharedPtr<FJsonObject> MakeInvalidEntry(const FString& RowName, const FString& Reason)
    {
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("rowName"), RowName);
        Entry->SetStringField(TEXT("reason"), Reason);
        return Entry;
    }

    // A validated row: its built memory is added as-is (or freed if the import aborts).
    struct FPendingRow
    {
        FName Name;
        TSharedPtr<FJsonObject> Data;
        uint8* Mem;
    };
}

bool HandleDataTableBulkRowActions(
    const FString& Action,
    const TSharedPtr<FJsonObject>& Params,
    TSharedPtr<FJsonObject>& OutResult)
{
    // === import_data_table_rows ===
    // Validate EVERY row (build + check) before mutating the table. Existing
    // rows are only cleared after all inputs are proven valid, and invalid
    // entries are reported explicitly instead of dropped silently.
    if (Action == TEXT("import_data_table_rows"))
    {
        TSharedPtr<FJsonObject> R;
        UDataTable* Table = ResolveDataTable(Params, R);
        if (!Table) { OutResult = R; return true; }
        TArray<TSharedPtr<FJsonValue>> RowsArr;
        const TArray<TSharedPtr<FJsonValue>>* RowsArrPtr = nullptr;
        Params->TryGetArrayField(TEXT("rows"), RowsArrPtr);
        if (RowsArrPtr) { RowsArr = *RowsArrPtr; }
        bool bClearExisting = GetJsonBoolField(Params, TEXT("clearExisting"), false);
        if (RowsArr.Num() == 0)
        {
            // "MISSING_PARAMETER" as the whole message named neither the field
            // nor the shape, so the only way to learn it was trial and error.
            OutResult = McpDataTableMakeError(TEXT("MISSING_PARAMETER"),
                TEXT("'rows' must be a non-empty array of {\"rowName\": \"<name>\", \"rowData\": { <field>: <value>, ... }} objects. Field names are the row struct's own, e.g. {\"rowName\":\"ArcRifle\",\"rowData\":{\"DisplayName\":\"Arc Rifle\",\"Damage\":42}}."));
            return true;
        }
        if (!Table->RowStruct) { OutResult = McpDataTableMakeError(TEXT("INVALID_OPERATION"), TEXT("This data table has no row struct; bind one with set_row_struct first.")); return true; }

        TArray<FPendingRow> Pending;
        TSet<FName> Named;
        TArray<TSharedPtr<FJsonValue>> InvalidRows;
        for (const TSharedPtr<FJsonValue>& RowVal : RowsArr)
        {
            TSharedPtr<FJsonObject> RowObj = RowVal->AsObject();
            if (!RowObj.IsValid())
            {
                InvalidRows.Add(MakeShared<FJsonValueObject>(MakeInvalidEntry(TEXT(""), TEXT("Row entry is not a JSON object"))));
                continue;
            }
            FString RowName;
            if (!RowObj->TryGetStringField(TEXT("rowName"), RowName))
            {
                InvalidRows.Add(MakeShared<FJsonValueObject>(MakeInvalidEntry(TEXT(""), TEXT("Missing 'rowName' field"))));
                continue;
            }
            const TSharedPtr<FJsonObject>* RowDataPtr = nullptr;
            RowObj->TryGetObjectField(TEXT("rowData"), RowDataPtr);
            TSharedPtr<FJsonObject> RowData = RowDataPtr ? *RowDataPtr : nullptr;
            if (RowName.IsEmpty() || !RowData.IsValid())
            {
                InvalidRows.Add(MakeShared<FJsonValueObject>(MakeInvalidEntry(RowName, TEXT("Missing or invalid 'rowData' field"))));
                continue;
            }
            // Both were counted as imported and the last one stood.
            if (Named.Contains(FName(*RowName)))
            {
                InvalidRows.Add(MakeShared<FJsonValueObject>(MakeInvalidEntry(RowName, TEXT("The call names this row twice; its first entry counts"))));
                continue;
            }

            uint8* RowMem = nullptr;
            FString Err;
            if (!McpBuildDataTableRow(Table->RowStruct, RowData, RowMem, Err))
            {
                InvalidRows.Add(MakeShared<FJsonValueObject>(MakeInvalidEntry(RowName, Err)));
                continue;
            }
            Pending.Add({ FName(*RowName), RowData, RowMem });
            Named.Add(FName(*RowName));
        }

        // When clearing is requested, a single invalid entry makes the whole
        // import unsafe: applying the valid subset would silently destroy the
        // existing (cleared) rows. Abort before mutating so no rows are cleared
        // or imported, and report exactly which entries failed validation.
        if (bClearExisting && InvalidRows.Num() > 0)
        {
            for (const FPendingRow& P : Pending) { McpFreeDataTableRow(Table->RowStruct, P.Mem); }
            OutResult = McpDataTableMakeError(
                TEXT("VALIDATION_FAILED"),
                TEXT("Aborted import_data_table_rows: clearExisting=true but one or more rows failed validation. No existing rows were cleared and no rows were imported."));
            OutResult->SetNumberField(TEXT("skipped"), InvalidRows.Num());
            OutResult->SetArrayField(TEXT("invalidRows"), InvalidRows);
            return true;
        }

        // Only mutate after every input is validated.
        if (bClearExisting)
        {
            for (const FName& N : Table->GetRowNames()) { Table->RemoveRow(N); }
        }

        // import_rows REPLACES each named row: McpBuildDataTableRow starts from a
        // default-constructed struct, so any column an entry omits comes back as the
        // struct default rather than keeping its old value. That is correct for an
        // import, and silently destructive when a caller passes a partial row meaning
        // to patch it -- so count the omissions and say so.
        int32 Imported = 0;
        FString WorstOmittedRow;
        TArray<FString> WorstOmitted; // the columns the row that left out most did not send, by authored name
        int32 ColumnCount = 0;
        for (TFieldIterator<FProperty> PropIt(Table->RowStruct); PropIt; ++PropIt) { ++ColumnCount; }

        for (const FPendingRow& P : Pending)
        {
            if (P.Data.IsValid())
            {
                // Each row's own missing columns, by name. Counting its keys let a misspelled key stand in for a column, and
                // the names of every worst row so far were added up, so the list named columns the reported row had sent.
                TArray<FString> Omitted;
                for (TFieldIterator<FProperty> PropIt(Table->RowStruct); PropIt; ++PropIt)
                {
                    const FString Field = PropIt->GetAuthoredName();
                    if (!P.Data->HasField(Field)) { Omitted.Add(Field); }
                }
                if (Omitted.Num() > WorstOmitted.Num())
                {
                    WorstOmitted = MoveTemp(Omitted);
                    WorstOmittedRow = P.Name.ToString();
                }
            }
            Table->RemoveRow(P.Name);
            MCP_DATATABLE_ADD_ROW(Table, P.Name, P.Mem);
            McpFreeDataTableRow(Table->RowStruct, P.Mem);
            ++Imported;
        }
        const bool bSaved = McpDataTableSaveIfRequested(Params, Table);

        OutResult = McpHandlerUtils::CreateResultObject();
        OutResult->SetNumberField(TEXT("imported"), Imported);
        OutResult->SetBoolField(TEXT("saved"), bSaved);
        OutResult->SetNumberField(TEXT("skipped"), InvalidRows.Num());
        OutResult->SetArrayField(TEXT("invalidRows"), InvalidRows);
        if (WorstOmitted.Num() > 0)
        {
            WorstOmitted.Sort();
            OutResult->SetNumberField(TEXT("fieldsDefaulted"), WorstOmitted.Num());
            OutResult->SetStringField(
                TEXT("dataLossWarning"),
                FString::Printf(
                    TEXT("import_rows replaces rows rather than merging: row '%s' supplied %d of %d columns, so %d were reset to the row struct's defaults (%s). Use update_row to patch a row without touching its other columns."),
                    *WorstOmittedRow, ColumnCount - WorstOmitted.Num(), ColumnCount, WorstOmitted.Num(),
                    *FString::Join(WorstOmitted, TEXT(", "))));
        }
        McpHandlerUtils::AddVerification(OutResult, Table);
        return true;
    }

    // === clear_data_table_rows ===
    if (Action == TEXT("clear_data_table_rows"))
    {
        TSharedPtr<FJsonObject> R;
        UDataTable* Table = ResolveDataTable(Params, R);
        if (!Table) { OutResult = R; return true; }

        const int32 Cleared = Table->GetRowNames().Num();
        for (const FName& N : Table->GetRowNames()) { Table->RemoveRow(N); }
        const bool bSaved = McpDataTableSaveIfRequested(Params, Table);

        OutResult = McpHandlerUtils::CreateResultObject();
        OutResult->SetBoolField(TEXT("cleared"), true);
        OutResult->SetNumberField(TEXT("rowsCleared"), Cleared);
        OutResult->SetBoolField(TEXT("saved"), bSaved);
        McpHandlerUtils::AddVerification(OutResult, Table);
        return true;
    }

    return false;
}

