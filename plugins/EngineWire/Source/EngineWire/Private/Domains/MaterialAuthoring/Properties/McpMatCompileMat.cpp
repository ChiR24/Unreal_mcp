#include "Domains/MaterialAuthoring/McpMatPrivate.h"

#include "Containers/Ticker.h"
#include "Engine/BlendableInterface.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "HAL/IConsoleManager.h"
#include "MaterialShared.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include MCP_MATERIAL_DOMAIN_HEADER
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
  // UE 5.9 looks in a Custom node's code for the pictures it reads, and in SceneTextureLookup(UV + At[i] * Px, 14, false) takes
  // the i, a name set to a whole number, for the picture: 0 is SceneColor, which its author never asked for.
  for (FString& Error : Errors) {
    Error = McpErrorFirst(Error);
    if (Error.Contains(TEXT("(Node Custom) SceneColor lookups"))) {
      Error += TEXT(" If the code asks for no SceneColor: UE 5.9 takes the first whole-number name in a SceneTextureLookup call, such as the i of a "
                    "loop in UV + At[i] * Px, for the picture to read. Work the place out before the call (float2 P = UV + At[i] * Px;) and pass P.");
    }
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

FString McpErrorFirst(const FString& Error)
{
  TArray<FString> Lines;
  Error.ParseIntoArrayLines(Lines);
  const int32 At = Lines.IndexOfByPredicate([](const FString& Line) { return Line.Contains(TEXT(": error")); });
  if (At == INDEX_NONE) {
    return Error; // the translator's own, one sentence
  }
  // The folder of a dump and the paths of two generated files stood before it, where a reply's message is cut. A Custom node written in
  // one line came whole after it, and the mark under it a thousand blanks to the right.
  Lines.RemoveAt(0, At);
  Lines[0] = Lines[0].Mid(Lines[0].Find(TEXT(": error")) + 2);
  for (int32 Line = 1; Line < Lines.Num(); ++Line) {
    const int32 Mark = Lines[Line].Find(TEXT("^"));
    if (Mark != INDEX_NONE && Lines[Line].Left(Mark).TrimStartAndEnd().IsEmpty() && Lines[Line - 1].Len() > 200) {
      const int32 From = FMath::Max(0, Mark - 80);
      Lines[Line - 1] = (From > 0 ? TEXT("...") : TEXT("")) + Lines[Line - 1].Mid(From, 160);
      Lines[Line] = FString::ChrN(Mark - From + (From > 0 ? 3 : 0), TEXT(' ')) + TEXT("^");
    }
  }
  return FString::Join(Lines, TEXT("\n"));
}

FString McpDoesNotCompile(const TArray<FString>& Errors)
{
  return FString::Printf(TEXT("WARNING: the material does not compile (the default material renders in its place): %s"), *Errors[0]);
}

// Depth, normals and stencil are drawn at the render resolution and moved a little every frame, which TSR and TAA even out in the
// picture alone. A screen effect that reads one after them shakes at every edge: five such made a whole game flicker.
FString McpShakes(const UMaterial& Material, int32 Place)
{
  const IConsoleVariable* const Smoothing = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
  const int32 Method = Smoothing ? Smoothing->GetInt() : 0;
  // After and before depth of field, and on the translucency after it (1, 2, 5) an effect runs before the smoothing. TAA is 2, TSR 4.
  if (Material.MaterialDomain != MD_PostProcess || Place == 1 || Place == 2 || Place == 5 || (Method != 2 && Method != 4)) {
    return FString();
  }
  TArray<UMaterialExpression*> Nodes;
  Material.GetAllExpressionsInMaterialAndFunctionsOfType(Nodes);
  TArray<FString> Read;
  for (const UMaterialExpression* Each : Nodes) {
    const FString Kind = Each->GetClass()->GetName(); // by name: older engines export neither class, and a cast to it does not link there
    if (Kind == TEXT("MaterialExpressionSceneDepth")) {
      Read.AddUnique(TEXT("SceneDepth"));
    }
    if (Kind != TEXT("MaterialExpressionSceneTexture")) {
      continue;
    }
    const int32 Id = static_cast<const UMaterialExpressionSceneTexture*>(Each)->SceneTextureId.GetValue();
    // The picture itself, the translucency beside it, and what an effect before this one wrote (32 and on).
    if (Id != PPI_SceneColor && Id != PPI_SeparateTranslucency && (Id < PPI_PostProcessInput0 || Id > PPI_PostProcessInput6) && Id < 32) {
      Read.AddUnique(StaticEnum<ESceneTextureId>()->GetDisplayNameTextByValue(Id).ToString());
    }
  }
  return Read.Num() == 0 ? FString() : FString::Printf(TEXT("This effect runs after the smoothing (TSR, TAA) and reads %s, which is drawn smaller and moved a little every frame: its lines will "
      "shake. Set BlendableLocation to %s (inspect set_property), which runs before it; what comes in there is the scene's light, not yet the finished colours."),
      *FString::Join(Read, TEXT(", ")), *StaticEnum<EBlendableLocation>()->GetNameStringByValue(1));
}

void McpTellCompiled(const UObject& Host, const TArray<FString>& Errors, const TSharedPtr<FJsonObject>& Result)
{
  const UMaterial* const Material = Cast<UMaterial>(&Host);
  if (!Material) {
    return;
  }
  Result->SetBoolField(TEXT("compiled"), Errors.Num() == 0);
  Result->SetArrayField(TEXT("compileErrors"), McpHandlerUtils::ToJsonStringArray(Errors));
  if (const FString Shakes = McpShakes(*Material, Material->BlendableLocation.GetValue()); !Shakes.IsEmpty()) {
    McpHandlerUtils::AppendWarning(Result, Shakes);
  }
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
      // A material that fails to compile renders as the default material, and this used to answer "compiled" regardless.
      McpTellCompiled(Host, Errors, Result);
      if (bMaterial && !FApp::CanEverRender()) {
        McpHandlerUtils::AppendWarning(Result, TEXT("This editor runs without rendering (-nullrhi): no shader was compiled, so nothing here says whether the material draws."));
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
