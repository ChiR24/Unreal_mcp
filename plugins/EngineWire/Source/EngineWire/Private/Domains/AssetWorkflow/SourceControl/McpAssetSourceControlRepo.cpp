// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"

#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"

// source_control_enable could name a provider but never create the repository it
// needs, so on a project that had never been put under revision control it just
// answered "Failed to enable source control. Please configure provider in Editor
// preferences." -- i.e. it handed the job back to the very UI the caller is
// automating away from. init/commit_all close that: a caller can take a fresh
// project all the way from no repository to a committed snapshot without ever
// leaving the tool.

namespace {

// Everything Unreal regenerates. Without this, `git add -A` walks ~10 GB of
// Intermediate/Saved/Binaries and looks like a hang.
const TCHAR *McpGitIgnoreBody =
    TEXT("Binaries/\nBuild/\nDerivedDataCache/\nIntermediate/\nSaved/\n")
    TEXT("Packaged/\nPluginBuild/\ntmp/\n")
    TEXT("*.sln\n*.suo\n*.sdf\n*.opensdf\n*.VC.db\n*.VC.opendb\n.vs/\n")
    TEXT("Plugins/**/Binaries/\nPlugins/**/Intermediate/\n");

/** Run git in ProjectDir. Returns false when the binary could not be launched. The directory goes to git as -C:
 *  Unreal's Linux process launch ignores the working directory it is given, so git ran in Engine/Binaries/Linux,
 *  made its repository there and staged the engine's binaries. */
bool McpRunGit(const FString &Args, const FString &WorkingDir, int32 &OutCode,
               FString &OutStd, FString &OutErr) {
  OutCode = -1;
  const FString Full = FString::Printf(TEXT("-C \"%s\" %s"), *WorkingDir, *Args);
  return FPlatformProcess::ExecProcess(TEXT("git"), *Full, &OutCode, &OutStd,
                                       &OutErr, *WorkingDir);
}

struct FMcpGitStep {
  FString Args;
  int32 Code = 0;
  FString Std;
  FString Err;
};

/** Record one git invocation into the reply so a failure is diagnosable. */
void McpAppendStep(const TArray<FMcpGitStep> &Steps,
                   const TSharedPtr<FJsonObject> &Result) {
  TArray<TSharedPtr<FJsonValue>> Arr;
  for (const FMcpGitStep &Step : Steps) {
    TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
    Obj->SetStringField(TEXT("command"), FString::Printf(TEXT("git %s"), *Step.Args));
    Obj->SetNumberField(TEXT("exitCode"), Step.Code);
    // Trim: `git add` on a content-heavy project is chatty and the tail is what matters.
    Obj->SetStringField(TEXT("output"), Step.Std.Right(2000));
    if (!Step.Err.IsEmpty()) {
      Obj->SetStringField(TEXT("stderr"), Step.Err.Right(2000));
    }
    Arr.Add(MakeShared<FJsonValueObject>(Obj));
  }
  Result->SetArrayField(TEXT("steps"), Arr);
}
} // namespace

bool UEngineWireSubsystem::HandleSourceControlRepo(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  const FString Lower = Action.ToLower();
  const bool bInit = Lower.Equals(TEXT("source_control_init"), ESearchCase::IgnoreCase);
  const bool bCommit = Lower.Equals(TEXT("source_control_commit_all"), ESearchCase::IgnoreCase);
  if (!bInit && !bCommit) {
    return false;
  }

  const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());

  FString Description = bInit ? TEXT("Initial commit") : TEXT("Snapshot");
  FString UserName, UserEmail;
  if (Payload.IsValid()) {
    Payload->TryGetStringField(TEXT("description"), Description);
    Payload->TryGetStringField(TEXT("userName"), UserName);
    Payload->TryGetStringField(TEXT("userEmail"), UserEmail);
  }
  // Only write identity the caller actually named. Defaulting it here meant a
  // plain commit_all silently replaced the author that init had configured, so
  // every snapshot after the first was attributed to nobody.
  // The identity goes into the git command line inside quotes: a quote or a line break would end the argument and
  // turn the rest into git options (a --global identity), so such a name is refused.
  for (const FString *Value : {&UserName, &UserEmail}) {
    if (Value->Contains(TEXT("\"")) || Value->Contains(TEXT("\\")) || Value->Contains(TEXT("\n")) || Value->Contains(TEXT("\r"))) {
      SendAutomationError(RequestingSocket, RequestId,
          TEXT("userName and userEmail cannot hold a quote, a backslash or a line break; nothing was run."),
          TEXT("INVALID_ARGUMENT"));
      return true;
    }
  }
  const bool bHasIdentity = !UserName.IsEmpty() || !UserEmail.IsEmpty();
  if (Description.IsEmpty()) {
    Description = bInit ? TEXT("Initial commit") : TEXT("Snapshot");
  }
  // These went into the git command line inside quotes, so a quote in one ended the argument and the rest became
  // git options (an --amend rewriting the last commit, a --global identity). The message now goes through a file;
  // a name or email has no use for quotes or control characters.
  for (const FString *Identity : {&UserName, &UserEmail}) {
    for (const TCHAR Char : *Identity) {
      if (Char == TEXT('"') || Char < 32) {
        SendAutomationError(RequestingSocket, RequestId,
            TEXT("userName and userEmail cannot contain quotes or control characters; nothing was run."), TEXT("INVALID_ARGUMENT"));
        return true;
      }
    }
  }

  // git add -A stages the whole project: no subtree a path-restricted caller names confines it.
  const FMcpCapabilityPrincipal *Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
  if (Caller && Caller->IsPathRestricted()) {
    SendAutomationError(RequestingSocket, RequestId,
        TEXT("A path-restricted principal cannot initialize or commit the whole repository; nothing was run."),
        TEXT("PATH_NOT_PERMITTED"));
    return true;
  }

  const bool bRepoExists = FPaths::DirectoryExists(FPaths::Combine(ProjectDir, TEXT(".git")));
  if (bCommit && !bRepoExists) {
    SendAutomationError(RequestingSocket, RequestId,
        TEXT("No repository at the project root; run source_control_init first."),
        TEXT("NO_REPOSITORY"));
    return true;
  }

  // git add over a full Content tree takes tens of seconds and ExecProcess
  // blocks its caller, so this cannot run on the game thread -- the editor would
  // stop pumping and the bridge socket would look dead. Do the work on a worker
  // and hop back to answer.
  TWeakObjectPtr<UEngineWireSubsystem> WeakThis(this);
  const FString LatentAction = TEXT("manage_asset ") + Lower;
  Async(EAsyncExecution::Thread,
        [WeakThis, RequestId, RequestingSocket, ProjectDir, Description, UserName,
         UserEmail, bHasIdentity, bInit, bRepoExists, LatentAction]() {
    TArray<FMcpGitStep> Steps;
    auto Run = [&Steps, &ProjectDir](const FString &Args) -> bool {
      FMcpGitStep Step;
      Step.Args = Args;
      const bool bLaunched =
          McpRunGit(Args, ProjectDir, Step.Code, Step.Std, Step.Err);
      Steps.Add(Step);
      return bLaunched && Step.Code == 0;
    };

    bool bOk = true;
    FString FailureCode;

    if (bInit && !bRepoExists) {
      if (!Run(TEXT("init"))) {
        bOk = false;
        FailureCode = TEXT("GIT_INIT_FAILED");
      }
    }

    if (bOk) {
      // Identity is per-repo so this never touches the machine's global config.
      if (!UserName.IsEmpty()) {
        Run(FString::Printf(TEXT("config user.name \"%s\""), *UserName));
      }
      if (!UserEmail.IsEmpty()) {
        Run(FString::Printf(TEXT("config user.email \"%s\""), *UserEmail));
      }
      // .uasset are binary; normalising line endings would corrupt them.
      Run(TEXT("config core.autocrlf false"));
    }

    const FString IgnorePath = FPaths::Combine(ProjectDir, TEXT(".gitignore"));
    if (bOk && !FPaths::FileExists(IgnorePath)) {
      FFileHelper::SaveStringToFile(FString(McpGitIgnoreBody), *IgnorePath);
    }

    if (bOk && !Run(TEXT("add -A"))) {
      bOk = false;
      FailureCode = TEXT("GIT_ADD_FAILED");
    }

    bool bNothingToCommit = false;
    if (bOk) {
      // Outside the project, so `add -A` never stages it.
      const FString MessageFile = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("McpCommitMessage"), TEXT(".txt"));
      FFileHelper::SaveStringToFile(Description, *MessageFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
      FMcpGitStep Commit;
      Commit.Args = FString::Printf(TEXT("commit -F \"%s\""), *MessageFile);
      McpRunGit(Commit.Args, ProjectDir, Commit.Code, Commit.Std, Commit.Err);
      IFileManager::Get().Delete(*MessageFile);
      Steps.Add(Commit);
      // git exits 1 with "nothing to commit" when the tree is clean. That is a
      // successful no-op, not a failure -- a caller snapshotting on a timer
      // would otherwise see spurious errors.
      if (Commit.Code != 0) {
        bNothingToCommit = Commit.Std.Contains(TEXT("nothing to commit")) ||
                           Commit.Std.Contains(TEXT("working tree clean"));
        if (!bNothingToCommit) {
          bOk = false;
          FailureCode = TEXT("GIT_COMMIT_FAILED");
        }
      }
    }

    FString HeadHash;
    if (bOk) {
      FMcpGitStep Head;
      Head.Args = TEXT("rev-parse --short HEAD");
      McpRunGit(Head.Args, ProjectDir, Head.Code, Head.Std, Head.Err);
      HeadHash = Head.Std.TrimStartAndEnd();
    }

    AsyncTask(ENamedThreads::GameThread,
              [WeakThis, RequestId, RequestingSocket, Steps, bOk, FailureCode,
               HeadHash, bNothingToCommit, bHasIdentity, bInit, ProjectDir, LatentAction]() {
      UEngineWireSubsystem *Self = WeakThis.Get();
      if (!Self) {
        return;
      }
      // Back on the game thread after the dispatch ended: the provider switch and the reply run inside the request's
      // brackets again (principal, change watch, undo block, journal), which a reply sent straight from here would skip.
      Self->RunLatentReply(RequestId, LatentAction, [Self, RequestId, RequestingSocket, Steps, bOk, FailureCode,
                                                     HeadHash, bNothingToCommit, bHasIdentity, bInit, ProjectDir]() {
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("repositoryRoot"), ProjectDir);
        Result->SetBoolField(TEXT("committed"), bOk && !bNothingToCommit);
        Result->SetBoolField(TEXT("alreadyClean"), bNothingToCommit);
        Result->SetBoolField(TEXT("identityWritten"), bHasIdentity);
        if (!HeadHash.IsEmpty()) {
          Result->SetStringField(TEXT("commit"), HeadHash);
        }
        McpAppendStep(Steps, Result);

        if (!bOk) {
          Self->SendAutomationResponse(RequestingSocket, RequestId, false,
              TEXT("Repository operation failed; see steps[] for the failing git command."),
              Result, FailureCode);
          return;
        }

        if (bInit) {
          // Point the editor at the repository now that one exists, so the
          // caller does not have to follow up with source_control_enable. SetProvider ends in a Fatal log for a
          // provider that is not registered (the Git plugin off), so the provider is left as it is then.
          TArray<FName> Registered;
          ISourceControlModule::Get().GetProviderNames(Registered);
          if (Registered.Contains(FName(TEXT("Git")))) {
            ISourceControlModule::Get().SetProvider(FName(TEXT("Git")));
          }
          Result->SetStringField(TEXT("provider"),
              ISourceControlModule::Get().GetProvider().GetName().ToString());
          Result->SetBoolField(TEXT("sourceControlEnabled"),
              ISourceControlModule::Get().IsEnabled());
        }

        Self->SendAutomationResponse(RequestingSocket, RequestId, true,
            bNothingToCommit ? TEXT("Repository already up to date")
                             : TEXT("Repository snapshot committed"),
            Result, FString());
      });
    });
  });

  return true;
}
