#include "Domains/BlueprintGraph/Code/McpGraphCode.h"

#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "Algo/Transform.h"
#include "BlueprintActionDatabase.h"
#include "BlueprintActionFilter.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Variable.h"
#include "UObject/ObjectKey.h"
#include "UObject/UnrealType.h"

namespace McpGraphCode
{
namespace CatalogParts
{
// A spawner still naming a member of a class a recompile replaced: the filter ensures on one (an editor stall of many
// seconds) and the node it makes would call the old class. A skeleton made anew leaves its old functions without any class:
// the engine's spawner reads that class, and the editor was gone.
bool IsStale(FBlueprintActionInfo Info)
{
    const UFunction* Function = Info.GetAssociatedFunction();
    const FProperty* Property = Function ? nullptr : Info.GetAssociatedProperty();
    const UClass* Owner = Function ? Function->GetOwnerClass() : Property ? Property->GetOwnerClass() : nullptr;
    return (Function && !Owner) || (Owner && (Owner->HasAnyClassFlags(CLASS_NewerVersionExists) || Owner->GetOutermost() == GetTransientPackage()));
}

FString MemberKey(const UFunction* Function, const FProperty* Property)
{
    const UClass* Owner = Function ? Function->GetOwnerClass() : Property ? Property->GetOwnerClass() : nullptr;
    return Owner ? Owner->GetAuthoritativeClass()->GetPathName() + TEXT(":") + (Function ? Function->GetName() : Property->GetName()) : FString();
}

// A title key in Titles, or with bPrefix one that starts with a title there.
bool Wanted(const FString& Title, const TSet<FString>& Titles, bool bPrefix)
{
    if (!bPrefix)
    {
        return Titles.Contains(Title);
    }
    for (const FString& Each : Titles)
    {
        if (Title.StartsWith(Each, ESearchCase::CaseSensitive))
        {
            return true;
        }
    }
    return false;
}
} // namespace CatalogParts

TArray<FMenuEntry> MenuCandidates(const TSet<FString>& Titles, bool bPrefix)
{
    const FMcpSlowPhase Timed(TEXT("looking through the node menu"));
    const FMenuRead Reading;
    TArray<FMenuEntry> Candidates;
    if (Titles.Num() == 0)
    {
        return Candidates;
    }
    // The hash of each entry's title, kept from one look to the next: one known to have another title is passed over. The
    // engine makes an entry's title anew each time, over the whole menu 0.3 s of every graph read as code.
    static TMap<FObjectKey, uint32> Known;
    TSet<uint32> Hashes;
    Algo::Transform(Titles, Hashes, [](const FString& Title) { return GetTypeHash(Title); });
    int32 Seen = 0;
    for (auto It = FBlueprintActionDatabase::Get().GetAllActions().CreateConstIterator(); It; ++It)
    {
        UObject* Owner = It->Key.ResolveObjectPtr();
        for (const UBlueprintNodeSpawner* Spawner : It->Value)
        {
            ++Seen;
            const uint32* Hash = bPrefix ? nullptr : Known.Find(FObjectKey(Spawner));
            // A member of a class a recompile replaced is skipped: priming its title spawns a template node on the dead
            // class, and the engine dies there (UE 5.1: GetAuthoritativeClass, ClassGeneratedBy is null).
            if ((Hash && !Hashes.Contains(*Hash)) || !Owner || !Spawner || CatalogParts::IsStale(FBlueprintActionInfo(Owner, Spawner)))
            {
                continue;
            }
            const FString Title = McpPlainKey(Spawner->PrimeDefaultUiSpec().MenuName.BuildSourceString());
            if (!Title.IsEmpty()) Known.Add(FObjectKey(Spawner), GetTypeHash(Title));
            if (Title.IsEmpty() || CatalogParts::Wanted(Title, Titles, bPrefix))
            {
                Candidates.Add(FMenuEntry{Owner, Spawner, Title});
            }
        }
    }
    if (Known.Num() > 2 * Seen) Known.Reset(); // mostly entries of Blueprints compiled since, which are gone
    return Candidates;
}

TArray<FMenuEntry> MenuEntries(UBlueprint* Blueprint, UEdGraph* Graph, const TArray<FMenuEntry>& Candidates, const TSet<FString>& Titles, bool bPrefix)
{
    const FMenuRead Reading;
    FBlueprintActionFilter Filter;
    Filter.Context.Graphs.Add(Graph);
    Filter.Context.Blueprints.Add(Blueprint);
    TArray<FMenuEntry> Entries;
    for (const FMenuEntry& Candidate : Candidates)
    {
        FBlueprintActionInfo Info(Candidate.Owner, Candidate.Spawner);
        // One found for another graph's titles is passed over before the filter, which puts some thirty tests to each: a read
        // of a whole Blueprint asks for each of its graphs.
        if ((!Candidate.Id.IsEmpty() && !CatalogParts::Wanted(Candidate.Id, Titles, bPrefix)) || CatalogParts::IsStale(Info) || Filter.IsFiltered(Info))
        {
            continue;
        }
        const FBlueprintActionUiSpec Spec = Candidate.Spawner->GetUiSpec(Filter.Context, Info.GetBindings());
        const FString Title = Spec.MenuName.BuildSourceString().Replace(TEXT(" "), TEXT(""));
        if (CatalogParts::Wanted(McpPlainKey(Title), Titles, bPrefix))
        {
            const FString Own = MemberCategory(Info.GetAssociatedFunction(), Info.GetAssociatedProperty());
            Entries.Add(FMenuEntry{Candidate.Owner, Candidate.Spawner, InvariantCategory(Spec.Category, Own).Replace(TEXT(" "), TEXT("")) + TEXT("|") + Title});
        }
    }
    SortMenuEntries(Entries);
    return Entries;
}

const FMenuEntry* FindMenuEntry(const TArray<FMenuEntry>& Entries, const FString& TypeId, bool bValue)
{
    const auto GivesValue = [](const FMenuEntry& Entry)
    {
        const UFunction* Function = FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction();
        return Function && (Function->GetReturnProperty() || Function->HasAnyFunctionFlags(FUNC_HasOutParms));
    };
    for (const ESearchCase::Type Case : {ESearchCase::CaseSensitive, ESearchCase::IgnoreCase})
    {
        const FMenuEntry* First = nullptr;
        for (const FMenuEntry& Entry : Entries)
        {
            const bool bNamed = Entry.Id.Equals(TypeId, Case) && !CatalogParts::IsStale(FBlueprintActionInfo(Entry.Owner, Entry.Spawner));
            if (bNamed && (!bValue || GivesValue(Entry)))
            {
                return &Entry;
            }
            First = !First && bNamed ? &Entry : First;
        }
        if (First)
        {
            return First;
        }
    }
    int32 Bar = INDEX_NONE;
    const FString Category = TypeId.FindLastChar(TEXT('|'), Bar) ? TypeId.Left(Bar) : FString();
    const FMenuEntry* Only = nullptr;
    for (const FMenuEntry& Entry : Entries)
    {
        int32 EntryBar = INDEX_NONE;
        const bool bCategory = !Category.IsEmpty() && Entry.Id.FindLastChar(TEXT('|'), EntryBar) && Entry.Id.Left(EntryBar).Equals(Category, ESearchCase::IgnoreCase);
        if (!bCategory || MenuTitleKey(Entry.Id) != MenuTitleKey(TypeId))
        {
            continue;
        }
        if (Only && !Only->Id.Equals(Entry.Id, ESearchCase::CaseSensitive))
        {
            return nullptr; // two menu titles fit: neither is taken for the other
        }
        Only = Only ? Only : &Entry;
    }
    return Only;
}

FString MenuEntryMember(const FMenuEntry& Entry)
{
    FBlueprintActionInfo Info(Entry.Owner, Entry.Spawner);
    const UFunction* Function = Info.GetAssociatedFunction();
    return CatalogParts::MemberKey(Function, Function ? nullptr : Info.GetAssociatedProperty());
}

FString NodeMember(const UEdGraph* Graph, const FString& Guid)
{
    for (const UEdGraphNode* Each : Graph->Nodes)
    {
        const UK2Node_CallFunction* Call = Each && Each->NodeGuid.ToString() == Guid ? Cast<UK2Node_CallFunction>(Each) : nullptr;
        const UK2Node_Variable* Variable = Each && Each->NodeGuid.ToString() == Guid ? Cast<UK2Node_Variable>(Each) : nullptr;
        if (Call || Variable)
        {
            return CatalogParts::MemberKey(Call ? Call->GetTargetFunction() : nullptr, Variable ? Variable->GetPropertyForVariable() : nullptr);
        }
    }
    return FString();
}

TArray<FString> PickOffered(const TArray<FString>& Ids, const FString& TypeId)
{
    const FString Key = MenuTitleKey(TypeId);
    int32 Bar = INDEX_NONE;
    const FString Category = TypeId.FindLastChar(TEXT('|'), Bar) && Bar > 0 ? TypeId.Left(Bar + 1) : FString();
    TArray<FString> Same;
    TArray<FString> Starting;
    for (const FString& Id : Ids)
    {
        const FString Title = MenuTitleKey(Id);
        if (Title == Key)
        {
            Same.AddUnique(Id);
        }
        else if (!Key.IsEmpty() && Title.StartsWith(Key, ESearchCase::CaseSensitive))
        {
            Starting.AddUnique(Id);
        }
    }
    TArray<FString> Picked = Same.Num() > 0 ? Same : Starting;
    // A title its own category lacks (Utilities|Array|Contains, which Map and String have) also offers that category's
    // titles that start with it (Utilities|Array|ContainsItem): the other categories' exact titles hid it.
    const auto InCategory = [&Category](const FString& Id) { return !Category.IsEmpty() && Id.StartsWith(Category); };
    for (const FString& Id : Same.ContainsByPredicate(InCategory) ? TArray<FString>() : Starting)
    {
        if (InCategory(Id)) Picked.AddUnique(Id);
    }
    // TypeId's own category first; the order Ids came in stays within each part.
    Picked.StableSort([&Category](const FString& A, const FString& B)
                      { return !Category.IsEmpty() && A.StartsWith(Category) && !B.StartsWith(Category); });
    Picked.SetNum(FMath::Min(Picked.Num(), 8));
    return Picked;
}

// The titles the code names are all a write gathers, so a title no entry has (Math|Trig|Sin) has the menu searched again
// for the titles that start with it.
TArray<FString> OfferedIds(UBlueprint* Blueprint, UEdGraph* Graph, const TArray<FMenuEntry>& Entries, const FString& TypeId)
{
    const FString Key = MenuTitleKey(TypeId);
    TArray<FString> Ids;
    for (const FMenuEntry& Entry : Entries)
    {
        Ids.Add(Entry.Id);
    }
    // Searched again also when only other categories hold the title: the asked one may hold a longer one.
    int32 Bar = INDEX_NONE;
    const FString Category = TypeId.FindLastChar(TEXT('|'), Bar) && Bar > 0 ? TypeId.Left(Bar + 1) : FString();
    if (!Key.IsEmpty() && !Ids.ContainsByPredicate([&Key, &Category](const FString& Id) { return MenuTitleKey(Id) == Key && Id.StartsWith(Category); }))
    {
        const TSet<FString> Prefix = {Key};
        for (const FMenuEntry& Entry : MenuEntries(Blueprint, Graph, MenuCandidates(Prefix, true), Prefix, true))
        {
            Ids.Add(Entry.Id);
        }
    }
    return PickOffered(Ids, TypeId);
}

// Epic's create_node_from_name: the spawner whose menu entry in this graph is MenuId (FindMenuEntry), invoked at At.
// Several spawners showing one id: the first by owner path.
UEdGraphNode* CreateByMenuId(UBlueprint* Blueprint, UEdGraph* Graph, const FString& MenuId, const FVector2D& At, FString& OutError)
{
    const TSet<FString> Titles = {MenuTitleKey(MenuId)};
    const TArray<FMenuEntry> Entries = MenuEntries(Blueprint, Graph, MenuCandidates(Titles), Titles);
    const FMenuEntry* Found = FindMenuEntry(Entries, MenuId, false);
    if (!Found)
    {
        const TArray<FString> Offered = OfferedIds(Blueprint, Graph, Entries, MenuId);
        OutError = Offered.Num() > 0
            ? FString::Printf(TEXT("The menu of graph %s has no '%s'; it offers: %s."), *Graph->GetName(), *MenuId, *FString::Join(Offered, TEXT(", ")))
            : FString::Printf(TEXT("The menu of graph %s has no node titled '%s' (a menu id is Category|Title with spaces removed, as read_graph_as_code prints it)."),
                              *Graph->GetName(), *MenuId);
        return nullptr;
    }
    const FBlueprintActionInfo Info(Found->Owner, Found->Spawner);
    UEdGraphNode* Node = Found->Spawner->Invoke(Graph, Info.GetBindings(), At);
    if (!Node)
    {
        OutError = FString::Printf(TEXT("The menu entry '%s' made no node in graph %s."), *MenuId, *Graph->GetName());
    }
    return Node;
}

bool TryCreateMenuNode(McpBlueprintGraphHandlers::FActionContext& Context, float X, float Y)
{
    FString MenuId;
    if (!Context.Payload->TryGetStringField(TEXT("menuId"), MenuId) || MenuId.IsEmpty())
    {
        return false;
    }
    // A named custom event is no single menu entry ("Add Custom Event..."): AddEvent|Custom|Name makes one, as Epic's
    // create_node does.
    const FString CustomEvent = TEXT("AddEvent|Custom|");
    if (MenuId.StartsWith(CustomEvent, ESearchCase::CaseSensitive))
    {
        Context.Payload->SetStringField(TEXT("customEventName"), MenuId.Mid(CustomEvent.Len()));
        return McpBlueprintGraphHandlers::TryCreateCustomEventNode(Context, TEXT("CustomEvent"), X, Y);
    }
    FString Error;
    UEdGraphNode* Node = CreateByMenuId(Context.Blueprint, Context.TargetGraph, MenuId, FVector2D(X, Y), Error);
    if (!Node)
    {
        Context.SendError(Error, TEXT("MENU_ID_NOT_FOUND"));
        return true;
    }
    Context.FinishCreatedNode(Node, X, Y);
    return true;
}
} // namespace McpGraphCode
