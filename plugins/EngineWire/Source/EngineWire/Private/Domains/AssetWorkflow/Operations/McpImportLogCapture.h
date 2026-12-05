#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"

// The errors and warnings the engine's importers log while one import runs (Interchange's translators and pipelines,
// the texture and mesh factories), so a failed import can say why instead of only that it failed. Importers log from
// worker threads too, so lines are taken under a lock. Registered with GLog for its lifetime only.
class FMcpImportLogCapture : public FOutputDevice
{
public:
    FMcpImportLogCapture() { if (GLog) GLog->AddOutputDevice(this); }
    virtual ~FMcpImportLogCapture() override { if (GLog) GLog->RemoveOutputDevice(this); }
    virtual bool CanBeUsedOnAnyThread() const override { return true; }
    virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
    virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
    {
        const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
        if (!V || Level > ELogVerbosity::Warning) return;
        const FString Name = Category.ToString();
        // EngineWire's own request log repeats the failure this capture explains.
        if (Name.StartsWith(TEXT("LogEngineWire")) || Name.StartsWith(TEXT("LogMcp"))) return;
        FString Line = FString(V).TrimStartAndEnd();
        if (Line.IsEmpty()) return;
        FScopeLock Lock(&Guard);
        if (Lines.Num() < 20) Lines.Add(FString::Printf(TEXT("%s%s: %s"), Level <= ELogVerbosity::Error ? TEXT("Error ") : TEXT("Warning "), *Name, *Line));
    }
    TArray<FString> Take()
    {
        FScopeLock Lock(&Guard);
        return MoveTemp(Lines);
    }

    // ": <first error>", else ": <first warning>", else a note that the importer gave no reason, for a failure message.
    static FString Why(const TArray<FString>& Lines)
    {
        const FString* Reason = Lines.FindByPredicate([](const FString& L) { return L.StartsWith(TEXT("Error ")); });
        if (!Reason && Lines.Num()) Reason = &Lines[0];
        return Reason ? TEXT(": ") + *Reason : FString(TEXT(" (the importer logged no reason)"));
    }

private:
    FCriticalSection Guard;
    TArray<FString> Lines;
};
