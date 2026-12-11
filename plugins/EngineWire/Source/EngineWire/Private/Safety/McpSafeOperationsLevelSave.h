#pragma once

#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Safety/McpSafeOperationsLog.h"

#include "CoreGlobals.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"

namespace McpSafeOperations
{
// The longest full .umap path a level save attempts; save_as refuses a longer one with a reply naming it.
inline constexpr int32 McpMaxMapFilePathLength = 240;

// A level the editor holds only in memory: an unsaved map (/Temp/Untitled_N) or a transient world. A saved
// level's own name may contain "Untitled".
inline bool McpIsUnsavedLevelPath(const FString& PackagePath)
{
    return PackagePath.StartsWith(TEXT("/Temp/")) || PackagePath.StartsWith(TEXT("/Engine/Transient"));
}

// The unsaved Open World template: saving it as a new package fails on its private template references and then
// asserts in the world partition subsystem, so save_as and export_level refuse it before touching it.
inline bool McpIsUnsavedWorldPartitionTemplate(const UWorld* World)
{
    return World->GetWorldPartition() && McpIsUnsavedLevelPath(World->GetOutermost()->GetName());
}

// Why the package save in McpSafeLevelSave refused the level, as the engine logs it while SaveLevel runs: its reason
// ("Illegal reference to private object ... (private object belongs to an external map)") went only to the Output Log,
// and a caller told to read that log could not act on it. Registered with GLog for one save only.
class FMcpLevelSaveReasonCapture : public FOutputDevice
{
public:
    FMcpLevelSaveReasonCapture() { if (GLog) GLog->AddOutputDevice(this); }
    virtual ~FMcpLevelSaveReasonCapture() override { if (GLog) GLog->RemoveOutputDevice(this); }
    virtual bool CanBeUsedOnAnyThread() const override { return true; }
    virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
    virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
    {
        const ELogVerbosity::Type Severity = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
        if (!V || Severity > ELogVerbosity::Warning) return;
        // EngineWire's own lines only repeat that the save failed.
        const FString Name = Category.ToString();
        if (Name.StartsWith(TEXT("LogEngineWire")) || Name.StartsWith(TEXT("LogMcp"))) return;
        FString Line = FString(V).TrimStartAndEnd();
        // "Can't save '<file on disk>': <cause>": the cause is what the caller acts on, and the file path told a
        // caller where the project lives.
        static const TCHAR* CantSave = TEXT("Can't save '");
        if (Line.StartsWith(CantSave))
        {
            const int32 CauseAt = Line.Find(TEXT("': "), ESearchCase::CaseSensitive, ESearchDir::FromStart, FCString::Strlen(CantSave));
            if (CauseAt != INDEX_NONE)
            {
                FScopeLock Lock(&Guard);
                Cause = Line.RightChop(CauseAt + 3);
                return;
            }
        }
        // Another refusal, kept only when no "Can't save" line names one; the first line of a multi-line diagnostic.
        int32 LineEnd = INDEX_NONE;
        if (Line.FindChar(TEXT('\n'), LineEnd)) Line.LeftInline(LineEnd);
        Line.TrimEndInline();
        FScopeLock Lock(&Guard);
        if (FirstOther.IsEmpty() && !Line.IsEmpty()) FirstOther = Line;
    }
    // The cause the save logged, or empty when it logged none.
    FString Reason()
    {
        if (GLog) GLog->FlushThreadedLogs();
        FScopeLock Lock(&Guard);
        return Cause.IsEmpty() ? FirstOther : Cause;
    }

private:
    FCriticalSection Guard;
    FString Cause;
    FString FirstOther;
};

// OutFailureReason, when given, is set on a failed package save to the cause the engine logged (empty when it
// logged none), so a reply can name it.
inline bool McpSafeLevelSave(ULevel* Level, const FString& FullPath, int32 MaxRetries = 5, FString* OutFailureReason = nullptr)
{
    if (!Level)
    {
        UE_LOG(LogMcpSafeOperations, Error, TEXT("McpSafeLevelSave: Level is null"));
        return false;
    }

    if (McpIsUnsavedLevelPath(FullPath))
    {
        UE_LOG(LogMcpSafeOperations, Error,
            TEXT("McpSafeLevelSave: Cannot save transient level: %s. Use save_as with a valid path."),
            *FullPath);
        return false;
    }

    FString PackagePath = FullPath;
    if (!PackagePath.StartsWith(TEXT("/Game/")))
    {
        if (PackagePath.StartsWith(TEXT("/")))
        {
            UE_LOG(LogMcpSafeOperations, Error,
                TEXT("McpSafeLevelSave: Invalid path (not under /Game/): %s"), *PackagePath);
            return false;
        }
        PackagePath = McpRootedContentPath(PackagePath);
    }

    if (PackagePath.Contains(TEXT("//")))
    {
        UE_LOG(LogMcpSafeOperations, Error,
            TEXT("McpSafeLevelSave: Path contains double slashes: %s"), *PackagePath);
        return false;
    }

    if (PackagePath.Contains(TEXT(".")))
    {
        PackagePath = PackagePath.Left(PackagePath.Find(TEXT(".")));
    }

    // As McpSafeAssetSave: a path-restricted caller saves only a level inside its prefixes.
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(PackagePath))
    {
        UE_LOG(LogMcpSafeOperations, Error,
            TEXT("McpSafeLevelSave: %s is outside the caller's allowed paths and was not saved."), *PackagePath);
        return false;
    }

    {
        FString AbsoluteFilePath;
        if (FPackageName::TryConvertLongPackageNameToFilename(PackagePath, AbsoluteFilePath,
            FPackageName::GetMapPackageExtension()))
        {
            AbsoluteFilePath = FPaths::ConvertRelativePathToFull(AbsoluteFilePath);
            if (AbsoluteFilePath.Len() > McpMaxMapFilePathLength)
            {
                UE_LOG(LogMcpSafeOperations, Error,
                    TEXT("McpSafeLevelSave: Path too long (%d chars, max %d): %s"),
                    AbsoluteFilePath.Len(), McpMaxMapFilePathLength, *AbsoluteFilePath);
                UE_LOG(LogMcpSafeOperations, Error,
                    TEXT("McpSafeLevelSave: Use a shorter path or enable Windows long paths"));
                return false;
            }
        }
    }

    {
        FString ExistingLevelFilename;
        bool bLevelExists = false;

        if (FPackageName::TryConvertLongPackageNameToFilename(PackagePath, ExistingLevelFilename,
            FPackageName::GetMapPackageExtension()))
        {
            FString AbsolutePath = FPaths::ConvertRelativePathToFull(ExistingLevelFilename);
            bLevelExists = IFileManager::Get().FileExists(*AbsolutePath);
        }

        if (!bLevelExists)
        {
            bLevelExists = FPackageName::DoesPackageExist(PackagePath);
        }

        if (bLevelExists)
        {
            // The level's own package, not its world's: a streaming sublevel's world is the open level
            // that streams it in, which refused every save of a sublevel as a save over another level.
            const FString OwnLevelPath = Level->GetOutermost()->GetName();
            if (OwnLevelPath.Equals(PackagePath, ESearchCase::IgnoreCase))
            {
                UE_LOG(LogMcpSafeOperations, Log,
                    TEXT("McpSafeLevelSave: Overwriting existing level: %s"), *PackagePath);
            }
            else
            {
                UE_LOG(LogMcpSafeOperations, Warning,
                    TEXT("McpSafeLevelSave: Level already exists at %s (this level is %s)"),
                    *PackagePath, *OwnLevelPath);
                return false;
            }
        }
    }

    FlushRenderingCommands();
    FPlatformProcess::Sleep(0.050f);

    FString SaveFilename;
    if (!FPackageName::TryConvertLongPackageNameToFilename(PackagePath, SaveFilename,
        FPackageName::GetMapPackageExtension()))
    {
        UE_LOG(LogMcpSafeOperations, Error,
            TEXT("McpSafeLevelSave: Failed to convert package path to filename: %s"), *PackagePath);
        return false;
    }

    // Unattended for the same reason as McpSafeAssetSave: a failed save's dialog
    // would block the game thread with nobody there to close it.
    bool bSaveSucceeded = false;
    {
        TGuardValue<bool> UnattendedSave(GIsRunningUnattendedScript, true);
        FMcpLevelSaveReasonCapture SaveLog;
        bSaveSucceeded = FEditorFileUtils::SaveLevel(Level, *SaveFilename);
        if (!bSaveSucceeded && OutFailureReason)
        {
            *OutFailureReason = SaveLog.Reason();
        }
    }
    if (bSaveSucceeded)
    {
        // The file can land a moment after SaveLevel returns: poll with growing delays, the last round after a flush.
        const FString AbsoluteSaveFilename = FPaths::ConvertRelativePathToFull(SaveFilename);
        const int32 ActualRetries = FMath::Clamp(MaxRetries, 1, 10);
        const float RetryDelays[] = { 0.05f, 0.10f, 0.25f, 0.50f, 1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 3.5f };
        for (int32 Retry = 0; Retry <= ActualRetries; ++Retry)
        {
            if (Retry == ActualRetries)
            {
                FlushRenderingCommands();
            }
            FPlatformProcess::Sleep(Retry == ActualRetries ? 0.5f : RetryDelays[Retry]);
            if (IFileManager::Get().FileExists(*AbsoluteSaveFilename) || FPackageName::DoesPackageExist(PackagePath))
            {
                UE_LOG(LogMcpSafeOperations, Log, TEXT("McpSafeLevelSave: Successfully saved level: %s"), *PackagePath);
                return true;
            }
        }
        UE_LOG(LogMcpSafeOperations, Error,
            TEXT("McpSafeLevelSave: Save reported success but file not found after %d retries: %s"),
            ActualRetries, *AbsoluteSaveFilename);
    }

    UE_LOG(LogMcpSafeOperations, Error, TEXT("McpSafeLevelSave: Failed to save level: %s"), *PackagePath);
    return false;
}


}
