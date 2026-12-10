#include "Core/Subsystem/McpEnsureReport.h"

namespace McpEnsureReport
{
namespace
{
enum : uint8
{
    Outside = 0,
    Started = 1,   // "=== Handled ensure: ===" seen
    Named = 2,     // its condition seen; the ensure's message comes before "Stack:"
    Explained = 3, // its message seen; any more lines of it, up to "Stack:"
    Stack = 4,     // "Stack:" seen; the call stack, a frame a line
};
}

ELine Classify(const TCHAR* Line, ELogVerbosity::Type Verbosity, const FName& Category, uint8& State, FString& Text)
{
    static const FName OutputDevice(TEXT("LogOutputDevice"));
    static const FName EditorCopy(TEXT("EnsureFailed"));
    static const TCHAR* const ConditionPrefix = TEXT("Ensure condition failed:");
    // The editor's copy of a report the engine printed above, mirrored from its Ensure Failed message log.
    if (Category == EditorCopy)
    {
        return ELine::Skip;
    }
    if (Category != OutputDevice)
    {
        State = Outside;
        return ELine::Other;
    }
    const FString Trimmed = FString(Line).TrimStartAndEnd();
    // The Blueprint call stack the engine prints just before a report (a warning; empty outside Blueprint code).
    if (Verbosity == ELogVerbosity::Warning && Trimmed.StartsWith(TEXT("Script Stack (")))
    {
        return ELine::Skip;
    }
    if (Verbosity != ELogVerbosity::Error)
    {
        State = Outside;
        return ELine::Other;
    }
    if (Trimmed.StartsWith(TEXT("=== Handled ensure")))
    {
        State = Started;
        return ELine::Skip;
    }
    // The engine prints the report as "Ensure condition failed: <condition> [File:..] [Line: ..]", the ensure's message
    // (empty when it has none), "Stack:", then one line a frame, each starting "[Callstack]". Nothing marks its end, and
    // the capture never sees the Log lines around it, so the report ends at the first line that is not one of these.
    switch (State)
    {
    case Started:
        if (Trimmed.IsEmpty())
        {
            return ELine::Skip;
        }
        if (Trimmed.StartsWith(ConditionPrefix))
        {
            State = Named;
            Text = Trimmed.RightChop(FCString::Strlen(ConditionPrefix)).TrimStart();
            return ELine::Condition;
        }
        break;
    case Named:
    case Explained:
        if (Trimmed.StartsWith(TEXT("Stack:")))
        {
            State = Stack;
            return ELine::Skip;
        }
        if (State == Named && !Trimmed.IsEmpty())
        {
            State = Explained;
            Text = Trimmed;
            return ELine::Message;
        }
        return ELine::Skip;
    case Stack:
        if (Trimmed.IsEmpty() || Trimmed.StartsWith(TEXT("[Callstack]")))
        {
            return ELine::Skip;
        }
        break;
    default:
        return ELine::Other;
    }
    State = Outside;
    return ELine::Other;
}
} // namespace McpEnsureReport
