#pragma once

#include "CoreMinimal.h"
#include "Core/Requests/McpLogCapture.h"

// The errors and warnings the engine's importers log while one import runs (Interchange's translators and pipelines,
// the texture and mesh factories), so a failed import can say why instead of only that it failed: the first 20 its caller
// may read (FMcpLogCapture), each as "Error <Category>: <line>" or "Warning <Category>: <line>". Importers log from worker
// threads too, and a caller held to paths is given none of those: they cannot be told from what another team's import
// logged meanwhile.
class FMcpImportLogCapture : public FMcpLogCapture
{
public:
    // EngineWire's own lines left out: its request log repeats the failure this capture explains.
    FMcpImportLogCapture() : FMcpLogCapture(ELogVerbosity::Warning, 20, true) {}

    TArray<FString> Take()
    {
        TArray<FString> Lines;
        for (const FLine& Line : TakeShown())
        {
            const FString Text = Line.Text.TrimStartAndEnd();
            if (!Text.IsEmpty())
            {
                Lines.Add(FString::Printf(TEXT("%s%s: %s"), Line.Verbosity <= ELogVerbosity::Error ? TEXT("Error ") : TEXT("Warning "),
                    *Line.Category.ToString(), *Text));
            }
        }
        return Lines;
    }

    // ": <first error>", else ": <first warning>", else a note that the importer gave no reason, for a failure message.
    static FString Why(const TArray<FString>& Lines)
    {
        const FString* Reason = Lines.FindByPredicate([](const FString& L) { return L.StartsWith(TEXT("Error ")); });
        if (!Reason && Lines.Num()) Reason = &Lines[0];
        return Reason ? TEXT(": ") + *Reason : FString(TEXT(" (the importer logged no reason)"));
    }
};
