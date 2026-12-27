// McpDailyCalls.h — one test of the daily calls: runs its scripts as a client's run_script does, finds what they made and takes
// it away again (McpDailyCallsTests.cpp, McpDailyAssetsTests.cpp, McpDailyPlayTests.cpp).
#pragma once

#include "Domains/Scripts/McpScript.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"

// One test's name (DAILY in its scripts): its actors are <name>_A and the like, its assets are in /Game/<name>. Both go at its end.
struct FMcpDaily
{
    explicit FMcpDaily(FAutomationTestBase& InTest) : Test(InTest) {}

    ~FMcpDaily()
    {
        bStops = false; // what takes the assets away is a script too
        for (const TCHAR* End : {TEXT("_A"), TEXT("_B"), TEXT("_E"), TEXT("_P"), TEXT("_Q"), TEXT("_S")})
        {
            if (AActor* Left = Actor<AActor>(End))
            {
                World->EditorDestroyActor(Left, false);
            }
        }
        GEditor->ResetTransaction(FText::FromString(TEXT("daily calls test")));
        TakeAway(TEXT("/Game/DAILY"));
        if (!bHadShared)
        {
            TakeAway(Shared);
        }
        World->GetOutermost()->SetDirtyFlag(bWasDirty);
    }

    /** Path as a script names it: Start puts this test's name in for DAILY, and in any case, so a name put in already doubles. */
    void TakeAway(const FString& Path)
    {
        const FString Folder = FPackageName::LongPackageNameToFilename(Path.Replace(TEXT("DAILY"), *Name));
        if (IFileManager::Get().DirectoryExists(*Folder))
        {
            Run(*FString::Printf(TEXT(R"((asset.delete :paths (list "%s") :force true))"), *Path), {TEXT("asset.delete")});
            IFileManager::Get().DeleteDirectory(*Folder, false, true);
        }
    }

    /** Runs Script to its end (Start, Finish): for one with no step that answers later. */
    FString Run(const TCHAR* Script, const TArray<FString>& Asks = TArray<FString>())
    {
        Start(Script, Asks);
        return Finish();
    }

    /** Starts Script as run_script does for a caller with every scope; Asks names its steps that ask for consent. */
    void Start(const TCHAR* Script, const TArray<FString>& Asks = TArray<FString>())
    {
        UEngineWireSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
        FMcpCapabilityPrincipal Owner;
        Owner.Identity = TEXT("test:daily");
        Owner.Scopes = {EMcpCapabilityScope::Admin};
        Owner.bAuthenticated = true;
        McpPrequeueGate::RememberRequestPrincipal(Name, Owner);
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("subAction"), TEXT("run_script"));
        Payload->SetStringField(TEXT("script"), FString(Script).Replace(TEXT("DAILY"), *Name));
        Payload->SetNumberField(TEXT("deadlineMs"), 60000);
        if (Asks.Num() > 0)
        {
            Payload->SetArrayField(TEXT("destructive"), McpHandlerUtils::ToJsonStringArray(Asks));
        }
        const auto Call = [&] { Subsystem->RunHandlerInProcess(Name, TEXT("system_control"), Payload, nullptr); };
        FMcpResponseCaptureRegistry::Get().Begin(Name, false);
        Subsystem->IsProcessingAutomationRequest() ? Call() : Subsystem->RunLatentReply(Name, TEXT("system_control run_script"), Call);
    }

    /** True once the script that was started has answered. */
    bool IsDone() const { return FMcpResponseCaptureRegistry::Get().HasReply(Name); }

    /** The values the script returned, in one line; the test fails when it was refused or stopped. Of one that is to stop
     *  (bStops), what the refusal said. */
    FString Finish()
    {
        const FMcpCapturedResponse Reply = FMcpResponseCaptureRegistry::Get().End(Name);
        McpPrequeueGate::ForgetRequestPrincipal(Name);
        if (Reply.ErrorCode == TEXT("SCRIPT_UNAVAILABLE"))
        {
            bOff = true;
            Test.AddWarning(TEXT("Not run: a script needs the native MCP gateway, which is off in this editor (bEnableNativeMCP)."));
            return FString();
        }
        ErrorCode = Reply.ErrorCode;
        Changed = McpHandlerUtils::GetStringArrayField(Reply.Result, TEXT("changedPackages"));
        Warnings = McpHandlerUtils::GetStringArrayField(Reply.Result, TEXT("warnings"));
        Test.TestTrue(FString::Printf(TEXT("%s (%s)"), bStops ? TEXT("the script stops") : TEXT("every step runs"), *Reply.Message), Reply.bSuccess != bStops);
        FString Said = bStops ? Reply.Message : FString();
        const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
        if (Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("returned"), Values))
        {
            for (const TSharedPtr<FJsonValue>& Value : *Values)
            {
                Said += (Said.IsEmpty() ? TEXT("") : TEXT(" ")) + (Value->Type == EJson::String ? Value->AsString() : FString::Printf(TEXT("%g"), Value->AsNumber()));
            }
        }
        return Said;
    }

    /** The level's actor labelled <name><End>; End is one of those the test's end takes away. */
    template <typename T>
    T* Actor(const TCHAR* End) const
    {
        return Cast<T>(FindActorByNameInWorldForMcp(World, Name + End, true));
    }

    template <typename T>
    T* Asset(const TCHAR* Prefix) const
    {
        return LoadObject<T>(nullptr, *FString::Printf(TEXT("/Game/%s/%s%s.%s%s"), *Name, Prefix, *Name, Prefix, *Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    }

    FAutomationTestBase& Test;
    const FString Name = TEXT("McpDaily_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    UWorld* const World = GEditor->GetEditorWorldContext().World();
    const bool bWasDirty = World->GetOutermost()->IsDirty();
    const FString Shared = TEXT("/Game/EngineWire"); // the materials the models of a project share, made by the first call that needs one
    const bool bHadShared = IFileManager::Get().DirectoryExists(*FPackageName::LongPackageNameToFilename(Shared));
    bool bOff = false;
    bool bStops = false; // a script that is to stop: ErrorCode says over what
    FString ErrorCode;
    TArray<FString> Changed; // the packages the last script says it changed
    TArray<FString> Warnings; // and what it was warned of
};
#endif
