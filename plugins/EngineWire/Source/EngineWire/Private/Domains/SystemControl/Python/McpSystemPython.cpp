#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Domains/SystemControl/Python/McpSystemPythonExecution.h"
#include "Domains/SystemControl/Python/McpPythonCoverage.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Foundation/McpSecureTokenCompare.h"

#include "IPythonScriptPlugin.h"
#include "Modules/ModuleManager.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpSystemControlHandlers {

bool HandleExecutePython(UEngineWireSubsystem* Self,
                         const FString& RequestId,
                         const TSharedPtr<FJsonObject>& Payload,
                         FSystemControlSocket RequestingSocket) {
  // No path prefix holds a script, and an app outside this machine never runs code on it.
  if (const bool bRemote = McpCapabilityPrincipal::ActiveRequestIsRemote(); bRemote || McpCapabilityPrincipal::ActiveRequestIsPathRestricted()) {
    Self->SendAutomationError(RequestingSocket, RequestId, bRemote ? TEXT("An app signed in from outside this machine cannot run Python: a script reaches this whole computer, not only the editor. Nothing ran.")
      : TEXT("Python reaches every package and file the editor can, so a caller held to path prefixes cannot run it. Nothing ran."), bRemote ? TEXT("REMOTE_NOT_PERMITTED") : TEXT("PATH_NOT_PERMITTED"));
    return true;
  }
  FString Code;
  Payload->TryGetStringField(TEXT("code"), Code);
  FString File;
  Payload->TryGetStringField(TEXT("file"), File);

  const bool bHasCode = !Code.TrimStartAndEnd().IsEmpty();
  const bool bHasFile = !File.TrimStartAndEnd().IsEmpty();

  if (bHasCode == bHasFile) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              bHasCode ? TEXT("Provide either 'code' or 'file', not both") : TEXT("'code' or 'file' parameter is required"),
                              TEXT("INVALID_ARGUMENT"));
    return true;
  }

  static const int32 MaxCodeSize = 1048576;
  if (Code.Len() > MaxCodeSize) {
    Self->SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(TEXT("Python code exceeds maximum size (%d bytes)"),
                        MaxCodeSize),
        TEXT("CODE_TOO_LARGE"));
    return true;
  }

  FString TempDir = FPaths::ProjectSavedDir() / TEXT("Temp/MCP_Python");
  IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
  if (!PlatformFile.DirectoryExists(*TempDir)) {
    PlatformFile.CreateDirectoryTree(*TempDir);
  }

  FString SafeId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
  FString ScriptPath = TempDir / FString::Printf(TEXT("mcp_exec_%s.py"), *SafeId);
  FString OutputPath = TempDir / FString::Printf(TEXT("output_%s.txt"), *SafeId);
  FString ErrorPath = TempDir / FString::Printf(TEXT("error_%s.txt"), *SafeId);
  FString StatusPath = TempDir / FString::Printf(TEXT("status_%s.txt"), *SafeId);
  FString CodePath = TempDir / FString::Printf(TEXT("code_%s.py"), *SafeId);

  FPythonTempFileCleanup Cleanup;
  Cleanup.Paths.Add(ScriptPath);
  Cleanup.Paths.Add(OutputPath);
  Cleanup.Paths.Add(ErrorPath);
  Cleanup.Paths.Add(StatusPath);
  Cleanup.Paths.Add(CodePath);

  FString PyOutputPath = NormalizePythonPath(OutputPath);
  FString PyErrorPath = NormalizePythonPath(ErrorPath);
  FString PyStatusPath = NormalizePythonPath(StatusPath);

  FString Wrapper;
  Wrapper += TEXT("import sys\nimport traceback\n\n");
  Wrapper += FString::Printf(TEXT("_out = open('%s', 'w', encoding='utf-8')\n"),
                             *PyOutputPath);
  Wrapper += FString::Printf(TEXT("_err = open('%s', 'w', encoding='utf-8')\n"),
                             *PyErrorPath);
  Wrapper += TEXT("_old_out, _old_err = sys.stdout, sys.stderr\n");
  Wrapper += TEXT("sys.stdout, sys.stderr = _out, _err\n\n");
  Wrapper += TEXT("_success = True\n");
  Wrapper += TEXT("try:\n");

  FString SourcePathForLog;
  TArray<uint8> CodeBytes;

  if (bHasCode) {
    if (!FFileHelper::SaveStringToFile(
            Code, *CodePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
      Self->SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("Failed to write temp code file: %s"), *CodePath),
          TEXT("FILE_WRITE_FAILED"));
      return true;
    }
    FString PyCodePath = NormalizePythonPath(CodePath);
    FString PyCodeDir = NormalizePythonPath(FPaths::GetPath(CodePath));
    Wrapper += FString::Printf(TEXT("    with open('%s', 'r', encoding='utf-8') as _f:\n"),
                               *PyCodePath);
    Wrapper += TEXT("        _user_code = _f.read()\n");
    AppendPythonExec(Wrapper, PyCodePath, PyCodeDir);
    SourcePathForLog = CodePath;
    FFileHelper::LoadFileToArray(CodeBytes, *CodePath);
  } else {
    // SanitizeProjectFilePath accepts an absolute path that lands inside the
    // project and rebases it; anything outside is still rejected here.
    FString SafeFilePath = SanitizeProjectFilePath(File);
    if (SafeFilePath.IsEmpty()) {
      Self->SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("Invalid or unsafe file path: %s"), *File),
          TEXT("SECURITY_VIOLATION"));
      return true;
    }

    FString AbsoluteFilePath =
        FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / SafeFilePath);
    FPaths::NormalizeFilename(AbsoluteFilePath);

    const FString ProjectDir = FPaths::ProjectDir();
    if (!FPaths::IsUnderDirectory(AbsoluteFilePath, ProjectDir)) {
      Self->SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("File path escapes project directory: %s"), *File),
          TEXT("SECURITY_VIOLATION"));
      return true;
    }

    FString ResolvedPath =
        FPlatformFileManager::Get()
            .GetPlatformFile()
            .ConvertToAbsolutePathForExternalAppForRead(*AbsoluteFilePath);
    if (!ResolvedPath.IsEmpty()) {
      FPaths::NormalizeFilename(ResolvedPath);
      if (!FPaths::IsUnderDirectory(ResolvedPath, ProjectDir)) {
        Self->SendAutomationError(
            RequestingSocket, RequestId,
            TEXT("Resolved file path escapes project directory (symlink detected)"),
            TEXT("SECURITY_VIOLATION"));
        return true;
      }
      AbsoluteFilePath = ResolvedPath;
    }

    FString PyFilePath = NormalizePythonPath(AbsoluteFilePath);
    FString PyFileDir = NormalizePythonPath(FPaths::GetPath(AbsoluteFilePath));
    Wrapper += FString::Printf(TEXT("    with open('%s', 'r', encoding='utf-8') as _f:\n"),
                               *PyFilePath);
    Wrapper += TEXT("        _user_code = _f.read()\n");
    AppendPythonExec(Wrapper, PyFilePath, PyFileDir);
    SourcePathForLog = AbsoluteFilePath;
    FFileHelper::LoadFileToArray(CodeBytes, *AbsoluteFilePath);
  }

  Wrapper += TEXT("except:\n");
  Wrapper += TEXT("    traceback.print_exc()\n");
  Wrapper += TEXT("    _success = False\n");
  Wrapper += TEXT("finally:\n");
  Wrapper += TEXT("    sys.stdout, sys.stderr = _old_out, _old_err\n");
  Wrapper += TEXT("    _out.close()\n");
  Wrapper += TEXT("    _err.close()\n");
  Wrapper += FString::Printf(TEXT("    with open('%s', 'w') as _sf:\n"),
                             *PyStatusPath);
  Wrapper += TEXT("        _sf.write('1' if _success else '0')\n");

  if (!FFileHelper::SaveStringToFile(
          Wrapper, *ScriptPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
    Self->SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(TEXT("Failed to write temp script: %s"), *ScriptPath),
        TEXT("FILE_WRITE_FAILED"));
    return true;
  }

  Self->SendProgressUpdate(RequestId, 0.0f, TEXT("Executing Python script"),
                           true, Self->CurrentRequestOrigin);

  IPythonScriptPlugin* PythonPlugin =
      FModuleManager::LoadModulePtr<IPythonScriptPlugin>(TEXT("PythonScriptPlugin"));
  if (!PythonPlugin) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("Python Editor Script Plugin module is not loaded"),
                              TEXT("PYTHON_NOT_AVAILABLE"));
    return true;
  }
#if MCP_HAS_PYTHON_INITIALIZED_QUERY
  if (!PythonPlugin->IsPythonInitialized()) {
    PythonPlugin->ForceEnablePythonAtRuntime();
  }
  if (!PythonPlugin->IsPythonInitialized()) {
    Self->SendAutomationError(
        RequestingSocket, RequestId,
        TEXT("Python Editor Script Plugin is not initialized yet"),
        TEXT("PYTHON_NOT_AVAILABLE"));
    return true;
  }
#endif

  const FString CodeSha256 = CodeBytes.IsEmpty() ? FString() : McpSha256Hex(CodeBytes.GetData(), CodeBytes.Num());
  UE_LOG(LogEngineWireSubsystem, Log,
         TEXT("execute_python begin: executionId=%s requestId=%s origin=%s "
              "mode=ExecuteFile scope=Private codeSha256=%s codePath=%s wrapperPath=%s"),
         *SafeId, *RequestId,
         Self->CurrentRequestOrigin == ERequestOrigin::NativeHTTP ? TEXT("NativeHTTP") : TEXT("WebSocket"),
         *CodeSha256, *SourcePathForLog, *ScriptPath);

  static constexpr double MaxPythonExecutionSeconds = 60.0;
  FPythonCommandEx PythonCommand;
  PythonCommand.Command = FString::Printf(TEXT("\"%s\""), *ScriptPath);
  PythonCommand.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
  PythonCommand.FileExecutionScope = EPythonFileExecutionScope::Private;
  PythonCommand.Flags |= EPythonCommandFlags::Unattended;
  double ExecStartTime = FPlatformTime::Seconds();
  bool bPythonCommandSucceeded = PythonPlugin->ExecPythonCommandEx(PythonCommand);
  double ExecElapsed = FPlatformTime::Seconds() - ExecStartTime;
  Self->SendProgressUpdate(RequestId, 90.0f, TEXT("Collecting Python output"),
                           true, Self->CurrentRequestOrigin);
  if (ExecElapsed > MaxPythonExecutionSeconds) {
    UE_LOG(LogEngineWireSubsystem, Warning,
           TEXT("Python execution took %.1fs (exceeds %.1fs threshold). "
                "Consider running long scripts via 'file' parameter in a separate process."),
           ExecElapsed, MaxPythonExecutionSeconds);
  }

  FString Output;
  FString Error;
  FString Status;
  FFileHelper::LoadFileToString(Output, *OutputPath);
  FFileHelper::LoadFileToString(Error, *ErrorPath);
  FFileHelper::LoadFileToString(Status, *StatusPath);
  if (!bPythonCommandSucceeded && Status.TrimStartAndEnd().IsEmpty()) {
    FString PythonError = PythonCommand.CommandResult;
    for (const FPythonLogOutputEntry& LogOutput : PythonCommand.LogOutput) {
      if (!PythonError.IsEmpty()) {
        PythonError += TEXT("\n");
      }
      PythonError += FString::Printf(TEXT("[%s] %s"),
                                     LexToString(LogOutput.Type),
                                     *LogOutput.Output);
    }
    if (!PythonError.IsEmpty()) {
      if (!Error.IsEmpty()) {
        Error += TEXT("\n");
      }
      Error += PythonError;
    }
  }

  bool bSuccess =
      bPythonCommandSucceeded && Status.TrimStartAndEnd().Equals(TEXT("1"));
  TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
  Result->SetStringField(TEXT("output"), Output.TrimEnd());
  Result->SetStringField(TEXT("error"), Error.TrimEnd());
  Result->SetStringField(TEXT("executionId"), SafeId);
  Result->SetStringField(TEXT("codeSha256"), CodeSha256);

  // What the script did that capabilities do: each of its editor calls with the capability that covers it, so the
  // next step can take the capability, and the run kept as a capability gap for the calls none covers.
  FString Purpose;
  Payload->TryGetStringField(TEXT("purpose"), Purpose);
  TArray<TSharedPtr<FJsonValue>> Covered;
  TArray<FString> Uncovered;
  FString ScriptText;
  FFileHelper::BufferToString(ScriptText, CodeBytes.GetData(), CodeBytes.Num());
  McpPythonCoverage::Cover(McpPythonCoverage::EditorCalls(ScriptText), Covered, Uncovered);
  McpPythonCoverage::RecordRun(Purpose, CodeSha256, bSuccess, Covered, Uncovered);
  Result->SetArrayField(TEXT("coveredBy"), Covered);
  Result->SetArrayField(TEXT("uncovered"), McpHandlerUtils::ToJsonStringArray(Uncovered));

  // The traceback rides in Result.error, but an error receipt carries only the
  // message — so a failing script reported a bare "Python execution failed" with
  // no way to find out why, on either transport and with nothing in the editor
  // log either. Fold the interpreter's own text into the message.
  FString FailureMessage(TEXT("Python execution failed"));
  if (!bSuccess) {
    const FString TrimmedError = Error.TrimStartAndEnd();
    if (!TrimmedError.IsEmpty()) {
      static constexpr int32 MaxErrorChars = 2000;
      FailureMessage += TEXT(": ");
      FailureMessage += TrimmedError.Len() > MaxErrorChars
          ? TrimmedError.Left(MaxErrorChars) + TEXT("\n... (truncated)")
          : TrimmedError;
    }
  }

  Self->SendAutomationResponse(
      RequestingSocket, RequestId, bSuccess,
      bSuccess ? (Covered.Num() > 0
                      ? FString::Printf(TEXT("Python executed successfully; %d of its editor calls have a capability "
                                             "that does the same with a receipt, undo and checks (coveredBy)"),
                                        Covered.Num())
                      : FString(TEXT("Python executed successfully")))
               : FailureMessage,
      Result, bSuccess ? FString() : TEXT("PYTHON_ERROR"));
  return true;
}

}
