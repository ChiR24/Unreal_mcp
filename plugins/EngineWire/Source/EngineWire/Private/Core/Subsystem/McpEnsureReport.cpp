#include "Core/Subsystem/McpEnsureReport.h"

namespace McpEnsureReport
{
namespace
{
enum : uint8
{
    Outside = 0,
    Started = 1,   // "=== Handled ensure: ===" seen
    Named = 2,     // its condition seen
    Explained = 3, // its message seen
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
    if (State == Outside)
    {
        return ELine::Other;
    }
    if (State == Started && Trimmed.StartsWith(ConditionPrefix))
    {
        State = Named;
        Text = Trimmed.RightChop(FCString::Strlen(ConditionPrefix)).TrimStart();
        return ELine::Condition;
    }
    if (State == Named && !Trimmed.IsEmpty() && !Trimmed.StartsWith(TEXT("Stack:")) && !Trimmed.StartsWith(TEXT("[Callstack]")))
    {
        State = Explained;
        Text = Trimmed;
        return ELine::Message;
    }
    return ELine::Skip;
}
} // namespace McpEnsureReport
