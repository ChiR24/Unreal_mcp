#pragma once

#include "CoreMinimal.h"
#include "Foundation/Diagnostics/McpSlowPhase.h"

class FJsonObject;
class FProperty;
class UBlueprint;
class UBlueprintNodeSpawner;
class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;
class UFunction;
class UK2Node;

namespace McpBlueprintGraphHandlers
{
struct FActionContext;
}

// manage_blueprint read_graph_as_code: a Blueprint's event and function graphs as the S-expression text of Epic's 5.8
// Blueprint DSL (read_graph_dsl / write_graph_dsl), read here in C++ on every 5.x. Nodes are named by their action-menu
// id (Category|Title, whitespace removed); every statement ends in a comment naming its node (n and the first hex digits
// of its GUID, the same on every read), and the reply lists each node's GUID and every link, so nothing in the graph goes
// unsaid. Where Epic's reader drops a path that runs into a node already printed, this one writes (goto nX). The read
// changes nothing; write_graph_from_code (McpGraphCodeWrite.h) turns the same text back into nodes.
namespace McpGraphCode
{
// What a node does to the flow, from its class (titles and categories are localised text and change between versions).
enum class EKind : uint8
{
    Call,
    Return,
    Knot,
    Self,
    Branch,
    Switch,
    Select,
    ForLoop,
    ForLoopBreak,
    ForEach,
    ForEachBreak,
    While
};

// A pin on another node: its index among that node's visible pins of its direction.
struct FPinRef
{
    int32 Node = INDEX_NONE;
    int32 Pin = INDEX_NONE;
};

struct FPin
{
    FString Name;
    bool bExec = false;
    bool bBool = false;
    // A string, name or text: printed quoted.
    bool bText = false;
    // Still the value the node was made with, so a trailing argument can be left out.
    bool bAtDefault = false;
    // A call's target the Blueprint may leave unwired (IsSelfTarget).
    bool bSelfTarget = false;
    FString Value;
    TArray<FPinRef> Links;
};

struct FNode
{
    // Category|Title as Epic's reader writes it; a call's id is made the one its menu shows by ExpandTypeIds.
    FString TypeId;
    EKind Kind = EKind::Call;
    // n and the first hex digits of Guid (ShortenIds).
    FString Id;
    FString Guid;
    int32 Y = 0;
    // A cast (UK2Node_DynamicCast): its purity is not in its type id, and a bind writes one back as a step.
    bool bCast = false;
    // The function a Create Event binds (UK2Node_CreateDelegate), which no pin holds: printed as :Function "Name".
    FString Function;
    TArray<FPin> Ins;
    TArray<FPin> Outs;
};

struct FGraph
{
    FString Name;
    TArray<FNode> Nodes;
};

/** The graph's K2 nodes with their visible pins and links, read without changing anything. */
FGraph Snapshot(UEdGraph* Graph);

/** Each node's id: n and the fewest leading hex digits of its GUID (6 at least) that no other node read shares. */
void ShortenIds(TArray<FGraph>& Graphs);

/** The graphs read_graph_as_code reads when no graphName is given: every event graph, then every function (McpGraphCodeRead.cpp). */
TArray<UEdGraph*> ReadGraphs(const UBlueprint* Blueprint);

/** Each node's id by GUID, as read_graph_as_code gives it (ShortenIdsAsRead): the same whichever graphs a read takes. */
TMap<FString, FString> IdsAsRead(UEdGraph* Graph);

/** Gives each call node the id its graph's menu shows: its own when the menu has it, else the menu id ending in its
 *  title, as Epic's reader fills '|Name' ids (Reads[i] is Graphs[i]). */
void ExpandTypeIds(UBlueprint* Blueprint, const TArray<UEdGraph*>& Graphs, TArray<FGraph>& Reads);

/** The graph as text; OutPlaced gets the index of every node the text names, OutWarnings what could not be said. */
FString Decompile(const FGraph& Graph, TSet<int32>& OutPlaced, TArray<FString>& OutWarnings);

/** What runs from Start, and every value that flow reads, as node indexes of Read (McpGraphCodeWritePlan.cpp). */
TSet<int32> Reach(const FGraph& Read, int32 Start);

/** Epic's node type id: menu category and list title, whitespace removed (a custom event: AddEvent|Custom|Name). */
FString TypeIdOf(const UK2Node* Node);

/** The title of the menu entry that makes Node, where its own list title is another (McpGraphCodeMenuTitle.cpp). */
FString MenuTitleOf(const UK2Node* Node);

/** What the action menu lists a Blueprint's own functions and variables under: the Blueprint, but for a level's its world
 *  (McpGraphCodeMenuTitle.cpp). */
UObject* MenuOwner(UBlueprint* Blueprint);

/** A node the flow starts from: an exec output and no exec input (an event, a function entry). */
bool IsEntry(const FNode& Node);

/** A call's target (its self pin) that the Blueprint may leave unwired, the call then running on the Blueprint itself: of
 *  its own class, a class it derives from or an interface it implements. Unwired, the reader leaves it out and the writer
 *  gives it no positional argument, unless the call has one for every input (as the reader prints a target it keeps). */
bool IsSelfTarget(const UBlueprint* Blueprint, const UEdGraphPin* Pin);

/** The name an (event ...) or (fn ...) head gives an entry of this type id: an event's id past AddEvent|, else its title. */
FString EntryName(const FString& TypeId);

/** The entry name of the event in Graphs that Name names: the event whose entry name is Name, else the first whose function
 *  is Name (ReceiveHit for Collision|EventHit, as get_blueprint lists events), so an event goes by either name; empty when
 *  no event has that name (McpGraphCodeMenuTitle.cpp). */
FString EntryOfEventFunction(const TArray<UEdGraph*>& Graphs, const FString& Name);

/** Of Graphs those that hold the entry Name, by the rule KeepEntry keeps it by; all of them when none does, whose entries a
 *  refusal then names. A read of one event read every function of its Blueprint first (McpGraphCodeMenuTitle.cpp). */
TArray<UEdGraph*> GraphsHolding(const TArray<UEdGraph*>& Graphs, const FString& Name);

/** The name an (event or (fn head line of printed code gives its entry; empty for any other line (McpGraphCodeMenuTitle.cpp). */
FString HeadName(const FString& Line);

/** The forms of Text whose (event Name / (fn Name is one of Entries (a custom event's Custom|Name too, unless another head
 *  is named Name whole), each after its graph's comment line, and the ids their head lines name (the entry nodes); empty
 *  when no form is, OutNames then listing every entry there is (McpGraphCodeMenuTitle.cpp). A 543-node event graph read
 *  whole to see one custom event cost tens of thousands of characters. */
FString KeepEntry(const FString& Text, const TArray<FString>& Entries, TSet<FString>& OutHeads, TArray<FString>& OutNames);

// ---- The action menu (McpGraphCodeCatalog.cpp) ----
// The Blueprint action menu as Epic's list_available_nodes and create_node_from_name see it: each entry a spawner with
// the id its menu shows, Category|Title with spaces removed. Walking the action database can crash the editor: a
// spawner's UI spec is asked in a graph's context only after the filter passed it (a node that fits no graph of the
// Blueprint asserts while making its template), and never with an empty context (a variable's spawner reads the
// context's first Blueprint); a title without a graph comes from PrimeDefaultUiSpec, as the database primes.
// A read of the menu that changes nothing a call can undo: the engine builds its node template cache the first time a
// title or a filter needs a template node (a transient Blueprint of each kind and the template nodes in it). Recorded in
// the undo step of the call that asked, undoing that call (control_editor undo, rollback_agent, the refusal of a write
// that reached other content) put that Blueprint back half built, and the editor died making its next template node.
struct FMenuRead
{
    TGuardValue<ITransaction*> NotRecorded{GUndo, nullptr};
};

struct FMenuEntry
{
    UObject* Owner = nullptr;
    const UBlueprintNodeSpawner* Spawner = nullptr;
    FString Id;
};

/** Spawners whose default title (spaces removed, any case) is one of Titles (lower case), or that show none without a graph;
 *  with bPrefix, those whose title starts with one. Each has that title as its Id. */
TArray<FMenuEntry> MenuCandidates(const TSet<FString>& Titles, bool bPrefix = false);

/** Of Candidates, those this graph's menu offers with a title in Titles (with bPrefix, starting with one), each with the id
 *  the menu shows there. */
TArray<FMenuEntry> MenuEntries(UBlueprint* Blueprint, UEdGraph* Graph, const TArray<FMenuEntry>& Candidates, const TSet<FString>& Titles,
                               bool bPrefix = false);
/** Byte order of id, then of the owner's path: two reads or writes of one graph pick the same spawner. */
void SortMenuEntries(TArray<FMenuEntry>& Entries);

/** A menu category as an English editor shows it, whatever language this editor shows (Discovery/McpBPGraphMenuCategory.cpp). */
FString InvariantCategory(const FText& Category, const FString& OwnCategory);
/** The Category a function or variable declares for itself, and the one behind a call or variable node. */
FString MemberCategory(const UFunction* Function, const FProperty* Property);
FString MemberCategoryOf(const UEdGraphNode* Node);

/** The title part of a menu id (after its last |), without spaces and underscores, lower case, as Titles hold it. */
FString MenuTitleKey(const FString& MenuId);

/** Of Entries, the one whose id is TypeId (exact case first, then any case), else the only one in TypeId's category whose
 *  title differs from TypeId's in spaces, underscores or case alone; with bValue, an entry calling a function that gives a
 *  value goes before one that does not (IsValid is a macro with exec outputs and a pure function under one id). */
const FMenuEntry* FindMenuEntry(const TArray<FMenuEntry>& Entries, const FString& TypeId, bool bValue);

/** What a refusal of TypeId names, of the menu ids Ids: those with TypeId's title (spaces, underscores and case ignored),
 *  else those whose title starts with it (Sin: Sin(Radians), Sin(Degrees)); TypeId's category first, 8 at most. */
TArray<FString> PickOffered(const TArray<FString>& Ids, const FString& TypeId);

/** The member a menu entry's node calls or reads, and the one a placed node of Graph (by guid) calls or reads, as one key
 *  (authoritative owner class path:name); empty for neither. Tells apart entries of one title (a widget's own Setup, and
 *  Pose Search's). */
FString MenuEntryMember(const FMenuEntry& Entry);
FString NodeMember(const UEdGraph* Graph, const FString& Guid);

/** PickOffered over Entries, and when none of them has TypeId's title, over this graph's menu ids whose title starts with it. */
TArray<FString> OfferedIds(UBlueprint* Blueprint, UEdGraph* Graph, const TArray<FMenuEntry>& Entries, const FString& TypeId);

/** The node MenuId names in this graph's menu, made at At by its spawner (McpGraphCodeCatalog.cpp); null with OutError naming
 *  the ids OfferedIds finds. */
UEdGraphNode* CreateByMenuId(UBlueprint* Blueprint, UEdGraph* Graph, const FString& MenuId, const FVector2D& At, FString& OutError);

/** Graphs read as read_graph_as_code replies, into Result: code, graphs, nodes and links (not with bCodeOnly), nodeCount,
 *  linkCount, truncated and warnings. With Entries, only those events and functions (by the name their (event or (fn head
 *  gives) and what they run. Returns how many nodes no event or function reaches (not counted with Entries), INDEX_NONE
 *  when none of Entries is there, OutNames then listing every entry there is (McpGraphCodeRead.cpp). */
int32 ReadAsCode(UBlueprint* Blueprint, const TArray<UEdGraph*>& Graphs, const TArray<FString>& Entries, bool bCodeOnly,
                 FJsonObject& Result, TArray<FString>& OutNames);

/** False for any other sub-action. */
bool HandleReadGraphAsCode(const McpBlueprintGraphHandlers::FActionContext& Context);

/** manage_blueprint write_graph_from_code (McpGraphCodeWriteHandler.cpp); false for any other sub-action. */
bool HandleWriteGraphFromCode(const McpBlueprintGraphHandlers::FActionContext& Context);

/** create_node with menuId: the node by its action-menu id (McpGraphCodeCatalog.cpp); false when the payload has none. */
bool TryCreateMenuNode(McpBlueprintGraphHandlers::FActionContext& Context, float X, float Y);
} // namespace McpGraphCode
