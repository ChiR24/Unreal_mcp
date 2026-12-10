#pragma once

#include "CoreMinimal.h"
#include "Logging/LogVerbosity.h"

// The engine reports a handled ensure (an assumption of its own code that failed, after which it carried on) as a run
// of LogOutputDevice errors: "=== Handled ensure: ===", the condition with its file and line, the ensure's message, then
// the call stack a line a frame. The editor copies the report into its Ensure Failed message log, which mirrors it to
// the log as one more error under the category EnsureFailed, on the game thread a moment later: still within a call
// that waits on its work, such as a script. An ensure fires once a session at each place, so a call judged by those
// lines failed only the first time in a session it reached that place, and the same call passed afterwards. The request
// error capture keeps the report as one warning instead (EngineWireSubsystemErrorCapture.cpp).
namespace McpEnsureReport
{
enum class ELine : uint8
{
    Other,     // no part of a report
    Skip,      // part of one that says nothing more (its first line, blank lines, the call stack, the editor's copy)
    Condition, // the failed condition with its file and line (Text)
    Message,   // the ensure's own message (Text)
};

// What a log line is to an ensure report. State carries the report from line to line: 0 outside one, set by its first
// line, back to 0 at the first line after its call stack, or at a line of any other category or verbosity (the editor's
// copy aside).
ELine Classify(const TCHAR* Line, ELogVerbosity::Type Verbosity, const FName& Category, uint8& State, FString& Text);
}
