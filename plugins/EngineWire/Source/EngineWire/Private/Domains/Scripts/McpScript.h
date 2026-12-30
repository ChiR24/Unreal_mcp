#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "UObject/WeakObjectPtr.h"

namespace McpEditorCheckpoint { struct FRunFiles; }
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
struct FMcpCapabilityRecord;
struct FMcpCapturedResponse;
struct FMcpGatewayExecutePlan;

// system_control run_script: a short script of capability calls run in one request, in the S-expression grammar of
// read_graph_as_code (McpGraphCodeParse). (let name (capability.id :param value ...)) calls a capability and keeps its
// result; name.field.0 reads into one; (for item list ...), (if cond ... (else ...)) and, as a value, (if cond a b),
// (expect "assertion"), (return value). Checked whole before anything runs (McpScriptCheck.cpp). Each call then goes
// through the gateway's own validation, is authorized for the caller as a direct execute would be (consent aside: the
// script's grant covers the capabilities it lists), and runs on its handler in-process under a captured id, inside this
// request's change-watch, undo and error-capture brackets. A call that answers later (an import lands on a later tick)
// is awaited within the deadline (McpScriptAwait.cpp): the run goes on in the request's brackets again from its first
// form, every call and expectation an earlier pass reached returning what it did then. A failed step or expectation
// rolls the script back through a restore point, as far as undo reaches.
namespace McpScript
{
// Names are kept as written: a map of FString takes t and T for one, and (let t ...) wrote over T without a word.
struct FNameKeys : TDefaultMapKeyFuncs<FString, TSharedPtr<FJsonValue>, false>
{
    static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
    static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
};
using FNames = TMap<FString, TSharedPtr<FJsonValue>, FDefaultSetAllocator, FNameKeys>;

constexpr int32 MaxWarnings = 50; // the warnings a script's reply keeps
constexpr double MaxDeadlineMs = 600000.0; // a call still open after 27 s is answered with its task (McpNativeTransportKeepalive.cpp)
constexpr int32 MaxValueNodes = 1000000; // the items one value holds: 16 characters of text count as one, a value used twice twice

// One call the script made, for the reply.
struct FStep
{
    int32 Line = 0;
    FString Capability;
    bool bSuccess = false;
    FString ErrorCode;
    FString Message;
};

// How long a run may hold the game thread at a stretch: the editor stands still meanwhile. A test shortens it.
inline double StretchSeconds = 25.0;
// And how much of a frame of a game somebody else plays: eight reads made in one held theirs for a third of a second.
inline double FrameShare = 0.01;

// McpScriptPolicy.cpp: what the running Play is told by, its game instance (a level change keeps it); null with none.
UObject* RunningGame();

struct FRunLimits
{
    int32 MaxSteps = 1000;
    double DeadlineSeconds = 0.0; // FPlatformTime::Seconds() past which no further step starts
    double HoldSeconds = StretchSeconds;
};

// McpScriptValues.cpp
/** Form is a list whose head is the symbol Word. */
bool HeadIs(const McpGraphCode::FSExpr& Form, const TCHAR* Word);
/** A head that names a capability: a dot inside, no |, not a leading dot or a :keyword. */
bool IsCall(const McpGraphCode::FSExpr& Form);
/** (.field.path value): what ParseScript makes of (value).field.path. */
bool IsPathOff(const McpGraphCode::FSExpr& Form);
/** == (or =) != < <= > >= + - * / % */
bool IsOperator(const McpGraphCode::FSExpr& Form);
// Values/McpScriptFigures.cpp: how many values (round n), (max a b ...), (join list by) and their like take, the least and the most; 0 for another form.
FIntPoint FigureArgs(const McpGraphCode::FSExpr& Form);
/** What Name is bound to: the name as written, else the only one that differs from it in case alone; null when none is. */
const TSharedPtr<FJsonValue>* Named(const FNames& Names, const FString& Name);
/** What a dotted path (name.field.0.field, place.x) reads out of Names, null with OutError when it leads nowhere (McpScriptLists.cpp). */
TSharedPtr<FJsonValue> ReadPath(const FString& Path, const FNames& Names, FString& OutError);
/** A literal, null, or a name with a dotted path into it (name.field.0.field), as JSON. */
bool EvalAtom(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out, FString& OutError);
/** Op on two values: == and != on anything (by value), + also on text and on two lists (joined), the rest on numbers;
 *  null when it does not apply. */
TSharedPtr<FJsonValue> Apply(const FString& Op, const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B);
FString ValueTooBig(); // why a value past MaxValueNodes is not made
FString WhatItIs(const TSharedPtr<FJsonValue>& Value); // for a refusal: an object by its fields, any other value as it reads
void PutReturned(const TSharedPtr<FJsonValue>& Returned, FJsonObject& Result); // Values/McpScriptReturned.cpp
// Values/McpScriptFiles.cpp: each (include "file") gives way to that file's statements; false with why. And a form's line as it is told: "12", or "3 of opening.txt".
bool SpliceFiles(TArray<McpGraphCode::FSExpr>& Forms, FString& OutError, FString& OutCode);
FString LineOf(int32 Line);
/** Truth of a value: false, 0, "", null, an empty array or object are false. */
bool IsTrue(const TSharedPtr<FJsonValue>& Value);
// A contract's parameter names, sorted, action left out (an UNDECLARED_PARAMETER refusal lists them).
TArray<FString> ParamNames(const TSharedPtr<FJsonObject>* Properties);

// McpScriptCheck.cpp
/** The canonical id of a capability named by id or by a unique alias; empty when none. */
FString ResolveCapability(const FString& Name);
/** What is said of a Name no capability has: the one that has its action, or the words to search for, as execute guides. */
FString UnknownCapability(const FString& Name);
// McpScriptHandler.cpp
/** The destructive list as canonical ids; false with OutError naming an entry that is no capability. */
bool ReadAllowed(const TSharedPtr<FJsonObject>& Payload, TSet<FString>& OutAllowed, FString& OutError);
/** Whether a call of the capability with Params asks for consent: its policy does, or a parameter it is sent raises what
 *  the call asks (sample_motion's calls run functions, a graph write's replace removes nodes). */
bool AsksConsent(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params);
/** Why a script may not call the capability with Params (itself, the undo history, or consent it did not list), with
 *  OutCode; empty when it may. */
FString StepRefusal(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params, const TSet<FString>& Allowed, FString& OutCode);
/** What is wrong with Value, written out in a script, for Param of a capability: none of its choices. Empty when it fits. */
FString WrongChoice(const FMcpCapabilityRecord& Record, const FString& Param, const TSharedPtr<FJsonValue>& Value);
// What a call with Sent lacks of what its contract, or the variant it chooses, requires (Pinned: what an old name chooses). Empty: nothing.
FString Lacking(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Sent, const TSharedPtr<FJsonObject>& Pinned);
/** Before anything runs: every call names a capability a script may run, with only parameters its contract declares, none
 *  of them a choice it has not got, and each one it requires; each capability that asks for consent is in Allowed (canonical ids); every name is bound
 *  before use. False with OutError (and its line) and OutCode. */
bool Check(const TArray<McpGraphCode::FSExpr>& Forms, const TSet<FString>& Allowed, FString& OutError, FString& OutCode);

// McpScriptRun.cpp
class FRunner
{
public:
    FRunner(UEngineWireSubsystem& InSubsystem, const FString& InRequestId, const TSharedPtr<FMcpBridgeWebSocket>& InSocket,
            const FMcpCapabilityPrincipal& InPrincipal, const TSet<FString>& InAllowed, const FRunLimits& InLimits)
        : Subsystem(InSubsystem), RequestId(InRequestId), Socket(InSocket), Principal(InPrincipal), Allowed(InAllowed),
          Limits(InLimits) {}

    /** One pass over the forms from the first: false with Error/ErrorCode at the first failure, or with Waiting set when
     *  a step answers later. Returned holds (return value). */
    bool Run(const TArray<McpGraphCode::FSExpr>& Forms);
    /** McpScriptCall.cpp: the reply of the step the run waited on (none, bCaptured false, when the deadline came first),
     *  taken as a step answering at once is; false when the run ends there. Run goes on from the first form. */
    bool Resume(const FMcpCapturedResponse& Reply);
    /** McpScriptAwait.cpp: the end of a wait for an engine frame to draw a look in, or of a rest (bCame false when the
     *  deadline came first); false when the run ends there. Run goes on from the first form. */
    bool ResumeFrame(bool bCame);
    bool FrameCame(); // asked once a frame: what a run with bWaitingFrame waits for is there
    double Deadline() const { return Limits.DeadlineSeconds; }
    FString Late() const; // why plain lines are over, or a call past the deadline is not made
    // No call starts past the deadline; the plain lines after the last one get two seconds more, and no longer: a script whose
    // steps were all done was rolled back at its (return ...). Nor do plain lines work on for HoldSeconds without a call.
    bool PlainLinesOver() const;

    int32 AssertionsRun = 0;
    TArray<FStep> Steps;
    TSharedPtr<FJsonValue> Returned;
    TArray<FString> Warnings; // the steps' own warnings, by line
    /** McpScriptPolicy.cpp: one more of them, each once; a line alike but for the asset it names adds that name to it. */
    void Warn(const FString& Warning);
    FString Error;
    FString ErrorCode;
    TSharedPtr<FJsonObject> StepDetail; // what the call that stopped the run sent beside its message; null when nothing
    FNames Bound;           // the names bound where the run stopped, or where it waits
    TArray<TSharedPtr<FJsonValue>> Gathered; // what the finished turns of the (map ...) it stopped in gave
    FString Waiting;        // while the run waits: the captured id of the step that answers later
    bool bTried = false;    // that step was met inside a (try ...), which takes its failure too
    bool bWaitingFrame = false; // what it waits for is an engine frame that captured the sky a look is lit by, or a rest's end
    bool bDeferred = false; // that step still ran at the deadline: what it does is past any rollback
    bool bOutside = false;  // a step answered later outside any request's brackets: undo may not reach what it made
    FGuid WaitTop;          // UndoTop when the step it waits for began
    bool bAsked = false;    // a step that ran asks for consent
    /** McpScriptPolicy.cpp: the run was given a list of capabilities that ask for consent, and no step of the script asks. */
    bool ListedForNothing(const TArray<McpGraphCode::FSExpr>& Forms) const;
    // Assets a step changed while leaving no undo step (not every handler records a transaction), as packages: a
    // rollback does not reach them (McpScriptRollback.cpp).
    TArray<FString> NotUndone;
    TArray<FString> Changed; // the assets changed before and in a wait, as packages: the reply sees its own turn alone

private:
    UEngineWireSubsystem& Subsystem;
    FString RequestId;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    FMcpCapabilityPrincipal Principal;
    TSet<FString> Allowed;
    FRunLimits Limits;
    // The Play its steps may change: the one that ran as it began, or one its caller has started since.
    FWeakObjectPtr OwnGame = RunningGame();
    FString IntoTheirs(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params, FString& OutCode); // McpScriptPolicy.cpp: why a step may not
    bool bReturned = false;
    double PassStarted = 0.0; // FPlatformTime::Seconds() at which the pass under way began
    double LastStepAt = 0.0;  // and at which a call it made answered last; 0 while it made none
    double Stretch = Limits.HoldSeconds; // what a pass may hold the game thread before it rests: a fifth from the first rest on
    double RestUntil = 0.0;
    TOptional<double> WaitLeft; // of a (wait seconds) under way
    // Each list or object's node count, a value held twice counted twice (SizeOf): what a value may hold. 16 characters of
    // text count as one node.
    TMap<TSharedPtr<FJsonValue>, int64> Sizes;
    int64 SizeOf(const TSharedPtr<FJsonValue>& Value);
    // What each call and (expect ...) met so far returned, in order (an expectation that held keeps null): a pass after a
    // wait meets them again and takes these, nothing run, validated or judged twice. Next is the one met next.
    TArray<TSharedPtr<FJsonValue>> Memo;
    int32 Next = 0;
    TSharedPtr<FJsonObject> WaitSchema; // the waiting step's declared output, to project its reply by
    TMap<const FJsonObject*, TSharedPtr<FJsonObject>> Declared; // each call's result in Memo and each object in it, with what it can hold
    // What a path reads as at a field its holder can have (Declare) and this reply left out: an empty list or null, success as
    // true (a step that failed stops the run). Null when it is no such field.
    TSharedPtr<FJsonValue> Unsent(const FString& Path, const FNames& Names) const;
    void Declare(const TSharedPtr<FJsonObject>& Object, const TSharedPtr<FJsonObject>& Schema, const TSharedPtr<FJsonObject>& Reply);
    bool Recall(TSharedPtr<FJsonValue>& Out);         // true with what an earlier pass met here
    bool Remember(const TSharedPtr<FJsonValue>& Out); // a new outcome; true

    bool Fail(int32 Line, const FString& Code, const FString& Message);
    int32 FrameLine = 0;
    bool AwaitFrame(int32 Line); // false: the run waits for the next engine frame (McpLook::LookFrameReady)
    bool AwaitRest(int32 Line, double Seconds); // false: the editor has its turn that long (0: a frame), then the run goes on
    bool Idle(const McpGraphCode::FSExpr& Form, const FNames& Names); // (wait seconds), as AwaitFrame
    // The statements from From up to To, what they bind theirs alone; with Value, the last of them is a value, given there.
    bool Stmts(const TArray<McpGraphCode::FSExpr>& Body, int32 From, int32 To, FNames Names, TSharedPtr<FJsonValue>* Value = nullptr);
    bool Block(const TArray<McpGraphCode::FSExpr>& Body, int32 From, int32 To, const FNames& Names, TSharedPtr<FJsonValue>& Out);
    bool Stmt(const McpGraphCode::FSExpr& Form, FNames& Names);
    bool Let(const McpGraphCode::FSExpr& Form, FNames& Names, TSharedPtr<FJsonValue>* Value = nullptr); // Value: of it all, where one is wanted
    bool Expect(const McpGraphCode::FSExpr& Form, FNames& Names); // McpScriptExpect.cpp
    // McpScriptExpect.cpp: (try value instead). Caught, after a failure: true, the failure forgotten, when it is one a try takes.
    bool Try(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out);
    bool Each(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out); // (map ...) and (filter ...)
    bool Caught();
    bool bTrying = false;     // inside the first value of one
    bool bStepFailed = false; // the failure under way is a step's own answer, which Memo keeps as Failed
    const TSharedPtr<FJsonValue> Failed = MakeShared<FJsonValueNull>();
    // Work's value. Inside (return ...), where a value is only read, a part that is not there or cannot be worked out is
    // null and warned of: it stopped the script, and all the script had done was undone for it.
    bool Eval(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out);
    bool Work(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out);
    bool PathOff(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out); // (value).field.path
    bool bReturning = false; // a (return ...) is evaluated, and neither a call nor a statement inside it
    bool bOnlyRead = false;  // the failure under way was met there
    // McpScriptLists.cpp: an operator, (range ...) and (in McpScriptExpect.cpp) (nth list i), their arguments evaluated.
    bool Fold(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out);
    bool Range(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out);
    bool Nth(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out);
    bool Len(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out);
    bool Contains(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out);
    bool Split(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out);
    bool Figure(const McpGraphCode::FSExpr& Expr, const TArray<TSharedPtr<FJsonValue>>& Args, TSharedPtr<FJsonValue>& Out); // Values/McpScriptFigures.cpp
    // McpScriptCall.cpp: one capability call, its :param value pairs evaluated, validated, authorized and run in-process.
    bool Pairs(const McpGraphCode::FSExpr& Form, const FNames& Names, TSharedPtr<FJsonObject>& Out);
    bool Call(const McpGraphCode::FSExpr& Form, const FNames& Names, TSharedPtr<FJsonValue>& Out);
    bool Dispatch(int32 Line, const FMcpGatewayExecutePlan& Plan, const FString& StepId, TSharedPtr<FJsonValue>& Out);
    bool Settle(const FMcpCapturedResponse& Reply, int32 NewErrors, const TArray<FString>& Logged,
                const TSharedPtr<FJsonObject>& OutputSchema, TSharedPtr<FJsonValue>& Out);
    bool Contained(); // false, the last step failed, once the request changed content outside the caller's paths
    // McpScriptRollback.cpp: after a step that answered at once, given the journal's count and the undo stack's top
    // from before it: the assets it changed are kept in NotUndone when it left no undo step.
    void NoteOutsideUndo(uint64 SeqBefore, const FGuid& TopBefore);
};

// McpScriptLists.cpp
/** One row per call of the script, in the order first run, with how often it ran ("line 3 control_actor.list ok x25"), and
 *  the failure that stopped it. More than three good ones in a row are one ("line 2 to line 66: 65 calls ok"). */
TArray<FString> StepRows(const TArray<FStep>& Steps);
/** What Names hold in numbers: each number, true or false and list of up to four numbers, and of an object its fields of
 *  those kinds; null when there is none. No text: a step's reply is masked only as it leaves, so one may be a credential. */
TSharedPtr<FJsonObject> PlainValues(const FNames& Names);

// McpScriptRollback.cpp
/** The transaction on top of the editor's undo stack; none when the stack is empty. */
FGuid UndoTop();
/** After a rollback (Undone: the restore point's reply): the assets steps changed outside any undo step, less those the
 *  run created (cleanupCall names those). Not empty: they are put on Result as notUndone, and the script was not
 *  rolled back. */
TArray<FString> LeftByRollback(const FRunner& Runner, const TSharedPtr<FJsonObject>& Undone, const TSharedPtr<FJsonObject>& Result);
/** After a rollback that undid: what undo took back whole is saved again where a step had saved it. The rest, whose file
 *  still holds what the script did and the editor does not: they are put on Result as filesNotUndone. */
TArray<FString> FilesLeftByRollback(const FRunner& Runner, const McpEditorCheckpoint::FRunFiles& Files, const TSharedPtr<FJsonObject>& Result);
// The restore point a script runs under, driven in-process: begin, status, rollback or end. It is this request's own: its rollback undoes
// only the script's steps, and no other call takes it while the script waits on a step.
FMcpCapturedResponse RestorePoint(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TCHAR* Op, McpEditorCheckpoint::FRunFiles* Files = nullptr);
// Undoes what the run did and ends its restore point. What is left of it stands on Result (rolledBack, rollback, cleanupCall, notUndone,
// filesNotUndone); the sentence that says so is returned.
FString TakeBack(UEngineWireSubsystem& Subsystem, const FRunner& Runner, const FString& RequestId, const TSharedPtr<FJsonObject>& Result);

// A trial run (save_recipe's tests, McpRecipes.cpp): the script runs as run_script runs it, then Expect is judged on the
// editor it left, and then everything is taken back whatever the outcome: the restore point rolls back and the assets
// the script's own steps created are deleted. No reply is sent; OnEnd hears the outcome.
struct FTrialOutcome
{
    bool bRan = false;                            // the script ran to its end, every step and (expect ...) holding
    bool bPassed = false;                         // it ran and every assertion of Expect is ok
    FString Error;                                // the step or expectation that stopped it, by line
    FString ErrorCode;
    TArray<FString> Steps;                        // as run_script's reply: one line per call
    TArray<TSharedPtr<FJsonValue>> Verdicts;      // each of Expect: {assertion, verdict, actual, nextCall?}
    bool bRestored = false;                       // the editor is as before the trial: undone, and its assets deleted
    FString Rollback;                             // what undoing it did
    bool CanAdvance() const { return bRan && bPassed && bRestored; }
    TArray<FString> AssetsLeft;                   // assets it created that could not be deleted, or changed past what undo and a save put back
};

struct FTrial
{
    TArray<FString> Expect;                       // execute's expect language, judged after the script's last form
    TFunction<void(const FTrialOutcome&)> OnEnd;
};

// A run from its first pass to its reply; kept between ticks while it waits on a step (McpScriptAwait.cpp).
struct FScriptRun : TSharedFromThis<FScriptRun>
{
    FScriptRun(UEngineWireSubsystem& Subsystem, const FString& InRequestId, const TSharedPtr<FMcpBridgeWebSocket>& InSocket,
               const FMcpCapabilityPrincipal& Principal, const TSet<FString>& Allowed, const FRunLimits& Limits)
        : Runner(Subsystem, InRequestId, InSocket, Principal, Allowed, Limits), RequestId(InRequestId), Socket(InSocket) {}

    FRunner Runner;
    TArray<McpGraphCode::FSExpr> Forms;
    FString RequestId;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    FString Label;                 // the call as the change journal names it, in a later bracket too
    TFunction<void(bool)> OnDone;  // told at the end whether the script ran to its end (run_recipe)
    TSharedPtr<FTrial> Trial;      // a trial run: judged, always taken back, and no reply (save_recipe's tests)
    double LogSince = 0.0;         // the log clock when the run began: what an expectation's logged reads over
    bool bCancelled = false;       // cancelled while it waited (McpScriptAwait.cpp)
    bool bStoppingPlayback = false; // await key and clock release before ending this script
    bool bKeep = false;            // stopped early, it leaves what its finished steps did (a long batch of independent items)
    bool bTakeBack = false;        // finished too, all it did is undone: it was run for what it returns
    double PlayEndsBy = 0.0;       // stopped early, it waits this long at most for the Play it had started to end
};

// McpScriptHandler.cpp. OnDone (run_recipe): told, once the script has ended (now, or on a later tick after a step that
// answers later), whether it ran to its end, every step and expectation holding.
// Trial: a trial run instead (FTrial). A refusal before anything runs (no principal, no restore point) is still the
// request's reply, and OnEnd is then not called.
bool HandleRunScript(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                     const TSharedPtr<FMcpBridgeWebSocket>& Socket, TFunction<void(bool)> OnDone = nullptr,
                     TSharedPtr<FTrial> Trial = nullptr);
/** One pass of the run, inside the request's brackets: it ends the run (Finish), or waits on a step (Wait). */
void Pass(UEngineWireSubsystem& Subsystem, const TSharedRef<FScriptRun>& Run);
/** The end of the run: the restore point ended or rolled back, the reply, then OnDone. */
void Finish(UEngineWireSubsystem& Subsystem, FScriptRun& Run, bool bRan);
// McpScriptAwait.cpp
/** Keeps what this bracket's reply would have said of its steps, then awaits the step's reply each tick until the
 *  deadline; the run goes on inside the request's brackets again (UEngineWireSubsystem::RunLatentReply). */
void Wait(UEngineWireSubsystem& Subsystem, const TSharedRef<FScriptRun>& Run);
/** For a run that stops early, or is to be taken back, while the Play it started still runs: that Play is ended, and Finish called again once it has
 *  (true). False when there is none to end, or it was asked for already. */
bool EndsItsPlay(UEngineWireSubsystem& Subsystem, FScriptRun& Run);
} // namespace McpScript
