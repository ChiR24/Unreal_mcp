// Copyright (c) 2025 EngineWire Contributors

#include "MCP/Execute/Results/McpResultTables.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

namespace McpResultTables
{
namespace
{
struct FHeld
{
    TSharedPtr<FTable> Table;
    double LastUsed = 0.0;
};

FCriticalSection& TablesMutex()
{
    static FCriticalSection Mutex;
    return Mutex;
}

TMap<FString, FHeld>& Held()
{
    static TMap<FString, FHeld> Tables;
    return Tables;
}

bool IsScalar(const TSharedPtr<FJsonValue>& Value)
{
    return Value.IsValid() && (Value->Type == EJson::String || Value->Type == EJson::Number || Value->Type == EJson::Boolean);
}

EColumnType TypeOf(const TSharedPtr<FJsonValue>& Value)
{
    switch (Value->Type)
    {
    case EJson::Number: return EColumnType::Number;
    case EJson::Boolean: return EColumnType::Bool;
    case EJson::String: return EColumnType::Text;
    case EJson::Array:
        for (const TSharedPtr<FJsonValue>& Element : Value->AsArray())
        {
            if (!IsScalar(Element))
            {
                return EColumnType::Object;
            }
        }
        return EColumnType::List;
    default: return EColumnType::Object;
    }
}

void Note(TArray<FColumn>& Columns, TMap<FString, int32>& Index, const FString& Name, const TSharedPtr<FJsonValue>& Value)
{
    if (!Value.IsValid() || Value->Type == EJson::Null || Value->Type == EJson::None)
    {
        return;
    }
    const EColumnType Type = TypeOf(Value);
    if (const int32* At = Index.Find(Name))
    {
        FColumn& Column = Columns[*At];
        ++Column.Present;
        if (Column.Type != Type)
        {
            // A number and a bool, or anything with text, read as text; a list or object beside a scalar as JSON.
            Column.bMixed = true;
            Column.Type = (Column.Type == EColumnType::Object || Type == EColumnType::Object || Column.Type == EColumnType::List ||
                           Type == EColumnType::List) ? EColumnType::Object : EColumnType::Text;
        }
        return;
    }
    Index.Add(Name, Columns.Num());
    FColumn& Column = Columns.AddDefaulted_GetRef();
    Column.Name = Name;
    Column.Type = Type;
    Column.Present = 1;
}

const TCHAR* TypeName(EColumnType Type)
{
    switch (Type)
    {
    case EColumnType::Number: return TEXT("number");
    case EColumnType::Bool: return TEXT("bool");
    case EColumnType::List: return TEXT("list");
    case EColumnType::Object: return TEXT("json");
    default: return TEXT("text");
    }
}

// Caller holds TablesMutex. Spare, the table just kept, is never the one to go.
void Evict(double Now, const FString& Spare = FString())
{
    TArray<FString> Order;
    int64 Chars = 0;
    for (auto It = Held().CreateIterator(); It; ++It)
    {
        if (Now - It->Value.LastUsed > KeepSeconds)
        {
            It.RemoveCurrent();
            continue;
        }
        Chars += It->Value.Table->Chars;
        Order.Add(It->Key);
    }
    Order.Sort([](const FString& A, const FString& B) { return Held()[A].LastUsed < Held()[B].LastUsed; });
    for (const FString& Oldest : Order)
    {
        if (Chars <= BudgetChars && Held().Num() <= MaxTables)
        {
            break;
        }
        if (Oldest == Spare)
        {
            continue;
        }
        Chars -= Held()[Oldest].Table->Chars;
        Held().Remove(Oldest);
    }
}
} // namespace

TArray<FColumn> SchemaOf(const TArray<TSharedPtr<FJsonValue>>& Rows)
{
    TArray<FColumn> Columns;
    TMap<FString, int32> Index;
    for (const TSharedPtr<FJsonValue>& Row : Rows)
    {
        if (!Row.IsValid() || Row->Type != EJson::Object)
        {
            Note(Columns, Index, TEXT("value"), Row);
            continue;
        }
        for (const auto& Pair : Row->AsObject()->Values)
        {
            const FString Key = McpJsonKey(Pair.Key);
            if (Pair.Value.IsValid() && Pair.Value->Type == EJson::Object)
            {
                for (const auto& Inner : Pair.Value->AsObject()->Values)
                {
                    Note(Columns, Index, Key + TEXT(".") + McpJsonKey(Inner.Key), Inner.Value);
                }
                continue;
            }
            Note(Columns, Index, Key, Pair.Value);
        }
    }
    return Columns;
}

TArray<TSharedPtr<FJsonValue>> SchemaJson(const TArray<FColumn>& Columns)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FColumn& Column : Columns)
    {
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("name"), Column.Name);
        Entry->SetStringField(TEXT("type"), TypeName(Column.Type));
        Entry->SetNumberField(TEXT("present"), Column.Present);
        Out.Add(MakeShared<FJsonValueObject>(Entry));
    }
    return Out;
}

bool Keep(const FString& Handle, const FString& Principal, const FString& CapabilityId, const FString& Field,
          const TSharedPtr<FJsonObject>& Call, const TArray<TSharedPtr<FJsonValue>>& Rows, int64 Chars,
          const TArray<FString>& Prefixes)
{
    // mcp-cap: reported (a list larger than the whole budget is not kept, and its page names no handle for it)
    if (Chars > BudgetChars)
    {
        return false; // making room for it would drop every other caller's tables first, and then it as well
    }
    TSharedPtr<FTable> Table = MakeShared<FTable>();
    Table->Handle = Handle;
    Table->Principal = Principal;
    Table->CapabilityId = CapabilityId;
    Table->Field = Field;
    Table->Call = Call;
    Table->Rows = Rows;
    Table->Columns = SchemaOf(Rows);
    Table->Prefixes = Prefixes;
    Table->Revisions = FMcpLiveStateRevisions::Get().SnapshotFor(Prefixes);
    Table->Made = FDateTime::UtcNow();
    Table->Chars = Chars;
    const double Now = FPlatformTime::Seconds();
    FScopeLock Lock(&TablesMutex());
    Held().Add(Handle, FHeld{Table, Now});
    Evict(Now, Handle);
    return true;
}

bool Holds(const FString& Handle)
{
    FScopeLock Lock(&TablesMutex());
    return Held().Contains(Handle);
}

TSharedPtr<const FTable> Find(const FString& Handle, const FString& Principal, FString& OutCode)
{
    const double Now = FPlatformTime::Seconds();
    FScopeLock Lock(&TablesMutex());
    Evict(Now);
    FHeld* Entry = Held().Find(Handle);
    if (!Entry)
    {
        OutCode = TEXT("RESULT_HANDLE_EXPIRED");
        return nullptr;
    }
    if (!Entry->Table->Principal.Equals(Principal, ESearchCase::CaseSensitive))
    {
        OutCode = TEXT("RESULT_HANDLE_FORBIDDEN");
        return nullptr;
    }
    Entry->LastUsed = Now;
    return Entry->Table;
}

TArray<FString> ChangedSince(const FTable& Table)
{
    const FMcpLiveStateRevisionSnapshot Now = FMcpLiveStateRevisions::Get().SnapshotFor(Table.Prefixes);
    TArray<FString> Out;
    const TPair<int64, int64> Pairs[] = {{Table.Revisions.Selection, Now.Selection}, {Table.Revisions.Level, Now.Level},
                                         {Table.Revisions.AssetRegistry, Now.AssetRegistry}, {Table.Revisions.Package, Now.Package}};
    const EMcpStateKind Kinds[] = {EMcpStateKind::Selection, EMcpStateKind::Level, EMcpStateKind::AssetRegistry, EMcpStateKind::Package};
    for (int32 Index = 0; Index < 4; ++Index)
    {
        if (Pairs[Index].Key != Pairs[Index].Value)
        {
            Out.Add(FMcpLiveStateRevisions::KeyFor(Kinds[Index]));
        }
    }
    return Out;
}

void Reset()
{
    FScopeLock Lock(&TablesMutex());
    Held().Reset();
}
} // namespace McpResultTables
