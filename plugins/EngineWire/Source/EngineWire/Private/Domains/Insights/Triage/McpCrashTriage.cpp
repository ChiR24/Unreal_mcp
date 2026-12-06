// Copyright (c) 2025 EngineWire Contributors
//
// manage_insights analyze_crashes (McpTriage.h): each crash folder under Saved/Crashes (its log, and its
// CrashContext.runtime-xml for the crash type and message when the log has none) and, with logs (default true), the
// project's logs under Saved/Logs. Crashes are grouped by Signature, the largest group first. Parameters: logs, depth
// (frames in a signature, default 3), maxGroups (default 20).

#include "Domains/Insights/Triage/McpTriage.h"

#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpTriage
{
namespace
{
// The text of the first <Tag> element of an engine-written crash context, unescaped.
FString Element(const FString& Xml, const TCHAR* Tag)
{
    const FString Open = FString::Printf(TEXT("<%s>"), Tag);
    const int32 Start = Xml.Find(Open);
    const int32 End = Start == INDEX_NONE ? INDEX_NONE : Xml.Find(FString::Printf(TEXT("</%s>"), Tag), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
    FString Text = End == INDEX_NONE ? FString() : Xml.Mid(Start + Open.Len(), End - Start - Open.Len());
    Text.ReplaceInline(TEXT("&lt;"), TEXT("<"));
    Text.ReplaceInline(TEXT("&gt;"), TEXT(">"));
    Text.ReplaceInline(TEXT("&quot;"), TEXT("\""));
    Text.ReplaceInline(TEXT("&apos;"), TEXT("'"));
    Text.ReplaceInline(TEXT("&amp;"), TEXT("&"));
    return Text.TrimStartAndEnd();
}

void ReadLog(const FString& File, TArray<FCrash>& Out)
{
    TArray<FString> Lines;
    if (FFileHelper::LoadFileToStringArray(Lines, *File))
    {
        Out.Append(ParseLog(Lines, FPaths::ConvertRelativePathToFull(File)));
    }
}

} // namespace

bool HandleAnalyzeCrashes(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    bool bLogs = true;
    double Depth = 3.0, MaxGroups = 20.0;
    Payload->TryGetBoolField(TEXT("logs"), bLogs);
    Payload->TryGetNumberField(TEXT("depth"), Depth);
    Payload->TryGetNumberField(TEXT("maxGroups"), MaxGroups);
    // A negative or fractional maxGroups listed nothing and reported every group cut off; under 1 is refused.
    if (!(MaxGroups >= 1.0) || MaxGroups > 100000.0)
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("maxGroups must be a whole number from 1 to 100000."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    MaxGroups = FMath::FloorToDouble(MaxGroups);
    TArray<FCrash> Crashes;
    const FString CrashDir = FPaths::ProjectSavedDir() / TEXT("Crashes");
    TArray<FString> Folders;
    IFileManager::Get().FindFiles(Folders, *(CrashDir / TEXT("*")), false, true);
    for (const FString& Folder : Folders)
    {
        TArray<FString> Logs;
        IFileManager::Get().FindFiles(Logs, *(CrashDir / Folder / TEXT("*.log")), true, false);
        const int32 Before = Crashes.Num();
        for (const FString& Log : Logs)
        {
            ReadLog(CrashDir / Folder / Log, Crashes);
        }
        FString Xml;
        if (FFileHelper::LoadFileToString(Xml, *(CrashDir / Folder / TEXT("CrashContext.runtime-xml"))))
        {
            if (Crashes.Num() == Before)
            {
                FCrash& Crash = Crashes.AddDefaulted_GetRef();
                Crash.Kind = TEXT("crash");
                Crash.Source = FPaths::ConvertRelativePathToFull(CrashDir / Folder);
            }
            // The folder's log is the whole session up to the report, so the context describes only its last block: the
            // ensures and crashes logged before it keep their own kind.
            FCrash& Reported = Crashes.Last();
            const FString Type = Element(Xml, TEXT("CrashType")).ToLower();
            Reported.Kind = Type.IsEmpty() || (Reported.Kind == TEXT("ensure")) != (Type == TEXT("ensure")) ? Reported.Kind : Type;
            Reported.Message = Reported.Message.IsEmpty() ? Element(Xml, TEXT("ErrorMessage")) : Reported.Message;
            Reported.Time = Reported.Time.IsEmpty() ? Element(Xml, TEXT("TimeOfCrash")) : Reported.Time;
        }
    }
    if (bLogs)
    {
        TArray<FString> Logs;
        IFileManager::Get().FindFiles(Logs, *(FPaths::ProjectLogDir() / TEXT("*.log")), true, false);
        for (const FString& Log : Logs)
        {
            ReadLog(FPaths::ProjectLogDir() / Log, Crashes);
        }
    }
    // A crash folder keeps a copy of the log the project's log folder also holds: rule set triage drops it, and groups the
    // rest by kind and signature.
    TArray<FCrashGroup> Groups;
    FString Error;
    if (!GroupCrashes(Crashes, FMath::Clamp(int32(Depth), 1, 10), Groups, Error))
    {
        Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = 0; Index < Groups.Num() && Index < int32(MaxGroups); ++Index)
    {
        const FCrashGroup& Group = Groups[Index];
        const FCrash& First = Crashes[Group.Crashes[0]];
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("signature"), Group.Signature);
        Row->SetStringField(TEXT("kind"), First.Kind);
        Row->SetNumberField(TEXT("count"), Group.Crashes.Num());
        Row->SetStringField(TEXT("message"), First.Message);
        TArray<TSharedPtr<FJsonValue>> Frames, Sources;
        for (int32 Frame = 0; Frame < First.Frames.Num() && Frame < 12; ++Frame)
        {
            const FFrame& At = First.Frames[Frame];
            Frames.Add(MakeShared<FJsonValueString>(At.Module + TEXT("!") + At.Function + (At.File.IsEmpty() ? FString() : FString::Printf(TEXT(" [%s:%d]"), *At.File, At.Line))));
        }
        for (const int32 At : Group.Crashes)
        {
            const FCrash& Crash = Crashes[At];
            Sources.Add(MakeShared<FJsonValueString>(Crash.Time.IsEmpty() ? Crash.Source : Crash.Source + TEXT(" @ ") + Crash.Time));
        }
        Row->SetArrayField(TEXT("callstack"), Frames);
        Row->SetArrayField(TEXT("seen"), Sources);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    Out->SetArrayField(TEXT("groups"), Rows);
    Out->SetNumberField(TEXT("crashes"), Crashes.Num());
    Out->SetNumberField(TEXT("crashFolders"), Folders.Num());
    Out->SetBoolField(TEXT("truncated"), Groups.Num() > int32(MaxGroups));
    Bridge->SendAutomationResponse(Socket, RequestId, true, Crashes.Num() == 0
        ? FString::Printf(TEXT("No crashes or ensures in %d crash folder(s)%s."), Folders.Num(), bLogs ? TEXT(" or the project's logs") : TEXT(""))
        : FString::Printf(TEXT("%d crash(es) and ensure(s) in %d group(s)."), Crashes.Num(), Groups.Num()), Out);
    return true;
}
} // namespace McpTriage
