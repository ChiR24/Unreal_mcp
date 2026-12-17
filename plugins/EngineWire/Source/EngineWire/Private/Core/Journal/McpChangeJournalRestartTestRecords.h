// Copyright (c) 2025 EngineWire Contributors
//
// What the restart record tests (McpChangeJournalRestartDeliveryTests.cpp, McpChangeJournalRestartHolderTests.cpp) send
// and write: a client's call and the notice its reply carries, and the records gone editors left.

#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournal.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#if PLATFORM_LINUX || PLATFORM_MAC
#include <sys/stat.h>
#endif

namespace McpRestartTestRecords
{
// A call by Identity whose handler returned without a reply: its reply comes later, or never.
inline void Start(const FString& Identity, const FString& RequestId)
{
    FMcpCapabilityPrincipal Principal;
    Principal.Identity = Identity;
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
    McpChangeJournal::BeginRequest(RequestId, TEXT("inspect get_editor_state"));
    McpChangeJournal::EndRequest();
}

// The successful reply to RequestId, sent after its handler returned: the restart notice it carries, or nothing.
inline FString Notice(const FString& RequestId)
{
    const TSharedPtr<FJsonObject> Reply = McpChangeJournal::WithRestartNotice(RequestId, nullptr);
    TArray<FString> Warnings;
    return Reply.IsValid() && Reply->TryGetStringArrayField(TEXT("warnings"), Warnings) && Warnings.Num() == 1 ? Warnings[0] : FString();
}

inline FString Row(const FString& Identity, const FString& Unsaved, int32 Count)
{
    return FString::Printf(TEXT("{\"identity\":\"%s\",\"lastCallUtc\":\"2026-01-01T09:30:00.000Z\",\"runStartUtc\":"
        "\"2026-01-01T09:00:00.000Z\",\"unsaved\":[%s],\"unsavedCount\":%d}"), *Identity, *Unsaved, Count);
}

// A record of a process that is gone (no process has a pid this high, unless Writer names another), under Name, naming
// Taken as records it holds.
inline FString Record(const FString& Dir, const FString& Name, uint32 Pid, const FString& Rows, const FString& Taken = FString(),
    const FString& Writer = TEXT("\"instanceId\":\"0\",\"program\":\"UnrealEditor\""))
{
    const FString File = FPaths::Combine(Dir, Name);
    FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"pid\":%u,%s,\"runStartUtc\":\"2026-01-01T09:00:00.000Z\",\"clients\":[%s],"
        "\"taken\":[%s]}"), Pid, *Writer, *Rows, Taken.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("\"%s\""), *Taken)), *File);
    return File;
}

#if PLATFORM_LINUX || PLATFORM_MAC
// A file another program holds for a moment, as far as reading it goes.
inline void SetReadable(const FString& File, bool bReadable)
{
    chmod(TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(File)), bReadable ? 0644 : 0);
}
#endif
} // namespace McpRestartTestRecords
#endif
