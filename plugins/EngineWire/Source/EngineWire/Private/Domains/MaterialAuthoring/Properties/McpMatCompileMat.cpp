#include "Domains/MaterialAuthoring/McpMatPrivate.h"

#include "Containers/Ticker.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "MaterialShared.h"
#include "Misc/App.h"
#include "RHI.h"

namespace McpMaterialAuthoringHandlers
{
static TArray<FString> FinishedCompileErrors(UMaterial* Material)
{
  FMaterialResource *Resource = Material ? MCP_GET_MATERIAL_RESOURCE(Material) : nullptr;
  if (!Resource) {
    // An editor without rendering (-nullrhi) makes no shaders at all, so none of them failed.
    return Material && FApp::CanEverRender() ? TArray<FString>{TEXT("No material resource was available to verify compilation.")} : TArray<FString>();
  }
  Resource->FinishCompilation(); // returns at once when nothing is left to compile
  TArray<FString> Errors = Resource->GetCompileErrors();
  // A shader map that failed leaves none behind, whether or not this resource kept its errors.
  if (Errors.Num() == 0 && !Resource->GetGameThreadShaderMap()) {
    Errors.Add(TEXT("No shader map compiled (LogShaderCompilers in the editor log names the failing shader); the default "
                    "material renders in its place."));
  }
  return Errors;
}

// Translation errors are known once PostEditChange returns, but that recompile only compiles shaders as rendering
// asks for them (precompile mode None), so a Custom node's HLSL error surfaced at the next draw, after a reply
// that said "compiled". So every shader is compiled now, as loading the material does, and the reply waits for them, not
// the editor: that is ten to fifty seconds for one material on a busy machine, in which it stood still for every client.
void McpWhenMaterialCompiled(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, UObject* Host,
                             TFunction<void(UEngineWireSubsystem&, UObject&, const TArray<FString>&)> Then)
{
  const auto IsCompiling = [](UMaterial* Material) {
    const FMaterialResource *Resource = Material ? MCP_GET_MATERIAL_RESOURCE(Material) : nullptr;
    return Resource && !Resource->IsCompilationFinished();
  };
  UMaterial* Material = Cast<UMaterial>(Host);
  if (Material) {
    Material->ForceRecompileForRendering();
  }
  // A step of a script or of a batch is read by the call that runs it, as soon as it returns.
  if (!IsCompiling(Material) || FMcpResponseCaptureRegistry::Get().IsCapturing(RequestId)) {
    Then(*Bridge, *Host, FinishedCompileErrors(Material));
    return;
  }
  const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
  const TWeakObjectPtr<UMaterial> Compiling(Material);
  const FString Path = Material->GetPathName();
  const TSharedRef<bool> Changed = MakeShared<bool>(false);
  const FDelegateHandle Watch = FCoreUObjectDelegates::OnObjectModified.AddLambda([Compiling, Changed](UObject* Object) {
    if (Object && Compiling.IsValid() && (Object == Compiling.Get() || Object->IsIn(Compiling.Get()))) *Changed = true;
  });
  FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
      [WeakBridge, RequestId, Socket, Compiling, IsCompiling, Watch, Path, Changed, Then = MoveTemp(Then), Told = FPlatformTime::Seconds()](float) mutable {
        UEngineWireSubsystem *Self = WeakBridge.Get();
        if (Self && !*Changed && IsCompiling(Compiling.Get())) {
          if (FPlatformTime::Seconds() - Told >= 5.0) {
            Told = FPlatformTime::Seconds();
            Self->SendProgressUpdate(RequestId, 0.0f, FString::Printf(TEXT("%d shader job(s) left."), McpShaderJobsRemaining()), true);
          }
          return true;
        }
        FCoreUObjectDelegates::OnObjectModified.Remove(Watch);
        if (Self) {
          Self->RunLatentReply(RequestId, TEXT("manage_asset compile_material"), [Self, RequestId, Socket, Compiling, Then, Path, Changed]() {
            if (*Changed || (Compiling.IsValid() && Compiling->GetPathName() != Path)) {
              Self->SendAutomationError(Socket, RequestId, TEXT("What this call did stands in the material, but something else changed it while its shaders ")
                  TEXT("compiled, so it was not saved. Do not send the call again: compile_material compiles and saves it."), TEXT("CONFLICT"));
              return;
            }
            if (UMaterial *Compiled = Compiling.Get()) {
              Then(*Self, *Compiled, FinishedCompileErrors(Compiled));
            } else {
              Self->SendAutomationError(Socket, RequestId, TEXT("The material was deleted while its shaders compiled."), TEXT("ASSET_NOT_FOUND"));
            }
          });
        }
        return false;
      }), 0.1f);
}

void McpRecompileEdited(UObject* Host)
{
  Host->PreEditChange(nullptr);
  McpRecompileMaterialHost(Host);
  Host->MarkPackageDirty();
}

FString McpDoesNotCompile(const TArray<FString>& Errors)
{
  return FString::Printf(TEXT("WARNING: the material does not compile (the default material renders in its place): %s"), *Errors[0]);
}

bool HandleCompileMaterial(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
  if (SubAction == TEXT("compile_material")) {
    // assetPath, or materialPath as its alias rebuild_material is published with.
    LOAD_MATERIAL_OR_FUNCTION_OR_RETURN();

    McpRecompileEdited(HostOuter);
    bool bSave = true;
    Payload->TryGetBoolField(TEXT("save"), bSave);
    McpWhenMaterialCompiled(Bridge, RequestId, Socket, HostOuter, [RequestId, Socket, AssetPath, bSave](UEngineWireSubsystem& Self, UObject& Host, const TArray<FString>& Errors) {
      const bool bMaterial = Host.IsA<UMaterial>();
      TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
      Result->SetStringField(TEXT("assetPath"), AssetPath);
      Result->SetStringField(TEXT("assetType"), bMaterial ? TEXT("Material") : TEXT("MaterialFunction"));
      // A material that fails to compile renders as the default material, and this used to answer "compiled"
      // regardless. A function compiles nothing of its own: it answers neither field, where it said compiled.
      if (bMaterial) {
        Result->SetBoolField(TEXT("compiled"), Errors.Num() == 0);
        Result->SetArrayField(TEXT("compileErrors"), McpHandlerUtils::ToJsonStringArray(Errors));
        if (!FApp::CanEverRender()) {
          McpHandlerUtils::AppendWarning(Result, TEXT("This editor runs without rendering (-nullrhi): no shader was compiled, so nothing here says whether the material draws."));
        }
      }
      // saved echoed the request; it reports whether the save went through.
      const bool bSaved = bSave && Errors.IsEmpty() && McpSafeAssetSave(&Host);
      Result->SetBoolField(TEXT("saved"), bSaved);
      const bool bOk = Errors.IsEmpty() && (!bSave || bSaved);
      Self.SendAutomationResponse(Socket, RequestId, bOk,
                                  Errors.IsEmpty() && bSave && !bSaved ? FString(TEXT("Material not saved.")) :
                                  !bMaterial ? FString(TEXT("Material function updated."))
                                  : Errors.Num() == 0 ? FString(TEXT("Material compiled.")) : McpDoesNotCompile(Errors),
                                  Result, bOk ? TEXT("") : Errors.IsEmpty() ? TEXT("SAVE_FAILED") : TEXT("COMPILE_FAILED"));
    });
    return true;
  }

  return false;
}
}
