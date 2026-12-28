#pragma once

#include "Domains/BlueprintGraph/Code/McpGraphCode.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"

class FJsonValue;
class UEdGraphPin;

// The writer behind write_graph_from_code: a port of Transpiler in Epic's blueprint_dsl.py (UE 5.8), making live nodes
// through the action menu (McpGraphCodeCatalog.cpp) as Epic's create_node does, so each step reads the pins the node
// really has (a wildcard taking a MakeLiteral, a switch growing case pins). Nodes in McpGraphCodeWriteNodes.cpp,
// literals and typed operators in McpGraphCodeWriteValues.cpp, expressions and a pin's value in McpGraphCodeWriteExpr.cpp
// and McpGraphCodeWriteOps.cpp, a Select and delegates as values (an event, a Create Event) in
// McpGraphCodeWriteFedValues.cpp, statements in McpGraphCodeWriteStmts.cpp and McpGraphCodeWriteFlow.cpp, which graph
// and entry each form goes to in McpGraphCodeWritePlan.cpp, a form's entry and body in McpGraphCodeWriteForm.cpp, the
// request in McpGraphCodeWriteHandler.cpp what its edits make of the code there is in Edits/McpGraphCodeEdits.cpp, and which
// graph a form goes to, a new function made for it, in Edits/McpGraphCodeRoute.cpp. A step that fails sets Error (with its line) and the caller puts the
// Blueprint back.
namespace McpBlueprintBehaviour
{
struct FSnapshot;
}

namespace McpTextEdits { struct FPiece; }

namespace McpGraphCode
{
namespace Write
{
// Names bound in a scope: event and function parameters, binds, loop variables, continuation outputs.
using FBindings = TMap<FString, UEdGraphPin*>;

// Where the exec flow stands: the exec outputs the next statement is wired from, and a breakable loop's Break input.
struct FFlow
{
    TArray<UEdGraphPin*> Pending;
    UEdGraphPin* BreakPin = nullptr;
    // The ends of a switch's cases, those not written too: what follows goes on from them. bInCases: a side of the (if) just
    // written ended in another node with (:Pin ...) cases, whose flow goes on inside them alone.
    TArray<UEdGraphPin*> Cases;
    bool bInCases = false;
};

class FTranspiler
{
public:
    /** InCandidates (MenuCandidates of InTitles) loses the Blueprint's own members: FollowMenu reads those from the engine. */
    FTranspiler(UBlueprint* InBlueprint, UEdGraph* InGraph, TArray<FMenuEntry>& InCandidates, const TSet<FString>& InTitles)
        : Blueprint(InBlueprint), Graph(InGraph), Candidates(InCandidates), Titles(InTitles)
    {
        FollowMenu();
    }

    /** The entry a form names: Existing, else a new event from the menu; null with Error. */
    UEdGraphNode* Entry(const FSExpr& Form, UEdGraphNode* Existing);
    /** The form's statements as the entry's new body, wired from its exec output once that is cut; false with Error. */
    bool Body(const FSExpr& Form, UEdGraphNode* Entry);
    /** Wires each (goto id) to the node the id names (a statement of this code, else a node the graph keeps), once every
     *  form of the graph ran; false with Error. */
    bool ResolveGotos();

    FString Error;
    // Every node made or kept, with the line of the statement that made it.
    TMap<UEdGraphNode*, int32> Made;
    // Old-body nodes a statement whose ; nID comment names one may keep (BuildForms fills it), and those it kept.
    TSet<UEdGraphNode*> Reusable;
    TSet<UEdGraphNode*> Kept;
    // "Math|Interpolation|Lerp is Math|Float|Lerp": the ids whose category the code guessed (FiledElsewhere), form by form.
    TArray<FString> TakenAs;

private:
    const FMcpSlowPhase WholeWrite{TEXT("making the nodes of the code"), 0.1};
    /** Menu as the graph offers it now: taken anew once the engine lists other actions for the Blueprint
     *  (McpGraphCodeLoadNamed.cpp). */
    void FollowMenu();

    UBlueprint* Blueprint;
    UEdGraph* Graph;
    TArray<FMenuEntry>& Candidates;
    const TSet<FString>& Titles;
    TArray<FMenuEntry> Menu;
    bool bMenuTaken = false;
    // The first action listed for the Blueprint when Menu was taken: every new listing makes other ones (a key, since an
    // address may be used again).
    FObjectKey FirstOwn;
    int32 Line = 0;
    // The value a statement (bind name value) gives its name: a cast there runs as a step, as the reader prints one.
    const FSExpr* BoundValue = nullptr;
    // The node a tagged statement wired into the flow first (the tag of the statement under way waits in TagForExec),
    // and the gotos waiting for one.
    TMap<FString, UEdGraphNode*> Tagged;
    FString TagForExec;
    // The same tag for Create: the statement's first node of the tagged node's kind keeps that node (Reuse).
    FString StatementTag;
    struct FGoto
    {
        TArray<UEdGraphPin*> From;
        FString Tag;
        FString Pin;
        int32 Line = 0;
    };
    TArray<FGoto> Gotos;
    TSet<const UEdGraphPin*> CasePins; // the exec outputs a (:Case ...) body was written from (FreeCase)
    // The literal options of a Select whose options are literals only: they wait until its result is wired, so a
    // typed pin types it first (an enum's value, a colour), and are set then (SetWaitingLiterals).
    TMap<UEdGraphNode*, TArray<TPair<UEdGraphPin*, FSExpr>>> WaitingLiterals;

    // McpGraphCodeWriteNodes.cpp
    bool Fail(const FString& Message);
    /** The Reusable node StatementTag names when it is of TypeId's kind, else null (Edits/McpGraphCodeReuse.cpp). */
    UEdGraphNode* ReusableOf(const FString& TypeId) const;
    /** ReusableOf(TypeId), or a Reusable formula of the same text: its links cut and its inputs reset to their defaults, so the statement
     *  wires it afresh. */
    UEdGraphNode* Reuse(const FString& TypeId);
    /** bValue: the node gives a value, so a menu entry calling a function with a result goes first (FindMenuEntry). */
    // First: the pin the first positional argument comes from, when known; among menu entries sharing TypeId it picks the
    // one that takes that object (McpGraphCodeWriteNodes.cpp, ByFirstArgument).
    UEdGraphNode* Create(const FString& TypeId, bool bValue = false, const UEdGraphPin* First = nullptr);
    bool Connect(UEdGraphPin* Out, UEdGraphPin* In);
    // A literal as a pin's value, refused when the pin cannot hold it (McpGraphCodeWriteOps.cpp), and a Make Literal node for
    // a pin with no type yet (McpGraphCodeWriteValues.cpp).
    bool SetValue(UEdGraphPin* Pin, const FString& Value);
    UEdGraphPin* MakeLiteral(const FSExpr& Value);
    // A call's argument: its :Pin name (empty when positional), its value, and the pin its expression made beforehand.
    struct FArg
    {
        FString Pin;
        const FSExpr* Value = nullptr;
        UEdGraphPin* Pre = nullptr;
    };
    // Args into Node's data inputs, read again for each (a class set adds its expose-on-spawn pins); false with Error.
    bool Fill(UEdGraphNode* Node, const FString& TypeId, TArray<FArg> Args, const FBindings& Bindings, FFlow& Flow);
    bool WireExec(UEdGraphNode* Node, FFlow& Flow);
    bool WireArg(const FSExpr& Value, UEdGraphPin* Pin, const FBindings& Bindings, FFlow& Flow);
    bool WireWithPre(const FSExpr& Value, UEdGraphPin* Pin, UEdGraphPin* Pre, const FBindings& Bindings, FFlow& Flow);
    // Menu/McpGraphCodeOffered.cpp: a bound name's pin or the getter of an own variable, and that variable; null for neither.
    UEdGraphPin* Bound(const FString& Name, const FBindings& Bindings);
    const FProperty* OwnMember(const FString& Name) const;
    // The bound name that Name means: itself, or the one that differs by its underscores alone; empty for none, or an own variable.
    FString MeantName(const FString& Name, const FBindings& Bindings) const;
    /** The type an operand brings: the pin it comes from (Pre, or the name it binds), an own variable's, else its literal's kind. */
    FEdGraphPinType OperandType(const FSExpr& Value, const UEdGraphPin* Pre, const FBindings& Bindings) const;

    // McpGraphCodeWriteExpr.cpp, McpGraphCodeWriteOps.cpp and Values/McpGraphCodeParts.cpp; Select and what feeds an input's type or
    // signature in McpGraphCodeWriteFedValues.cpp
    bool Expr(const FSExpr& Value, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out);
    UEdGraphNode* CallNode(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, const TArray<FString>& BindNames, bool bValue = false);
    bool BinOp(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out);
    bool Component(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out);
    bool Negate(const FSExpr& Value, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out);
    bool Select(const FSExpr& Call, const FBindings& Bindings, FFlow& Flow, UEdGraphPin*& Out);
    /** Sets the literals a Select waits with (every waiting Select's when Node is null), and those of the Selects waiting
     *  as its options; false with Error. */
    bool SetWaitingLiterals(UEdGraphNode* Node);
    // (AddEvent|...) as a value, its event's delegate; a Create Event's :Function "Name"
    // taken out of Args and checked against what the Blueprint can bind (NAME_None for another node or none given).
    bool EventValue(const FString& TypeId, UEdGraphPin*& Out);
    bool TakeFunction(UEdGraphNode* Node, const FString& TypeId, TArray<FArg>& Args, FName& OutFunction);

    // McpGraphCodeWriteStmts.cpp
    bool Stmts(const TArray<FSExpr>& Body, int32 From, FBindings Bindings, FFlow& Flow);
    /** Form's body from Start, wired from Entry's exec output, or one (:Pin ...) case per named output (McpGraphCodeWriteStmts.cpp). */
    bool EntryBody(UEdGraphNode* Entry, const FSExpr& Form, int32 Start, const FBindings& Bindings);
    /** False with Error when a (:Case ...) before this one took Exec: the second body cut the first one loose without a word. */
    bool FreeCase(const UEdGraphPin* Exec);
    bool Stmt(const FSExpr& Stmt, FBindings& Bindings, FFlow& Flow);
    bool Bind(const FSExpr& Stmt, FBindings& Bindings, FFlow& Flow);
    bool Return(const FSExpr& Stmt, const FBindings& Bindings, FFlow& Flow);
    bool If(const FSExpr& Stmt, const FBindings& Bindings, FFlow& Flow);
    bool For(const FSExpr& Stmt, const FBindings& Bindings, FFlow& Flow);
    bool LoopBody(UEdGraphNode* Loop, const FString& Var, UEdGraphPin* VarPin, const FSExpr& Stmt, int32 BodyFrom, const FBindings& Bindings, FFlow& Flow);
    bool While(const FSExpr& Stmt, const FBindings& Bindings, FFlow& Flow);
    bool Switch(const FSExpr& Stmt, const FBindings& Bindings, FFlow& Flow);
};

/** The visible data pins of a node: inputs, or outputs but its OutputDelegate (Epic's _data_ins / _data_outs). */
TArray<UEdGraphPin*> DataPins(UEdGraphNode* Node, bool bInputs);
/** A visible data pin of a node by name, or null. */
UEdGraphPin* DataPin(UEdGraphNode* Node, bool bInput, const TCHAR* Name);
/** A Select's option pin, its index aside (McpGraphCodeWriteFedValues.cpp). */
bool IsSelectOption(const UEdGraphPin* Pin);
/** The event node of one of Blueprint's components or widgets, by the id the reader prints for it
 *  (AddEvent|OnClicked(PlayButton)): the one the Blueprint has, on any page, else a new one in Graph. The menu offers it only
 *  while that component is selected. Null when TypeId names none (McpGraphCodeWriteFedValues.cpp). */
UEdGraphNode* ComponentEvent(UBlueprint* Blueprint, UEdGraph* Graph, const FString& TypeId);
/** The math library function the reader's id names (Utilities|Name|NotEqual(Name), Math|Vector|vector*float), null when it
 *  names none, and a call of it: the menu shows a typed operator only as the one that stands for all its types
 *  (McpGraphCodeWriteFedValues.cpp). */
const UFunction* MathFunctionOf(const FString& TypeId);
UEdGraphNode* MathFunction(UEdGraph* Graph, const FString& TypeId);
/** The other ways an id may stand on the menu that mean the same node; none for a formula (Menu/McpGraphCodeOffered.cpp). */
TArray<FString> Respelt(const FString& TypeId);
/** The class of the object a pin gives, the Blueprint's own for self; null when it gives none (Menu/McpGraphCodeOffered.cpp). */
const UClass* GivenClass(const UEdGraphPin* Pin);
/** The id of the only node of Menu a TypeId that names none can mean: told another way (Respelt), a member of that title of the object
 *  First gives, or that title under another category; empty when no node or more than one has it (Menu/McpGraphCodeOffered.cpp). */
FString FiledElsewhere(const TArray<FMenuEntry>& Menu, const FString& TypeId, const UEdGraphPin* First = nullptr);
/** The node of the only title of TypeId's category that is it with a bracket after it, OutTaken its id; else null, OutWhy
 *  naming what the menu offers (Menu/McpGraphCodeOffered.cpp). */
UEdGraphNode* MakeOffered(UBlueprint* Blueprint, UEdGraph* Graph, const TArray<FMenuEntry>& Menu, const FString& TypeId, FString& OutTaken, FString& OutWhy);
/** The node of a |formula; null when it is none or does not parse (McpGraphCodeLoadNamed.cpp). */
UEdGraphNode* MathExpression(UEdGraph* Graph, const FString& Formula);
/** A Create Event bound to Function once its inputs are wired; and its delegate, null for another node (McpGraphCodeWriteFedValues.cpp). */
void BindFunction(UEdGraphNode* Node, FName Function);
UEdGraphPin* CreatedDelegate(UEdGraphNode* Node);
/** A node's exec output by name, or its first exec input when Name is empty. */
UEdGraphPin* ExecPin(UEdGraphNode* Node, bool bInput, const FString& Name);
/** A list headed by the symbol Word (McpGraphCodeWriteStmts.cpp). */
bool IsHead(const FSExpr& Form, const TCHAR* Word);
/** The node type id of an operator symbol (+, ==, and...), or null (McpGraphCodeWriteExpr.cpp). */
const TCHAR* OperatorTypeId(const FString& Symbol);
// ---- McpGraphCodeWriteValues.cpp ----
/** Epic's _format_literal: a pin default as Blueprint stores it. */
FString LiteralText(const FSExpr& Value);
/** The node an operator makes for operands of these pin categories: % is the modulo of their type (no promotable modulo
 *  exists), == and != on text the string compare (the promotable Equal takes no string); others OperatorTypeId. */
FString TypedOperator(const FString& Op, FName A, FName B);
void OperatorHeadsToForms(TArray<FSExpr>& Exprs);
/** One more exec output: the case Name on a switch on string or name, the next case on another switch, the next output
 *  on a sequence; false when the node takes none. */
bool AddPin(UEdGraphNode* Node, const FString& Name);
/** The most exec outputs GrownExecPin adds to reach one. */
constexpr int32 MaxGrownPins = 64;
/** Node's exec output Name, the node grown (AddPin, MaxGrownPins times at most) until it has one; null when it never does. */
UEdGraphPin* GrownExecPin(UEdGraphNode* Node, const FString& Name);

// ---- Edits/McpGraphCodeEdits.cpp ----
/** Edit (what is found, what replaces it) with the id behind a line kept by the statement it stands for (Edits/McpGraphCodeKeepIds.cpp). */
void KeepIds(const TArray<McpTextEdits::FPiece>& Forms, TPair<FString, FString>& Edit);
/** Text (as read_graph_as_code prints it) with each find of Edits, which must stand in one of its events and functions
 *  exactly once, replaced by its value, one after the other: OutCode is the forms that changed. False with OutError and
 *  OutErrorCode (EDIT_NOT_FOUND, EDIT_AMBIGUOUS). OutTaken: the numbered names of an older read, and what they are now. */
bool EditForms(const FString& Text, const TArray<TPair<FString, FString>>& Edits, FString& OutCode, FString& OutError, FString& OutErrorCode, TArray<FString>& OutTaken);
/** The code a write_graph_from_code request writes: its code, or what its edits make of the code the Blueprint has. */
bool CodeToWrite(const McpBlueprintGraphHandlers::FActionContext& Context, FString& OutCode, FString& OutError, FString& OutErrorCode, TArray<FString>& OutTaken);
/** False with OutError and OutErrorCode when a text of the parsed code names what is outside the caller's paths. */
bool InsideCallersPaths(const TArray<FSExpr>& Forms, FString& OutError, FString& OutErrorCode);

// ---- Edits/McpGraphCodeRoute.cpp ----
struct FGraphPlan;
/** Makes each function an (fn) form names and the Blueprint lacks, with the inputs its head types, (fn Crack (To:Float) ...),
 *  and takes the types out of Forms. Before is taken first when there is one to make: a refusal later in the write goes back
 *  to it. False with OutError and OutErrorCode (an input with no type, a body that returns a value, add_function's own). */
bool MakeFunctions(const McpBlueprintGraphHandlers::FActionContext& Context, TArray<FSExpr>& Forms, TOptional<McpBlueprintBehaviour::FSnapshot>& Before,
                   FString& OutError, FString& OutErrorCode);
/** What a write of Code is refused for by its text alone, or for a function the Blueprint (one that is loaded) lacks and the code
 *  cannot make, with OutErrorCode; else empty. A script is told so before its first step: told where it got to the write, it
 *  had all before it undone. Earlier: the words of the steps before it, one of which may make that function. */
FString RefusedAsWritten(const FString& Code, const FString& BlueprintPath, const FString& Earlier, FString& OutErrorCode);
/** The graph each form goes to: an (event) to graphName's event graph (the first by default), an (fn) to its function. */
bool RouteForms(const McpBlueprintGraphHandlers::FActionContext& Context, const TArray<FSExpr>& Forms, TArray<FGraphPlan>& Plans, FString& OutError,
                FString& OutErrorCode);

// ---- McpGraphCodeWritePlan.cpp ----
/** Empty when Form is (event Name ...) or (fn Name (params) ...), else why not with its line; the rest take checked forms. */
FString CheckForm(const FSExpr& Form);
/** The name a form's head gives its entry (AddEvent| removed), and where its statements start past its parameters. */
FString FormName(const FSExpr& Form);
int32 BodyStart(const FSExpr& Form);
/** The function an (fn Name ...) head names: by the name the reader prints for its entry, else by graph name. */
UEdGraph* FindFunction(UBlueprint* Blueprint, const FString& Name);
/** The menu titles (lower case, as MenuEntries takes them) the forms name, and those of the nodes the writer makes itself. */
TSet<FString> CodeTitles(const TArray<FSExpr>& Forms);

/** A graph's share of a write: its forms, the entry each names (null: one is made, which BuildForms puts there), and the
 *  old body the write removes, which is what the rewritten entries reach (their flow and the values it reads) less what
 *  any other entry reaches. */
struct FGraphPlan
{
    UEdGraph* Graph = nullptr;
    TArray<int32> Forms;
    TArray<UEdGraphNode*> Entries;
    TArray<UEdGraphNode*> Old;
    // Each Old node's id as read_graph_as_code prints it, for the nodes a refused write would have removed; none for a greyed-out one.
    TMap<const UEdGraphNode*, FString> OldIds;
    // Old-body nodes the code kept, by their ids or as formulas of the same text (BuildForms takes them out of Old).
    int32 Kept = 0;
    bool bMade = false; // a function this write made
};
/** Fills Entries and Old for Plan.Forms of Forms; false with OutError when two forms name one entry. */
bool PlanGraph(const TArray<FSExpr>& Forms, FGraphPlan& Plan, FString& OutError);

/** The entries the plans wrote, read back into Result as read_graph_as_code reads them by entry: code, nodes and links (not
 *  with bCodeOnly) and their counts (McpGraphCodeRead.cpp). */
void ReadBack(UBlueprint* Blueprint, const TArray<FGraphPlan>& Plans, bool bCodeOnly, FJsonObject& Result);

/** A row per statement node the plans would remove (Old after BuildForms, less the value nodes and return nodes the
 *  code makes again): id, nodeId and title (McpGraphCodeWritePlan.cpp). */
TArray<TSharedPtr<FJsonValue>> RemovalRows(const TArray<FGraphPlan>& Plans);

/** Plan's forms built into its graph: every entry, then the bodies, gotos, then each form laid out in columns at its entry (a
 *  made one below the graph). A custom event made regenerates the skeleton, and FollowMenu then puts its calls on the menu
 *  of this plan and the next. Made gains every node with its line, FormRows a row per form; false with OutError
 *  (McpGraphCodeWriteForm.cpp). */
bool BuildForms(UBlueprint* Blueprint, const TArray<FSExpr>& Forms, TArray<FMenuEntry>& Candidates, const TSet<FString>& Titles,
                FGraphPlan& Plan, TMap<UEdGraphNode*, int32>& Made, TArray<TSharedPtr<FJsonValue>>& FormRows, FString& OutError);

/** Loads each project Blueprint the forms name and the editor has not loaded yet (CastToGI_Game, Class|GIGame|GetScore,
 *  a class path), so its actions are on the menu as they are once it is open: the action database lists loaded
 *  Blueprints only, and a game instance or save game is loaded by nothing before Play (McpGraphCodeLoadNamed.cpp). */
void LoadBlueprintsNamedIn(const TArray<FSExpr>& Forms);

/** Makes a cast node pure when bValue: a cast inside an expression gives a value and is no step of the flow. */
void PureCastAsValue(UEdGraphNode* Node, bool bValue);
/** Among Menu's entries sharing Found's id, the one whose node takes First's object class (its target, else its first
 *  object parameter); Found when First is no object or none takes it (McpGraphCodeLoadNamed.cpp). */
const FMenuEntry* ByFirstArgument(const TArray<FMenuEntry>& Menu, const FMenuEntry* Found, const UEdGraphPin* First, const UClass* Self = nullptr);
/** Of the calls to a parent's own version of an event or function (|Parent:Tick), those Titles names, which no node menu offers. */
TArray<FMenuEntry> ParentCalls(const UBlueprint* Blueprint, const TSet<FString>& Titles);
/** The parents' events Blueprint has a version of its own of. The greyed-out ones a new graph comes with are none. */
TSet<FName> OwnEvents(const UBlueprint* Blueprint);
/** What to say of those it has beyond Before whose parent is a Blueprint that has one too, and that call none: that one no longer
 *  runs here (Parents/McpGraphCodeParents.cpp); empty for none. */
FString ParentsCutOff(const UBlueprint* Blueprint, const TSet<FName>& Before);
/** The runtime check of what Forms write: run_play_tests with assertions `logged "<text>" >= 1` for each literal a PrintString
 *  in an (event ...) form prints (at most 8), so the logic is seen to run in the game and not only to compile; null when
 *  the code prints no literal (McpGraphCodeWriteValues.cpp). With none of Blueprint's actors in the open level, the check
 *  spawns one of the Blueprint (when it is an actor) into the Play world only, so it needs no level edit; else it says to
 *  place one first. */
TSharedPtr<FJsonObject> PlayCheck(const TArray<FSExpr>& Forms, const UBlueprint* Blueprint);
} // namespace Write
} // namespace McpGraphCode
