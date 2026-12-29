// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Templates/SharedPointer.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;
namespace McpPratt
{
struct FNode;
}

// Action contracts: what an execute states about the editor (options.require before it runs, options.expect after),
// judged on the game thread against the editor itself. A verdict is ok, failed or unknown (not observable yet, with what
// to wait for); a failed one says what was found and, when known, the call that fixes it. A requirement not met stops
// the call before its handler runs (PRECONDITION_FAILED: nothing changed, a consent grant is handed back). An
// expectation never fails the call it judges: that call already changed the editor, and treating it as failed would
// make a retry repeat the change; its verdicts and a warning ride on the reply.
namespace McpContracts
{
/** One assertion's verdict: ok, failed or unknown, or deferred (inPlay outside the running game: judged by the call's
 *  Play test); what was found; and the call that fixes a failure, when known. */
struct FVerdict
{
    FString Verdict = TEXT("ok");
    FString Actual;
    TSharedPtr<FJsonObject> NextCall;
};

/** The call the assertions belong to, for the play test a successful one generates (McpPlayTests). */
struct FOrigin
{
    FString Capability;
    FString Tool;
    FString Action;
    bool bChangesLevel = false; // a write or destructive capability: a read's assertions describe nothing it did
    bool bGenerateTest = true;  // options.generateTest
};

/** Holds a call's assertions from dispatch (any thread) until it is admitted and answers. */
void Register(const FString& RequestId, const TArray<FString>& Expect, const TArray<FString>& Require, const FOrigin& Origin = FOrigin());

/** Before the handler runs, on the game thread: false once it answered PRECONDITION_FAILED for a requirement not met. */
bool Admit(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket);

/** In a successful reply: expectations[] with each verdict, and one warning naming the failures (Result is made when
 *  the reply had none). When every expectation held, the call changed the level and Play is not running, the
 *  expectations and the requirements that still hold become a play test (playTest names it). */
void AddExpectations(const FString& RequestId, TSharedPtr<FJsonObject>& Result);

/** Whether the call's assertions include a looksLike, which draws a look. */
bool CarriesLook(const FString& RequestId);

/** Whether an assertion judges a looksLike anywhere in it (a runner draws that look in a frame that captured its sky). */
bool JudgesLook(const TSharedPtr<McpPratt::FNode>& Node);
bool JudgesLook(const TArray<TSharedPtr<McpPratt::FNode>>& Roots);

/** Whether an assertion reads the editor itself (editor.level, editor.unsaved): no Play test judges that. */
bool ReadsEditor(const McpPratt::FNode& Node);

/** A failed reply judges nothing: its assertions are dropped. */
void Forget(const FString& RequestId);

/** While it lives, logged in an editor assertion counts the lines logged since Since (the log clock at a call's
 *  dispatch); in the running game it counts since Play began. */
struct FLogWindow
{
    explicit FLogWindow(double Since);
    ~FLogWindow();
    FLogWindow(const FLogWindow&) = delete;
    FLogWindow& operator=(const FLogWindow&) = delete;

private:
    double Previous;
};

/** While it lives, t in an assertion reads Seconds: the game time a Play test samples at, from Play's start. Outside one
 *  t cannot be read and a window (at, during, eventually) is deferred to the call's Play test. */
struct FPlayClock
{
    explicit FPlayClock(double Seconds);
    ~FPlayClock();
    FPlayClock(const FPlayClock&) = delete;
    FPlayClock& operator=(const FPlayClock&) = delete;
private:
    double Previous;
};
/** The Play test's clock (FPlayClock); false outside one. */
bool PlayClock(double& OutSeconds);
/** A window's verdict outside its time (at before its time, during and eventually outside theirs): not judged then. */
inline const TCHAR* const NotInWindow = TEXT("idle");
/** One parsed assertion against the world; Warnings are the reply's own, for noWarnings (null before the call runs). */
FVerdict Judge(const TSharedPtr<McpPratt::FNode>& Node, UWorld* World, const TArray<FString>* Warnings);
} // namespace McpContracts
