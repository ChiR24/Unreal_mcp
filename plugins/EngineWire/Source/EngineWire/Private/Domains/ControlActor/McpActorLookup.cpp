#include "Domains/ControlActor/McpActorSupport.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

AActor *UEngineWireSubsystem::FindActorByName(const FString &Target, bool bExactMatchOnly) {
  if (Target.IsEmpty() || !GEditor)
    return nullptr;

  // The running game first: its exact match, then the role names (PlayerPawn, PlayerController, GameMode, HUD...), so
  // a test need not know that the pawn spawned as BP_Hero_C_0. The editor scan below goes through UEditorActorSubsystem,
  // which refuses every call during PIE and logs it, and that log turned a miss into "stop play, then retry" although
  // the PIE world had been searched.
  if (McpHandlerUtils::IsPlaySessionRunning()) {
    return McpHandlerUtils::FindActorByName(Target);
  }

  UEditorActorSubsystem *ActorSS =
      GEditor->GetEditorSubsystem<UEditorActorSubsystem>();
  if (!ActorSS)
    return nullptr;

  TArray<AActor *> AllActors = McpHandlerUtils::GetAllLevelActors();
  AActor *ExactMatch = nullptr;
  TArray<AActor *> FuzzyMatches;

  for (AActor *A : AllActors) {
    // A label names an actor in any level; a path-restricted caller finds only those in a level inside its prefixes.
    if (!A || !McpCapabilityPrincipal::ActiveRequestPermitsObject(A))
      continue;
    if (A->GetActorLabel().Equals(Target, ESearchCase::IgnoreCase) ||
        A->GetName().Equals(Target, ESearchCase::IgnoreCase) ||
        A->GetPathName().Equals(Target, ESearchCase::IgnoreCase)) {
      ExactMatch = A;
      break;
    }
    // Collect fuzzy matches ONLY if exact matching is not required
    // CRITICAL FIX: Fuzzy matching can cause delete operations to delete wrong actors
    // (e.g., "TestActor_Copy" matches when searching for "TestActor")
    if (!bExactMatchOnly && A->GetActorLabel().Contains(Target, ESearchCase::IgnoreCase)) {
      FuzzyMatches.Add(A);
    }
  }

  if (ExactMatch) {
    return ExactMatch;
  }

  if (!bExactMatchOnly) {
    if (FuzzyMatches.Num() == 1) {
      return FuzzyMatches[0];
    } else if (FuzzyMatches.Num() > 1) {
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("FindActorByName: Ambiguous match for '%s'. Found %d matches."),
             *Target, FuzzyMatches.Num());
    }
  }

  // Fallback: try to load as asset if it looks like a path
  if (Target.StartsWith(TEXT("/"))) {
    const FString SafeTargetPath = SanitizeProjectRelativePath(Target);
    if (!SafeTargetPath.IsEmpty()) {
      if (UObject *Obj = McpLoadAsset(SafeTargetPath)) {
        return Cast<AActor>(Obj);
      }
    }
  }
  return nullptr;
}

// The payload's actorName as an actor; nullptr after the reply (INVALID_ARGUMENT when it is missing,
// ACTOR_NOT_FOUND when nothing goes by it), so a handler answers `if (!Found) return true;`.
AActor *UEngineWireSubsystem::FindActorOrReply(const TSharedPtr<FJsonObject> &Payload, const FString &RequestId,
                                               const TSharedPtr<FMcpBridgeWebSocket> &Socket) {
  FString TargetName;
  if (!McpReadRequiredField(this, Socket, RequestId, Payload, TEXT("actorName"), TargetName))
    return nullptr;
  return FindActorNamedOrReply(TargetName, RequestId, Socket);
}

// The actor Name names; nullptr after an ACTOR_NOT_FOUND reply ("Actor not found") when nothing goes by it.
AActor *UEngineWireSubsystem::FindActorNamedOrReply(const FString &Name, const FString &RequestId,
                                                    const TSharedPtr<FMcpBridgeWebSocket> &Socket) {
  AActor *Found = FindActorByName(Name);
  if (!Found)
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("ACTOR_NOT_FOUND"), TEXT("Actor not found"), nullptr);
  return Found;
}

bool UEngineWireSubsystem::HandleControlActorGet(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  AActor *Found = FindActorOrReply(Payload, RequestId, Socket);
  if (!Found)
    return true;

  const FTransform Current = Found->GetActorTransform();
  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetStringField(TEXT("name"), Found->GetName());
  Data->SetStringField(TEXT("label"), Found->GetActorLabel());
  Data->SetStringField(TEXT("path"), Found->GetPathName());
  Data->SetStringField(TEXT("class"), Found->GetClass()
                                          ? Found->GetClass()->GetPathName()
                                          : TEXT(""));

  Data->SetArrayField(TEXT("tags"), McpHandlerUtils::NamesToJsonStringArray(Found->Tags));

  Data->SetArrayField(TEXT("location"), McpHandlerUtils::VectorToJsonArray(Current.GetLocation()));
  Data->SetArrayField(TEXT("scale"), McpHandlerUtils::VectorToJsonArray(Current.GetScale3D()));

  SendStandardSuccessResponse(this, Socket, RequestId, TEXT("Actor retrieved"),
                              Data);
  return true;
}

// The actor a name already answers to (its label or its object name, as FindActorByName matches), so spawn can refuse a
// name that would make lookups ambiguous. Every level is searched, hidden sublevels too (the default iterator skips
// them, while a name lookup finds them), and for every caller: two actors under one name are wrong whoever made them.
AActor *McpActorAnsweringTo(UWorld *World, const FString &Name) {
  if (!World) {
    return nullptr;
  }
  // As FindActorByNameInWorldForMcp looks: in the editor a hidden sublevel's actors still hold their names.
  const EActorIteratorFlags Flags = World->WorldType == EWorldType::Editor ? EActorIteratorFlags::SkipPendingKill
                                                                          : EActorIteratorFlags::OnlyActiveLevels | EActorIteratorFlags::SkipPendingKill;
  for (TActorIterator<AActor> It(World, AActor::StaticClass(), Flags); It && !Name.IsEmpty(); ++It) {
    if (It->GetActorLabel().Equals(Name, ESearchCase::IgnoreCase) || It->GetName().Equals(Name, ESearchCase::IgnoreCase)) {
      return *It;
    }
  }
  return nullptr;
}

FString McpActorNameTakenMessage(const FString &Name, const AActor &Taken) {
  // A path-restricted caller is told the name is taken, not where the actor it may not see stands.
  return McpCapabilityPrincipal::ActiveRequestPermitsObject(&Taken)
             ? FString::Printf(TEXT("An actor named '%s' already exists (%s): delete or rename it, or pick another actorName"), *Name, *Taken.GetPathName())
             : FString::Printf(TEXT("An actor named '%s' already exists: pick another actorName"), *Name);
}
