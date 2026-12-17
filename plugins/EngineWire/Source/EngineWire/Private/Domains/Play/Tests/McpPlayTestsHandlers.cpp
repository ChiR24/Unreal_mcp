// Copyright (c) 2025 EngineWire Contributors
//
// control_editor run_play_tests, list_play_tests and delete_play_test (McpPlayTests.h).

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

namespace McpPlayTests
{
bool HandleRun(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TArray<FSpec> Specs;
    FString Error;
    const TArray<FString> Ids = McpHandlerUtils::GetStringArrayField(Payload, TEXT("ids"));
    // assertions: what should hold in the running game, judged now in one Play session of the open level (did the logic
    // just written run?), without an earlier call having made a test; keep true also keeps them as a test of that level.
    const TArray<FString> Inline = McpHandlerUtils::GetStringArrayField(Payload, TEXT("assertions"));
    bool bKeep = false;
    TArray<FResult> Unloaded; // kept tests of the open level whose file does not load: each an error result
    if (Inline.Num() > 0)
    {
        if (Ids.Num() > 0)
        {
            Bridge.SendAutomationError(Socket, RequestId, TEXT("ids runs kept tests and assertions judges new ones: pass one of them."), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        TSharedPtr<FJsonObject> Origin = MakeShared<FJsonObject>();
        Origin->SetStringField(TEXT("capability"), TEXT("control_editor.run_play_tests"));
        Origin->SetStringField(TEXT("createdAt"), FDateTime::UtcNow().ToIso8601());
        FSpec Spec = FromCall(OpenLevel(), Inline, {}, {}, Origin);
        // An assertion the run cannot judge is the caller's to fix: run without it, the run could pass on the rest.
        if (Spec.Dropped.Num() > 0)
        {
            TArray<FString> Why;
            for (const FDropped& Each : Spec.Dropped)
            {
                Why.Add(FString::Printf(TEXT("'%s': %s"), *Each.Assertion, *Each.Why));
            }
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%d assertion(s) cannot be judged in the running game: %s"),
                                                                          Spec.Dropped.Num(), *FString::Join(Why, TEXT("; "))), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        const TArray<TSharedPtr<FJsonValue>>* Spawns = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Inputs = nullptr;
        if ((Payload->TryGetArrayField(TEXT("spawn"), Spawns) && !ReadSpawns(Spawns, Spec.Spawns, Error)) ||
            (Payload->TryGetArrayField(TEXT("input"), Inputs) && !ReadInputs(Inputs, Spec.Inputs, Error)))
        {
            Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
            return true;
        }
        AssignId(Spec);
        bKeep = GetJsonBoolField(Payload, TEXT("keep"), false);
        Specs.Add(MoveTemp(Spec));
    }
    else if (Payload->HasField(TEXT("spawn")) || Payload->HasField(TEXT("input")))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("spawn and input go with assertions: they bring the actors and the presses those judge (a kept test keeps its own)."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    else if (Ids.Num() > 0)
    {
        for (const FString& Id : Ids)
        {
            FSpec Spec;
            if (!Load(Id, Spec, Error))
            {
                Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("TEST_NOT_FOUND"));
                return true;
            }
            Specs.Add(MoveTemp(Spec));
        }
    }
    else
    {
        // Every test of the open level; one whose file no longer loads (a level of unknown name included) is an error
        // result, so the regression it guards is not read as passed.
        const FString Level = OpenLevel();
        TArray<FUnloadable> Unloadable;
        for (FSpec& Spec : LoadAll(Unloadable))
        {
            if (Spec.Level == Level)
            {
                Specs.Add(MoveTemp(Spec));
            }
        }
        for (const FUnloadable& Each : Unloadable)
        {
            if (Each.Level.IsEmpty() || Each.Level == Level)
            {
                FResult& Result = Unloaded.AddDefaulted_GetRef();
                Result.Id = Each.Id;
                Result.Verdict = TEXT("error");
                Result.Message = FString::Printf(TEXT("Error: the kept test does not load, so it was not run: %s"), *Each.Error);
            }
        }
        if (Specs.Num() + Unloaded.Num() == 0)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No play test is kept for the open level %s (an execute "
                "that changes the level with options.expect makes one)."), *Level), TEXT("TEST_NOT_FOUND"));
            return true;
        }
    }
    if (Specs.Num() > 32)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("At most 32 play tests run in one call."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    for (FSpec& Spec : Specs)
    {
        if (Payload->HasField(TEXT("holdSeconds")))
        {
            Spec.HoldSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("holdSeconds")), Spec.WarmupSeconds, 60.0);
        }
        if (Payload->HasField(TEXT("fps")))
        {
            Spec.Fps = FMath::Clamp(GetJsonNumberField(Payload, TEXT("fps")), 10.0, 120.0);
        }
    }
    // Kept as run, with the hold and step this call gives, so later runs judge what this one proved.
    FString KeptId, NotKeptWhy;
    if (bKeep)
    {
        // A test of a level never saved is not kept; the run still judges its assertions.
        NotKeptWhy = WhyNotKeepable(Specs[0].Level);
        if (NotKeptWhy.IsEmpty())
        {
            FString KeptPath;
            if (!Save(Specs[0], KeptPath, Error))
            {
                Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("SAVE_FAILED"));
                return true;
            }
            KeptId = Specs[0].Id;
        }
    }
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    const bool bStarted = Run(Specs, [WeakBridge, RequestId, Socket, bKeep, KeptId, NotKeptWhy, Unloaded](const TArray<FResult>& Ran) {
        UEngineWireSubsystem* Self = WeakBridge.Get();
        if (!Self)
        {
            return;
        }
        // The run ends on a later tick (its Play session over): the reply goes inside the request's brackets again (its
        // principal, change watch, undo block, journal), which a reply sent straight from here would skip.
        Self->RunLatentReply(RequestId, TEXT("control_editor run_play_tests"), [Self, RequestId, Socket, bKeep, KeptId, NotKeptWhy, Unloaded, Ran]() {
            TArray<FResult> Results = Ran;
            Results.Append(Unloaded);
            TMap<FString, int32> Counts;
            TArray<TSharedPtr<FJsonValue>> Rows;
            for (const FResult& Result : Results)
            {
                ++Counts.FindOrAdd(Result.Verdict);
                Rows.Add(MakeShared<FJsonValueObject>(ResultToJson(Result)));
            }
            TSharedPtr<FJsonObject> Reply = McpHandlerUtils::CreateResultObject();
            Reply->SetArrayField(TEXT("results"), Rows);
            TSharedPtr<FJsonObject> Summary = MakeShared<FJsonObject>();
            for (const TCHAR* Verdict : {TEXT("pass"), TEXT("fail"), TEXT("inconclusive"), TEXT("error"), TEXT("not_run")})
            {
                Summary->SetNumberField(Verdict, Counts.FindRef(Verdict));
            }
            Reply->SetObjectField(TEXT("summary"), Summary);
            if (bKeep)
            {
                Reply->SetBoolField(TEXT("kept"), !KeptId.IsEmpty());
                if (!KeptId.IsEmpty())
                {
                    Reply->SetStringField(TEXT("keptId"), KeptId);
                }
                else
                {
                    Reply->SetStringField(TEXT("notKeptWhy"), NotKeptWhy);
                }
            }
            const int32 Passed = Counts.FindRef(TEXT("pass"));
            Reply->SetStringField(TEXT("verdict"), Passed == Results.Num() ? TEXT("pass") : Counts.FindRef(TEXT("fail")) > 0 ? TEXT("fail")
                                                    : Counts.FindRef(TEXT("error")) > 0 ? TEXT("error") : TEXT("inconclusive"));
            McpHandlerUtils::MarkNoAssetsChanged(Reply);
            Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d of %d play test(s) passed."), Passed, Results.Num()), Reply);
        });
    }, Error, RequestId);
    if (!bStarted)
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, McpHandlerUtils::IsPlaySessionRunning() ? TEXT("PIE_ACTIVE") : TEXT("PLAYTEST_RUNNING"));
    }
    return true;
}

bool HandleList(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString Level = GetJsonStringField(Payload, TEXT("level"));
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<FUnloadable> Unloadable;
    for (const FSpec& Spec : LoadAll(Unloadable))
    {
        if (Level.IsEmpty() || Spec.Level.Equals(Level, ESearchCase::IgnoreCase))
        {
            Rows.Add(MakeShared<FJsonValueObject>(SpecToJson(Spec)));
        }
    }
    TArray<TSharedPtr<FJsonValue>> Broken;
    for (const FUnloadable& Each : Unloadable)
    {
        if (Level.IsEmpty() || Each.Level.IsEmpty() || Each.Level.Equals(Level, ESearchCase::IgnoreCase))
        {
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("id"), Each.Id);
            Row->SetStringField(TEXT("level"), Each.Level);
            Row->SetStringField(TEXT("error"), Each.Error);
            Broken.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    TSharedPtr<FJsonObject> Reply = McpHandlerUtils::CreateResultObject();
    Reply->SetArrayField(TEXT("tests"), Rows);
    Reply->SetArrayField(TEXT("unloadable"), Broken);
    Reply->SetStringField(TEXT("folder"), Folder());
    Reply->SetStringField(TEXT("openLevel"), OpenLevel());
    McpHandlerUtils::MarkNoAssetsChanged(Reply);
    Bridge.SendAutomationResponse(Socket, RequestId, true, Broken.Num() > 0
        ? FString::Printf(TEXT("%d play test(s) kept; %d more do not load (unloadable)."), Rows.Num(), Broken.Num())
        : FString::Printf(TEXT("%d play test(s) kept."), Rows.Num()), Reply);
    return true;
}

bool HandleDelete(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString Id = GetJsonStringField(Payload, TEXT("id"));
    FString Error;
    if (!Delete(Id, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("TEST_NOT_FOUND"));
        return true;
    }
    TSharedPtr<FJsonObject> Reply = McpHandlerUtils::CreateResultObject();
    Reply->SetStringField(TEXT("id"), Id);
    McpHandlerUtils::MarkNoAssetsChanged(Reply);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Deleted play test %s."), *Id), Reply);
    return true;
}
} // namespace McpPlayTests
