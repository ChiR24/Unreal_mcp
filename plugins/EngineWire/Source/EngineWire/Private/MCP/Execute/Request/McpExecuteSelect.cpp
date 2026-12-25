// options.select / options.omit (see the header): validated beside the other execute options, applied to the published
// data once its output contract has passed (McpNativeGatewayExecuteReceiptBuild.cpp).

#include "MCP/Execute/Request/McpExecuteSelect.h"
#include "MCP/Execute/Request/McpExecuteBudget.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "Dom/JsonValue.h"

namespace McpExecuteSelect
{
namespace
{
constexpr int32 McpSelectMaxPaths = 32;
constexpr int32 McpSelectMaxPathChars = 128;

// A trie of the paths of one option: a node a path ends at is a leaf, remembered by the path's index.
struct FPathNode
{
    TMap<FString, TSharedPtr<FPathNode>> Children;
    int32 Leaf = INDEX_NONE;
};

// "actors[].label" is ["actors", "label"]; empty when a segment is empty or names an element ([2], [Name=X]).
TArray<FString> Segments(const FString& Path)
{
    TArray<FString> Parts;
    Path.ParseIntoArray(Parts, TEXT("."), false);
    for (FString& Part : Parts)
    {
        Part.RemoveFromEnd(TEXT("[]"));
        if (Part.IsEmpty() || Part.Contains(TEXT("[")) || Part.Contains(TEXT("]")))
        {
            return {};
        }
    }
    return Parts;
}

TArray<FString> ReadPaths(const TSharedPtr<FJsonObject>& Options, const TCHAR* Key)
{
    TArray<FString> Paths;
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (Options.IsValid() && Options->TryGetArrayField(Key, Values) && Values)
    {
        for (const TSharedPtr<FJsonValue>& Value : *Values)
        {
            Paths.Add(Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString());
        }
    }
    return Paths;
}

// Each path once, in its plain dotted form (actors[].label is actors.label), so two spellings share one leaf. A field the
// contract does not declare stands under details: named alone it is found there, as a script finds it (exportedText of an
// export was picked as its contract names it, and came back as nothing).
TArray<FString> UniquePaths(const TSharedPtr<FJsonObject>& Options, const TCHAR* Key, const TSharedPtr<FJsonObject>& Data)
{
    TArray<FString> Unique;
    const TSharedPtr<FJsonObject>* Details = nullptr;
    const bool bFolds = Data->TryGetObjectField(TEXT("details"), Details);
    for (const FString& Path : ReadPaths(Options, Key))
    {
        TArray<FString> Parts = Segments(Path);
        if (bFolds && Parts.Num() > 0 && !Data->HasField(Parts[0]) && (*Details)->HasField(Parts[0])) Parts.Insert(TEXT("details"), 0);
        Unique.AddUnique(FString::Join(Parts, TEXT(".")));
    }
    return Unique;
}

TSharedPtr<FPathNode> BuildTrie(const TArray<FString>& Paths)
{
    TSharedPtr<FPathNode> Root = MakeShared<FPathNode>();
    for (int32 Index = 0; Index < Paths.Num(); ++Index)
    {
        TSharedPtr<FPathNode> At = Root;
        for (const FString& Part : Segments(Paths[Index]))
        {
            TSharedPtr<FPathNode>& Next = At->Children.FindOrAdd(Part);
            if (!Next.IsValid()) Next = MakeShared<FPathNode>();
            At = Next;
        }
        At->Leaf = Index;
    }
    return Root;
}

// Every path below Node is met. An empty list has no row to lack a field: it is the answer, and nothing to warn of.
void MatchAll(const FPathNode& Node, TSet<int32>& Matched)
{
    if (Node.Leaf != INDEX_NONE) Matched.Add(Node.Leaf);
    for (const TPair<FString, TSharedPtr<FPathNode>>& Child : Node.Children) MatchAll(*Child.Value, Matched);
}

// The value cut down to the node's paths, or null when none of them is in it; an item of a list keeps its place as an
// empty object. Leaves are shared, never copied: nothing below them is changed.
TSharedPtr<FJsonValue> Pick(const TSharedPtr<FJsonValue>& Value, const FPathNode& Node, TSet<int32>& Matched)
{
    if (Node.Leaf != INDEX_NONE)
    {
        Matched.Add(Node.Leaf);
        return Value;
    }
    if (Value.IsValid() && Value->Type == EJson::Array)
    {
        if (Value->AsArray().Num() == 0)
        {
            MatchAll(Node, Matched);
            return Value;
        }
        TArray<TSharedPtr<FJsonValue>> Items;
        bool bAny = false;
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            TSharedPtr<FJsonValue> Kept = Pick(Item, Node, Matched);
            bAny |= Kept.IsValid();
            if (!Kept.IsValid()) Kept = MakeShared<FJsonValueObject>(MakeShared<FJsonObject>());
            Items.Add(Kept);
        }
        if (!bAny) return nullptr;
        return MakeShared<FJsonValueArray>(Items);
    }
    if (!Value.IsValid() || Value->Type != EJson::Object)
    {
        return nullptr;
    }
    const TSharedPtr<FJsonObject> Source = Value->AsObject();
    TSharedPtr<FJsonObject> Kept = MakeShared<FJsonObject>();
    for (const TPair<FString, TSharedPtr<FPathNode>>& Child : Node.Children)
    {
        if (const TSharedPtr<FJsonValue>* Field = Source->Values.Find(*Child.Key))
        {
            if (const TSharedPtr<FJsonValue> Picked = Pick(*Field, *Child.Value, Matched))
            {
                Kept->SetField(Child.Key, Picked);
            }
        }
    }
    if (Kept->Values.Num() == 0) return nullptr;
    return MakeShared<FJsonValueObject>(Kept);
}

// The value without the node's paths; every object and list on the way is a copy, so the original keeps its fields.
TSharedPtr<FJsonValue> Prune(const TSharedPtr<FJsonValue>& Value, const FPathNode& Node, TSet<int32>& Matched)
{
    if (Value.IsValid() && Value->Type == EJson::Array)
    {
        if (Value->AsArray().Num() == 0) MatchAll(Node, Matched);
        TArray<TSharedPtr<FJsonValue>> Items;
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            Items.Add(Prune(Item, Node, Matched));
        }
        return MakeShared<FJsonValueArray>(Items);
    }
    if (!Value.IsValid() || Value->Type != EJson::Object)
    {
        return Value;
    }
    TSharedPtr<FJsonObject> Copy = MakeShared<FJsonObject>();
    Copy->Values = Value->AsObject()->Values;
    for (const TPair<FString, TSharedPtr<FPathNode>>& Child : Node.Children)
    {
        const TSharedPtr<FJsonValue>* Field = Copy->Values.Find(*Child.Key);
        if (!Field)
        {
            continue;
        }
        if (Child.Value->Leaf != INDEX_NONE)
        {
            Matched.Add(Child.Value->Leaf);
            Copy->RemoveField(Child.Key);
        }
        else
        {
            const TSharedPtr<FJsonValue> Pruned = Prune(*Field, *Child.Value, Matched);
            Copy->SetField(Child.Key, Pruned);
        }
    }
    return MakeShared<FJsonValueObject>(Copy);
}

// Data: what the paths were read against, so a path that matched nothing can say which fields are there instead.
void WarnUnmatched(const TCHAR* Key, const TArray<FString>& Paths, const TSet<int32>& Matched, const TSharedPtr<FJsonObject>& Data,
                   const TSharedPtr<FJsonObject>& Schema, TArray<FString>& OutWarnings)
{
    for (int32 Index = 0; Index < Paths.Num(); ++Index)
    {
        const bool bDeclared = Declares(Schema, Paths[Index]);
        // What omit names and this reply has not is left out all the same.
        if (!Matched.Contains(Index) && (!bDeclared || (Matched.Num() == 0 && FCString::Strcmp(Key, TEXT("select")) == 0)))
        {
            OutWarnings.AddUnique(bDeclared ? FString::Printf(TEXT("options.%s path '%s' is a field that comes only when it applies: this reply has none."), Key, *Paths[Index])
                : FString::Printf(TEXT("options.%s path '%s' matched nothing in the reply's data.%s"), Key, *Paths[Index], *FieldsAt(Data, Paths[Index])));
        }
    }
}
} // namespace

bool Validate(const TSharedPtr<FJsonObject>& Options, FMcpSemanticError& OutError)
{
    for (const TCHAR* Key : {TEXT("select"), TEXT("omit")})
    {
        const TSharedPtr<FJsonValue> Value = Options.IsValid() ? Options->TryGetField(Key) : nullptr;
        if (!Value.IsValid())
        {
            continue;
        }
        const FString Pointer = FString(TEXT("/options/")) + Key;
        if (Value->Type != EJson::Array || Value->AsArray().Num() < 1 || Value->AsArray().Num() > McpSelectMaxPaths)
        {
            OutError = McpValidationError(TEXT("INVALID_OPTIONS"), FString::Printf(
                TEXT("options.%s must be an array of 1-%d paths, such as [\"actors.label\"]."), Key, McpSelectMaxPaths), Pointer);
            return false;
        }
        const TArray<FString> Paths = ReadPaths(Options, Key);
        for (int32 Index = 0; Index < Paths.Num(); ++Index)
        {
            if (Paths[Index].Len() > McpSelectMaxPathChars || Segments(Paths[Index]).Num() == 0)
            {
                OutError = McpValidationError(TEXT("INVALID_OPTIONS"), FString::Printf(
                    TEXT("options.%s[%d] is not a path: dotted field names of up to %d characters, crossing lists (actors.label or actors[].label), no element index."),
                    Key, Index, McpSelectMaxPathChars), FString::Printf(TEXT("%s/%d"), *Pointer, Index));
                return false;
            }
        }
    }
    return true;
}

bool Wants(const TSharedPtr<FJsonObject>& Options)
{
    // maxReplyChars rides the same options to the receipt (McpExecuteBudget).
    return Options.IsValid() &&
        (Options->HasField(TEXT("select")) || Options->HasField(TEXT("omit")) || Options->HasField(TEXT("maxReplyChars")) || Options->HasField(TEXT("verify")));
}

FString FingerprintPart(const TSharedPtr<FJsonObject>& Options)
{
    FString Part;
    if (const int32 Budget = McpExecuteBudget::Of(Options))
    {
        Part += FString::Printf(TEXT(" maxReplyChars:%d"), Budget);
    }
    for (const TCHAR* Key : {TEXT("select"), TEXT("omit")})
    {
        for (const FString& Path : ReadPaths(Options, Key))
        {
            Part += FString::Printf(TEXT(" %s%d:%s"), Key, Path.Len(), *Path);
        }
    }
    return Part;
}

TSharedPtr<FJsonObject> Apply(const TSharedPtr<FJsonObject>& Options, const TSharedPtr<FJsonObject>& Data, TArray<FString>& OutWarnings,
                              const TSharedPtr<FJsonObject>& OutputSchema)
{
    if (!Data.IsValid())
    {
        return Data;
    }
    TSharedPtr<FJsonValue> Shaped = MakeShared<FJsonValueObject>(Data);
    const TArray<FString> Selected = UniquePaths(Options, TEXT("select"), Data);
    if (Selected.Num() > 0)
    {
        TSet<int32> Matched;
        Shaped = Pick(Shaped, *BuildTrie(Selected), Matched);
        if (!Shaped.IsValid()) Shaped = MakeShared<FJsonValueObject>(MakeShared<FJsonObject>());
        KeepPicture(Data, Shaped->AsObject()); // before omit, which is how a caller leaves a picture out
        WarnUnmatched(TEXT("select"), Selected, Matched, Data, OutputSchema, OutWarnings);
    }
    const TArray<FString> Omitted = UniquePaths(Options, TEXT("omit"), Shaped->AsObject());
    if (Omitted.Num() > 0)
    {
        TSet<int32> Matched;
        const TSharedPtr<FJsonObject> Before = Shaped->AsObject(); // what omit read: the data, or what select left of it
        Shaped = Prune(Shaped, *BuildTrie(Omitted), Matched);
        WarnUnmatched(TEXT("omit"), Omitted, Matched, Before, OutputSchema, OutWarnings);
    }
    const TSharedPtr<FJsonObject> Out = Shaped->AsObject();
    KeepUndo(Data, Out);
    return Out;
}
} // namespace McpExecuteSelect
