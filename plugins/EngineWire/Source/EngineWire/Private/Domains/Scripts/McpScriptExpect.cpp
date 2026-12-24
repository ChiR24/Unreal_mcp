// Copyright (c) 2025 EngineWire Contributors
//
// What a script (McpScript.h) does where something does not hold: (expect ...), a condition the script holds or an assertion
// in execute's expect language, stops it; (try value instead) goes on with another value.

#include "Domains/Scripts/McpScript.h"

#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"

namespace McpScript
{
bool FRunner::Expect(const McpGraphCode::FSExpr& Form, FNames& Names)
{
    TSharedPtr<FJsonValue> Value;
    // Judged now, in execute's expect language; anything but ok stops the script, which then rolls back.
    TSharedPtr<McpPratt::FNode> Root;
    FString Why;
    if (!Eval(Form.Items[1], Names, Value))
    {
        return false;
    }
    if (Value.IsValid() && Value->Type == EJson::Boolean) // a value the script holds, e.g. (expect (== r.verdict "pass"))
    {
        return Value->AsBool() || Fail(Form.Line, TEXT("EXPECTATION_FAILED"), TEXT("the condition it expects is false."));
    }
    const FString Assertion = Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
    if (Assertion.IsEmpty() || !McpPratt::Parse(Assertion, Root, Why))
    {
        return Fail(Form.Line, TEXT("SCRIPT_INVALID"), Assertion.IsEmpty() ? FString(TEXT("(expect ...) takes assertion text or a condition.")) : FString::Printf(TEXT("'%s': %s"), *Assertion, *Why));
    }
    TSharedPtr<FJsonValue> Held; // judged when first met: in a pass after a wait, later steps may have changed what it read
    if (Recall(Held))
    {
        return true;
    }
    if (McpContracts::JudgesLook(Root) && !McpLook::LookFrameReady())
    {
        return AwaitFrame(Form.Line); // its look is drawn in the next frame, which captures the sky it is lit by
    }
    const McpContracts::FVerdict Verdict = McpContracts::Judge(Root, McpHandlerUtils::GetPlayOrEditorWorld(), nullptr);
    return Verdict.Verdict == TEXT("ok") ? Remember(nullptr) :
           Fail(Form.Line, TEXT("EXPECTATION_FAILED"), FString::Printf(TEXT("expected '%s': %s (%s)."), *Assertion, *Verdict.Verdict, *Verdict.Actual));
}

// A measurement of minutes was lost to its last step: the player gone for a moment, between a death and the level that comes
// again. value, or instead (null when left out) where a step in it answers with an error, or it reads a field that is not
// there: half of the first 34 of these tried a path alone, (try hit.actorName 0), and stopped at it.
bool FRunner::Try(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out)
{
    {
        const TGuardValue<bool> Tries(bTrying, true);
        const TGuardValue<bool> Strict(bReturning, false); // a (return ...) reads such a field as null, and there would be nothing to catch
        if (Eval(Expr.Items[1], Names, Out))
        {
            return true;
        }
    }
    if (!Caught())
    {
        return false;
    }
    Out = MakeShared<FJsonValueNull>();
    return Expr.Items.Num() < 3 || Eval(Expr.Items[2], Names, Out);
}

// Only a step's own answer, or a value that is not there: a refused parameter is a mistake in the script, and an engine error,
// a change outside the caller's paths, the step budget and the deadline end the run wherever they are met.
bool FRunner::Caught()
{
    if (ErrorCode != TEXT("SCRIPT_VALUE") && (!bStepFailed || !Contained()))
    {
        return false;
    }
    bStepFailed = false;
    Error.Reset();
    ErrorCode.Reset();
    StepDetail.Reset();
    Bound.Reset();
    Gathered.Reset();
    return true;
}
} // namespace McpScript
