#include "Domains/LevelStructure/McpLevelStructureActions.h"
#include "Domains/SystemControl/McpSystemProcessRun.h"
#include "Safety/McpSafeOperationsMapLoad.h"
#include "Core/Journal/McpChangeJournal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "FileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Paths.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "WorldPartition/WorldPartition.h"

// build_hlods: the World Partition HLOD build the editor's Build > Build HLODs runs. The editor runs it as an external
// WorldPartitionBuilderCommandlet process behind a modal progress dialog, so it holds the editor for the whole build
// and only that dialog can stop it. This runs the same commandlet with the same arguments as a child process the call
// owns: the level is closed while the builder writes its HLOD actors (as the editor closes it), the editor stays
// responsive, the call answers once the builder has ended and the level is open again, and a cancel stops the builder.
namespace McpLevelStructure
{
namespace
{
bool GHlodBuildRunning = false;

TArray<TSharedPtr<FJsonValue>> TailOf(const TArray<FString>& Lines)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Line : Lines)
    {
        Out.Add(MakeShared<FJsonValueString>(Line));
    }
    return Out;
}

// The builder renders HLOD meshes and textures, so it starts with the rendering the editor itself was started with: the
// same RHI, and an editor rendering off screen or on a software Vulkan device (a build machine with no display or GPU)
// has a builder that does too. Without them that builder fails to create its device and builds nothing.
FString RenderingSwitches()
{
    static const TCHAR* const Switches[] = { TEXT("vulkan"), TEXT("d3d11"), TEXT("d3d12"), TEXT("dx11"), TEXT("dx12"),
        TEXT("metal"), TEXT("sm5"), TEXT("sm6"), TEXT("RenderOffScreen"), TEXT("AllowSoftwareRendering") };
    FString Out;
    for (const TCHAR* Switch : Switches)
    {
        if (FParse::Param(FCommandLine::Get(), Switch))
        {
            Out += FString::Printf(TEXT(" -%s"), Switch);
        }
    }
    return Out;
}

// Engine content the editor dirtied itself (a shader recompile marks every engine material changed) is never saved and
// is not what the builder reads changes from.
// The mount point comes without its slashes ("Engine", a plugin's name): compared with "/Engine/" it never matched, so
// every engine package the editor dirtied refused the build.
bool IsEngineContent(const FString& PackageName)
{
    const FString Mount = FPackageName::GetPackageMountPoint(PackageName).ToString();
    if (Mount == TEXT("Engine"))
    {
        return true;
    }
    const TSharedPtr<IPlugin> Plugin = Mount.IsEmpty() ? nullptr : IPluginManager::Get().FindPlugin(Mount);
    return Plugin.IsValid() && Plugin->GetLoadedFrom() == EPluginLoadedFrom::Engine;
}

// The packages a build reads from disk: every unsaved change would be missing from it, and closing the level drops the
// level's own.
TArray<FString> UnsavedPackages()
{
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    TArray<UPackage*> Content;
    FEditorFileUtils::GetDirtyContentPackages(Content);
    Dirty.Append(Content);
    TArray<FString> Names;
    for (const UPackage* Package : Dirty)
    {
        if (Package && Package->IsDirty() && !IsEngineContent(Package->GetName()))
        {
            Names.Add(Package->GetName());
        }
    }
    return Names;
}

// After the builder: the asset registry learns the HLOD actors it wrote, then the level opens again.
bool CanReopen(TWeakObjectPtr<UWorld> Waiting, uint64 Before)
{
    return Waiting.IsValid() && Waiting.Get() == McpHandlerUtils::GetEditorWorld() && !McpHandlerUtils::IsPlaySessionRunning()
        && !Waiting->GetOutermost()->IsDirty() && Before == McpChangeJournal::LatestSeq() && UnsavedPackages().IsEmpty();
}

bool ReopenLevel(const FString& MapPackageName)
{
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.ScanModifiedAssetFiles({MapPackageName});
    AssetRegistry.ScanPathsSynchronous({ULevel::GetExternalActorsPath(MapPackageName)}, true);
    return McpSafeOperations::McpSafeLoadMap(MapPackageName, true);
}
}

bool HandleBuildHlods(UEngineWireSubsystem* Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FString Mode = TEXT("build");
    Payload->TryGetStringField(TEXT("mode"), Mode);
    const bool bDelete = Mode.Equals(TEXT("delete"), ESearchCase::IgnoreCase);
    if (!bDelete && !Mode.Equals(TEXT("build"), ESearchCase::IgnoreCase))
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("mode must be build or delete, got '%s'. "
            "Nothing was run."), *Mode), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    const auto Refuse = [&](const TCHAR* Message, const TCHAR* Code)
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s Nothing was run."), Message), Code);
        return true;
    };
    if (!World)
    {
        return Refuse(TEXT("No level is open in the editor."), TEXT("EDITOR_WORLD_NOT_AVAILABLE"));
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        return Refuse(TEXT("Play is running: stop it first (control_editor stop)."), TEXT("PIE_ACTIVE"));
    }
    if (GHlodBuildRunning)
    {
        return Refuse(TEXT("An HLOD build is already running; wait for it to end or cancel it."), TEXT("HLOD_BUILD_RUNNING"));
    }
    if (!World->GetWorldPartition())
    {
        return Refuse(TEXT("The open level has no World Partition; HLODs are built for World Partition levels ")
            TEXT("(manage_level_structure enable_world_partition)."), TEXT("WORLD_PARTITION_NOT_ENABLED"));
    }
    if (World->GetPackage()->HasAnyPackageFlags(PKG_NewlyCreated))
    {
        return Refuse(TEXT("The open level was never saved; save it first (manage_level save)."), TEXT("LEVEL_NOT_SAVED"));
    }
    const TArray<FString> Unsaved = UnsavedPackages();
    if (Unsaved.Num() > 0)
    {
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        Details->SetArrayField(TEXT("unsavedPackages"), McpHandlerUtils::ToJsonStringArray(Unsaved));
        Subsystem->SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%d package(s) have unsaved changes, "
            "%s first: the builder reads the saved files, and the level is closed while it runs. Save them (manage_level save, "
            "manage_asset save_all) and call again. Nothing was run."), Unsaved.Num(), *Unsaved[0]), Details, TEXT("UNSAVED_CHANGES"));
        return true;
    }

    const FString MapPackageName = World->GetPackage()->GetLoadedPath().GetPackageName();
    const FString Stamp = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString RunLogPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir() / TEXT("WorldPartition") / (TEXT("MCP-HLODs-") + Stamp + TEXT(".log")));
    const FString ProjectPath = FPaths::IsProjectFilePathSet() ? FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()) : FString(FApp::GetProjectName());
    // The arguments FWorldPartitionEditorModule::BuildHLODs and RunCommandletAsExternalProcess pass.
    const FString Params = FString::Printf(TEXT("\"%s\" -BaseDir=\"%s\" -Unattended -RunningFromUnrealEd -AbsLog=\"%s\" %s ")
        TEXT("-run=WorldPartitionBuilderCommandlet -Builder=WorldPartitionHLODsBuilder %s"), *ProjectPath, FPlatformProcess::BaseDir(),
        *RunLogPath, *MapPackageName, bDelete ? TEXT("-DeleteHLODs") : *(TEXT("-SetupHLODs -BuildHLODs -AllowCommandletRendering") + RenderingSwitches()));

    // The builder writes this level's packages: the editor lets go of them first, as its own build does.
    GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllAssetEditors();
    UWorld* WaitingWorld = UEditorLoadingAndSavingUtils::NewBlankMap(false);
    if (!WaitingWorld)
    {
        return Refuse(TEXT("The level could not be closed for the build."), TEXT("LEVEL_CLOSE_FAILED"));
    }
    const TWeakObjectPtr<UWorld> Waiting(WaitingWorld);
    const uint64 Before = McpChangeJournal::LatestSeq();
    const TWeakObjectPtr<UEngineWireSubsystem> WeakSubsystem(Subsystem);
    FString StartError;
    const TSharedPtr<FMonitoredProcess> Process = McpProcessRun::Start(FPlatformProcess::ExecutablePath(), Params, FString(),
        [WeakSubsystem, RequestId, Socket, MapPackageName, RunLogPath, bDelete, Waiting, Before](const McpProcessRun::FEnded& Ended)
        {
            GHlodBuildRunning = false;
            UEngineWireSubsystem* Self = WeakSubsystem.Get();
            if (!Self)
            {
                return;
            }
            Self->RunLatentReply(RequestId, TEXT("manage_level_structure build_hlods"), [Self, RequestId, Socket, MapPackageName, RunLogPath, bDelete, Waiting, Before, Ended]()
            {
                const bool bReopened = CanReopen(Waiting, Before) && ReopenLevel(MapPackageName);
                TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
                Resp->SetStringField(TEXT("levelPath"), MapPackageName);
                Resp->SetStringField(TEXT("mode"), bDelete ? TEXT("delete") : TEXT("build"));
                Resp->SetStringField(TEXT("builderResult"), Ended.Result);
                Resp->SetNumberField(TEXT("returnCode"), Ended.ReturnCode);
                Resp->SetNumberField(TEXT("durationSeconds"), Ended.Seconds);
                Resp->SetStringField(TEXT("logPath"), RunLogPath);
                Resp->SetBoolField(TEXT("reopened"), bReopened);
                const FString Reopen = bReopened ? FString(TEXT("the level is open again"))
                    : FString::Printf(TEXT("the level could not be opened again; open it with manage_level load levelPath %s"), *MapPackageName);
                if (Ended.Result == TEXT("Completed"))
                {
                    Self->SendAutomationResponse(Socket, RequestId, bReopened, FString::Printf(TEXT("HLODs %s in %.0f s; %s."),
                        bDelete ? TEXT("deleted") : TEXT("built"), Ended.Seconds, *Reopen), Resp, bReopened ? FString() : TEXT("LEVEL_REOPEN_FAILED"));
                    return;
                }
                Resp->SetArrayField(TEXT("logTail"), TailOf(Ended.Tail));
                const bool bCancelled = Ended.Result == TEXT("Canceled");
                Self->SendAutomationResponse(Socket, RequestId, false, bCancelled
                    ? FString::Printf(TEXT("HLOD build cancelled after %.0f s: the builder was stopped, and HLOD actors it had already saved stay; %s."), Ended.Seconds, *Reopen)
                    : FString::Printf(TEXT("HLOD build failed (exit code %d): logTail has its last lines, logPath the whole log; %s."), Ended.ReturnCode, *Reopen),
                    Resp, bCancelled ? TEXT("CANCELLED") : TEXT("HLOD_BUILD_FAILED"));
            });
        }, StartError);
    if (!Process.IsValid())
    {
        const bool bReopened = CanReopen(Waiting, Before) && ReopenLevel(MapPackageName);
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s %s"), *StartError,
            bReopened ? TEXT("The level is open again.") : TEXT("The level could not be opened again.")), TEXT("PROCESS_LAUNCH_FAILED"));
        return true;
    }
    GHlodBuildRunning = true;
    const TWeakPtr<FMonitoredProcess> WeakProcess = Process;
    Subsystem->RegisterAutomationRequestCancellation(RequestId, [WeakProcess]() { McpProcessRun::Cancel(WeakProcess.Pin()); });
    Subsystem->SendProgressUpdate(RequestId, 0.0f, FString::Printf(TEXT("HLOD %s started for %s; the level is closed until it ends. Its log is %s."),
        bDelete ? TEXT("delete") : TEXT("build"), *MapPackageName, *RunLogPath), true);
    return true;
}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveHlodOwnership, "EngineWire.Preservation.HlodOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveHlodOwnership::RunTest(const FString&)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    TestFalse(TEXT("lost blank map never reopens an old map"), McpLevelStructure::CanReopen({}, McpChangeJournal::LatestSeq()));
    TestFalse(TEXT("changed world is kept"), McpLevelStructure::CanReopen(World, McpChangeJournal::LatestSeq() + 1));
    return true;
}
#endif
