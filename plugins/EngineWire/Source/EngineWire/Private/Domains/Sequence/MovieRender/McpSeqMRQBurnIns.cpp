#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"

#include "EngineWireSettings.h"
#include "EngineWireSubsystem.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "MoviePipelineBurnInSetting.h"
#include "MoviePipelineBurnInWidget.h"
#include MCP_MOVIE_PIPELINE_CONFIG_HEADER
#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"

namespace McpSequenceMovieRender {

bool HandleConfigureBurnIns(UEngineWireSubsystem *Subsystem,
                            const FString &RequestId,
                            const TSharedPtr<FJsonObject> &Payload,
                            TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Message, Code;
  UMoviePipelineQueue *Queue = nullptr;
  UMoviePipelineExecutorJob *Job =
      ResolveRequestJob(Subsystem, RequestId, Socket, Payload, Queue);
  if (!Job)
    return true;
  MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config = ResolveConfig(Job, Message, Code);
  if (!Config)
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  const TSharedPtr<FJsonObject> *BurnInObj = nullptr;
  if (!Payload->TryGetObjectField(TEXT("burnIn"), BurnInObj) ||
      !BurnInObj || !BurnInObj->IsValid())
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("configure_burn_ins requires burnIn."),
                     TEXT("INVALID_BURN_IN")),
           true;
  bool bEnabled = true;
  (*BurnInObj)->TryGetBoolField(TEXT("enabled"), bEnabled);
  bool bComposite = true;
  (*BurnInObj)->TryGetBoolField(TEXT("compositeOntoFinalImage"), bComposite);
  FString ClassPath;
  const bool bHasClass =
      (*BurnInObj)->TryGetStringField(TEXT("classPath"), ClassPath) &&
      !ClassPath.IsEmpty();
  if (bHasClass) {
    const UEngineWireSettings *Settings =
        GetDefault<UEngineWireSettings>();
    const bool bAllowlisted =
        Settings &&
        Settings->MovieRenderBurnInClassAllowlist.ContainsByPredicate(
            [&ClassPath](const FString &AllowedClass) {
              return ClassPath.Equals(AllowedClass.TrimStartAndEnd(),
                                      ESearchCase::CaseSensitive);
            });
    if (!bAllowlisted)
      return SendError(Subsystem, RequestId, Socket,
                       TEXT("Burn-in class is not allowlisted."),
                       TEXT("BURN_IN_CLASS_NOT_ALLOWED")),
             true;
    // An engine plugin's burn-in Blueprint (MRQ's own DefaultBurnIn) is missing from an engine install that left the
    // plugin's content out: that is said as such, not as a class path that is wrong.
    const FString Package = FSoftClassPath(ClassPath).GetLongPackageName();
    FString Mount, Rest;
    if (!Package.RightChop(1).Split(TEXT("/"), &Mount, &Rest))
      Mount.Reset();
    const TSharedPtr<IPlugin> Owner = IPluginManager::Get().FindPlugin(Mount);
    if (Owner.IsValid() && Owner->GetLoadedFrom() == EPluginLoadedFrom::Engine &&
        !FPackageName::DoesPackageExist(Package))
      return SendError(Subsystem, RequestId, Socket,
                       FString::Printf(TEXT("%s is not in this engine install: the %s plugin's content was left out of it. "
                                            "Install the plugin's content, or name a burn-in Blueprint of the project."),
                                       *Package, *Owner->GetName()),
                       TEXT("BURN_IN_CONTENT_MISSING")),
             true;
    if (!FSoftClassPath(ClassPath)
             .TryLoadClass<UMoviePipelineBurnInWidget>())
      return SendError(Subsystem, RequestId, Socket,
                       TEXT("Burn-in class could not be loaded."),
                       TEXT("INVALID_BURN_IN_CLASS")),
             true;
  }
  // One undo step for the edit: Modify ran with no transaction open, so undo reverted the edit before this one.
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Configure Burn-ins")), EMcpMutationDurability::EditorStateOnly,
                                          {Job, Config});
  UMoviePipelineBurnInSetting *BurnIn =
      Cast<UMoviePipelineBurnInSetting>(Config->FindOrAddSettingByClass(
          UMoviePipelineBurnInSetting::StaticClass(), true));
  if (!BurnIn)
    return Transaction.Cancel(), SendError(Subsystem, RequestId, Socket,
                     TEXT("MRQ burn-in setting is unavailable."),
                     TEXT("MRQ_BURN_IN_UNAVAILABLE")),
           true;
  BurnIn->Modify();
  BurnIn->SetIsEnabled(bEnabled);
  BurnIn->bCompositeOntoFinalImage = bComposite;
  if (bHasClass)
    BurnIn->BurnInClass = FSoftClassPath(ClassPath);
  MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, true);
  TSharedPtr<FJsonObject> Result = BuildJobResult(Job, Queue);
  Transaction.DescribeInto(Result);
  Subsystem->SendAutomationResponse(Socket, RequestId, true,
                                    TEXT("MRQ burn-ins configured."), Result);
  return true;
}

}

#endif
