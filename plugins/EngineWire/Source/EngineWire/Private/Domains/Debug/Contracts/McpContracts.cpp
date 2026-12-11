// Copyright (c) 2025 EngineWire Contributors
//
// The assertions a call carries, held from dispatch to its reply: requirements judged when the call is admitted to its
// handler, expectations when it answers. Judging is McpContractsJudge.cpp.

#include "Domains/Debug/Contracts/McpContracts.h"

#include "Dom/JsonValue.h"
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Editor.h"
#include "Misc/EngineVersion.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Misc/ScopeLock.h"

namespace McpContracts
{
namespace
{
constexpr int32 MaxHeld = 256; // a request that never answers must not keep its assertions for the session

struct FHeld
{
    TArray<FString> Expect;
    TArray<FString> Require;
    FOrigin Origin;
    double LogSince = 0.0; // the log clock at dispatch: what logged reads over the call
};

FCriticalSection GMutex;
TMap<FString, FHeld> GHeld;

// Each assertion as a row {assertion, verdict, actual, nextCall}; OutFailed names the failed ones, and with bStrict the
// unknown ones too (a requirement that cannot be observed is not met).
TArray<TSharedPtr<FJsonValue>> JudgeAll(const TArray<FString>& Texts, const TArray<FString>* Warnings, bool bStrict,
                                        TArray<FString>& OutFailed)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();
    for (const FString& Text : Texts)
    {
        TSharedPtr<McpPratt::FNode> Root;
        FString Error;
        FVerdict Verdict;
        Verdict.Verdict = TEXT("unknown");
        if (!IsInGameThread())
        {
            Verdict.Actual = TEXT("the reply came off the game thread, where the editor cannot be read");
        }
        else if (!McpPratt::Parse(Text, Root, Error))
        {
            Verdict.Actual = Error; // the door refuses these; kept for a request that arrived another way
        }
        else
        {
            Verdict = Judge(Root, World, Warnings);
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("assertion"), Text);
        Row->SetStringField(TEXT("verdict"), Verdict.Verdict);
        if (!Verdict.Actual.IsEmpty())
        {
            Row->SetStringField(TEXT("actual"), Verdict.Actual);
        }
        if (Verdict.NextCall.IsValid())
        {
            Row->SetObjectField(TEXT("nextCall"), Verdict.NextCall);
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        if (Verdict.Verdict == TEXT("failed") || (bStrict && (Verdict.Verdict == TEXT("unknown") || Verdict.Verdict == TEXT("deferred"))))
        {
            OutFailed.Add(FString::Printf(TEXT("'%s' %s: %s"), *Text, *Verdict.Verdict, *Verdict.Actual));
        }
    }
    return Rows;
}

// The play test a call makes when what it expected held in the editor (McpPlayTests): whether the game shows it too.
void GeneratePlayTest(const FHeld& Held, const TArray<TSharedPtr<FJsonValue>>& ExpectRows, const TSharedPtr<FJsonObject>& Result)
{
    if (!Held.Origin.bGenerateTest || !Held.Origin.bChangesLevel || !IsInGameThread() || !GEditor)
    {
        return;
    }
    TSharedPtr<FJsonObject> Block = MakeShared<FJsonObject>();
    for (const TSharedPtr<FJsonValue>& Row : ExpectRows)
    {
        const FString Verdict = Row->AsObject()->GetStringField(TEXT("verdict"));
        if (Verdict != TEXT("ok") && Verdict != TEXT("deferred"))
        {
            Block->SetStringField(TEXT("skipped"), TEXT("an expectation did not hold in the editor, so there is nothing yet for the game to keep"));
            Result->SetObjectField(TEXT("playTest"), Block);
            return;
        }
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        Block->SetStringField(TEXT("skipped"), TEXT("Play is running: the call changed the running game, not the level a test plays"));
        Result->SetObjectField(TEXT("playTest"), Block);
        return;
    }
    UWorld* Level = McpHandlerUtils::GetEditorWorld();
    TArray<FString> Unmet;
    TArray<FString> RequireVerdicts;
    for (const TSharedPtr<FJsonValue>& Row : JudgeAll(Held.Require, nullptr, true, Unmet))
    {
        RequireVerdicts.Add(Row->AsObject()->GetStringField(TEXT("verdict")));
    }
    TSharedPtr<FJsonObject> Origin = MakeShared<FJsonObject>();
    Origin->SetStringField(TEXT("capability"), Held.Origin.Capability);
    Origin->SetStringField(TEXT("tool"), Held.Origin.Tool);
    Origin->SetStringField(TEXT("action"), Held.Origin.Action);
    Origin->SetStringField(TEXT("createdAt"), FDateTime::UtcNow().ToIso8601());
    Origin->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
    const McpPlayTests::FSpec Spec = McpPlayTests::FromCall(Level && Level->GetOutermost() ? Level->GetOutermost()->GetName() : FString(),
                                                            Held.Expect, Held.Require, RequireVerdicts, Origin);
    if (Spec.Expect.Num() + Spec.Invariants.Num() == 0)
    {
        Block->SetStringField(TEXT("skipped"), TEXT("no assertion can be judged in the running game"));
        Result->SetObjectField(TEXT("playTest"), Block);
        return;
    }
    FString Path, Error;
    if (!McpPlayTests::Save(Spec, Path, Error))
    {
        Block->SetStringField(TEXT("skipped"), FString::Printf(TEXT("the test could not be written: %s"), *Error));
        Result->SetObjectField(TEXT("playTest"), Block);
        return;
    }
    Block = McpPlayTests::SpecToJson(Spec);
    Block->RemoveField(TEXT("origin"));
    Block->SetStringField(TEXT("path"), Path);
    TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
    Params->SetArrayField(TEXT("ids"), McpHandlerUtils::ToJsonStringArray({Spec.Id}));
    Block->SetObjectField(TEXT("runCall"), McpHandlerUtils::MakeExecuteCall(TEXT("control_editor"), TEXT("run_play_tests"), Params));
    Result->SetObjectField(TEXT("playTest"), Block);
}
} // namespace

void Register(const FString& RequestId, const TArray<FString>& Expect, const TArray<FString>& Require, const FOrigin& Origin)
{
    if (RequestId.IsEmpty() || Expect.Num() + Require.Num() == 0)
    {
        return;
    }
    FScopeLock Lock(&GMutex);
    if (GHeld.Num() >= MaxHeld)
    {
        // ponytail: TMap refills freed slots, so the first entry is only roughly the oldest; a FIFO if this cap ever bites.
        auto Oldest = GHeld.CreateIterator();
        Oldest.RemoveCurrent();
    }
    GHeld.Add(RequestId, FHeld{Expect, Require, Origin, FMcpLogHistory::Now()});
}

bool CarriesLook(const FString& RequestId)
{
    FScopeLock Lock(&GMutex);
    const FHeld* Held = GHeld.Find(RequestId);
    const auto Names = [](const FString& Text) { return Text.Contains(TEXT("looksLike")); };
    return Held && (Held->Expect.ContainsByPredicate(Names) || Held->Require.ContainsByPredicate(Names));
}

bool JudgesLook(const TSharedPtr<McpPratt::FNode>& Node)
{
    return Node.IsValid() && (Node->Op == TEXT("looksLike") || JudgesLook(Node->Args));
}

bool JudgesLook(const TArray<TSharedPtr<McpPratt::FNode>>& Roots)
{
    return Roots.ContainsByPredicate([](const TSharedPtr<McpPratt::FNode>& Root) { return JudgesLook(Root); });
}

bool Admit(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TArray<FString> Require;
    double LogSince = 0.0;
    {
        FScopeLock Lock(&GMutex);
        if (FHeld* Held = GHeld.Find(RequestId))
        {
            Require = Held->Require; // kept: those still true after the call join its play test
            LogSince = Held->LogSince;
        }
    }
    const FLogWindow Window(LogSince);
    if (Require.Num() == 0)
    {
        return true;
    }
    TArray<FString> Unmet;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    const TArray<TSharedPtr<FJsonValue>> Rows = JudgeAll(Require, nullptr, true, Unmet);
    Result->SetArrayField(TEXT("requirements"), Rows);
    if (Unmet.Num() == 0)
    {
        return true;
    }
    // A requirement on the game (inPlay, at, during, eventually) cannot be judged before a call made outside Play: say
    // so, rather than leave it read as false.
    const bool bDeferred = Rows.ContainsByPredicate([](const TSharedPtr<FJsonValue>& Row)
    {
        return Row->AsObject()->GetStringField(TEXT("verdict")) == TEXT("deferred");
    });
    Forget(RequestId); // nothing runs, so nothing is expected of it either
    Bridge.SendAutomationResponse(Socket, RequestId, false,
        FString::Printf(TEXT("Nothing ran: %d of %d requirements are not met: %s%s"), Unmet.Num(), Require.Num(),
                        *FString::Join(Unmet, TEXT("; ")),
                        bDeferred ? TEXT(". A deferred one reads the game, which is not playing: require it in Play, or put it in options.expect, which judges it once the game runs.") : TEXT("")),
        Result, TEXT("PRECONDITION_FAILED"));
    return false;
}

void AddExpectations(const FString& RequestId, TSharedPtr<FJsonObject>& Result)
{
    FHeld Held;
    {
        FScopeLock Lock(&GMutex);
        GHeld.RemoveAndCopyValue(RequestId, Held);
    }
    if (Held.Expect.Num() == 0)
    {
        return;
    }
    if (!Result.IsValid())
    {
        Result = MakeShared<FJsonObject>();
    }
    TArray<FString> Said;
    FString Text;
    const TArray<TSharedPtr<FJsonValue>>* Existing = nullptr;
    if (Result->TryGetArrayField(TEXT("warnings"), Existing))
    {
        for (const TSharedPtr<FJsonValue>& Warning : *Existing)
        {
            if (Warning.IsValid() && Warning->TryGetString(Text))
            {
                Said.Add(Text);
            }
        }
    }
    // A placement the handler judged itself stays in its own field (the change watch does not repeat it): a spawn's
    // placementWarning, a batch's results[].placementWarning.
    TArray<TSharedPtr<FJsonObject>> Placed = {Result};
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (Result->TryGetArrayField(TEXT("results"), Rows))
    {
        for (const TSharedPtr<FJsonValue>& Row : *Rows)
        {
            const TSharedPtr<FJsonObject>* Object = nullptr;
            if (Row.IsValid() && Row->TryGetObject(Object))
            {
                Placed.Add(*Object);
            }
        }
    }
    for (const TSharedPtr<FJsonObject>& Object : Placed)
    {
        if (Object.IsValid() && Object->TryGetStringField(TEXT("placementWarning"), Text) && !Text.IsEmpty())
        {
            Said.Add(Text);
        }
    }
    TArray<FString> Failed;
    const FLogWindow Window(Held.LogSince);
    const TArray<TSharedPtr<FJsonValue>> Verdicts = JudgeAll(Held.Expect, &Said, false, Failed);
    Result->SetArrayField(TEXT("expectations"), Verdicts);
    if (Failed.Num() > 0)
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(
            TEXT("%d of %d expectations failed; the call itself succeeded (expectations[] says what was found)."), Failed.Num(), Held.Expect.Num()));
    }
    GeneratePlayTest(Held, Verdicts, Result);
}

void Forget(const FString& RequestId)
{
    FScopeLock Lock(&GMutex);
    GHeld.Remove(RequestId);
}
} // namespace McpContracts
