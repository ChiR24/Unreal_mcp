// Copyright (c) 2025 EngineWire Contributors
//
// (expect ...) in a script (McpScript.h): a condition the script holds, or an assertion in execute's expect language.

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
} // namespace McpScript
