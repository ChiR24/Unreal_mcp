#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/Level/World/McpLevelFile.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/Reflection/McpPropertyReflection.h"
#include "Domains/ControlActor/List/McpActorBox.h"

// control_actor.list, moved out of the lookup file when near and radius made it two passes: the actors that pass
// the filters (and the radius) are collected and, with near, sorted by distance, then paged and described.
namespace {
struct FMcpListedActor {
  AActor *Actor = nullptr;
  double Distance = 0.0;
  double BoundsSize = 0.0;
};

// How far the point is from the actor's box: 0 when the box contains it, so a big slab under the point is at
// distance 0. OutBoundsSize is the box's half-diagonal, which orders equally near actors: of those containing the
// point, the smallest is the thing at that spot, and the foliage actor, whose box covers the level, comes last.
double McpDistanceToActorBounds(const AActor *Actor, const FVector &Point, double &OutBoundsSize) {
  const FBox Box = McpListedActorBox(Actor);
  OutBoundsSize = Box.GetExtent().Size();
  return McpDistanceToBox(Box, Point);
}
} // namespace

bool UEngineWireSubsystem::HandleControlActorList(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Filter, TagFilter, ClassFilter, FolderFilter;
  Payload->TryGetStringField(TEXT("filter"), Filter);
  Payload->TryGetStringField(TEXT("tag"), TagFilter);
  Payload->TryGetStringField(TEXT("className"), ClassFilter);
  Payload->TryGetStringField(TEXT("folder"), FolderFilter);
  // Several classes in one list, as asset.list takes them.
  TArray<FString> Classes = McpHandlerUtils::GetStringArrayField(Payload, TEXT("classNames"));
  if (!ClassFilter.IsEmpty() || Classes.Num() == 0)
    Classes.Add(ClassFilter);

  double LimitValue = GetJsonNumberField(Payload, TEXT("limit"), 0.0);
  // Default page size: a bare list of a big level used to return every actor.
  const int32 Limit = LimitValue > 0.0
      ? FMath::Max(1, static_cast<int32>(LimitValue))
      : 100;
  // The next page: the reply said hasMore with no way to ask for the rest, so
  // the 90th stair of a staircase could not be listed at all.
  double OffsetValue = GetJsonNumberField(Payload, TEXT("offset"), 0.0);
  const int32 Offset = FMath::Max(0, static_cast<int32>(OffsetValue));
  // Variable values across many actors in one call (which ? blocks hold what took one inspect per block).
  // A name is an actor property, or "Component.Property" for one of its components (StaticMeshComponent.LDMaxDrawDistance).
  TArray<FString> PropertyNames;
  const TArray<TSharedPtr<FJsonValue>> *PropertyNamesArray = nullptr;
  if (Payload->TryGetArrayField(TEXT("propertyNames"), PropertyNamesArray)) {
    for (const TSharedPtr<FJsonValue> &Value : *PropertyNamesArray) {
      if (Value.IsValid() && Value->Type == EJson::String)
        PropertyNames.AddUnique(Value->AsString());
    }
  }
  // near ({x,y,z} or [x,y,z]) and radius: only the actors whose bounds come within radius of the point, nearest
  // first; near alone sorts every matching actor by distance. Each row then carries its distance. It composes with
  // every filter above. An agent that sees something in a screenshot can ask what is at that spot.
  bool bNear = false;
  FVector Near = FVector::ZeroVector;
  if (Payload->HasField(TEXT("near"))) {
    static const TCHAR *const Axes[3] = {TEXT("x"), TEXT("y"), TEXT("z")};
    double Point[3] = {0.0, 0.0, 0.0};
    if (!ReadJsonTriple(Payload->TryGetField(TEXT("near")), Axes, Point)) {
      SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                                TEXT("near must be a world point as [x, y, z] or {x, y, z}"), nullptr);
      return true;
    }
    Near = FVector(Point[0], Point[1], Point[2]);
    bNear = true;
  }
  double Radius = 0.0;
  const bool bRadius = Payload->TryGetNumberField(TEXT("radius"), Radius);
  if (bRadius && (!bNear || Radius < 0.0)) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              bNear ? TEXT("radius is a distance in world units and cannot be negative")
                                    : TEXT("radius is the distance from the point near names: pass near too"),
                              nullptr);
    return true;
  }

  if (!GEditor) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("NO_EDITOR"), TEXT("list needs the editor: none is running"), nullptr);
    return true;
  }
  // bounds: each row's world box, so the extents of a level's blocks (a floor run, a pit wall) come in one call
  // instead of one inspect per actor; scale alone says nothing of a mesh's own size.
  bool bBounds = false;
  Payload->TryGetBoolField(TEXT("bounds"), bBounds);
  TArray<AActor *> AllActors;
  UWorld *SourceWorld = nullptr;
  bool bUsingPieWorld = false;
  // levelPath: a saved level that is not open, so a question about several levels opens none of them. What it loads goes
  // again with Saved, at the end of this call.
  TUniquePtr<McpLevelHandlers::FMcpLevelFile> Saved;
  const FString LevelPath = GetJsonStringField(Payload, TEXT("levelPath"));

  if (!LevelPath.IsEmpty() && !McpLevelHandlers::McpNamesOpenLevel(LevelPath)) {
    if (bNear || bBounds) {
      SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                                TEXT("near, radius and bounds need the world boxes only an open level has: leave them out for a levelPath that is not open"), nullptr);
      return true;
    }
    Saved = MakeUnique<McpLevelHandlers::FMcpLevelFile>(LevelPath);
    if (!Saved->World || !Saved->Listed(AllActors)) {
      SendStandardErrorResponse(this, Socket, RequestId, Saved->Code, Saved->Message, nullptr);
      return true;
    }
    SourceWorld = Saved->World;
  } else if (McpHandlerUtils::IsPlaySessionRunning()) {
    SourceWorld = McpHandlerUtils::GetPlayWorld();
    bUsingPieWorld = true;
    // A withheld play world lists nothing, as a withheld editor world does below.
    if (SourceWorld) {
      for (TActorIterator<AActor> It(SourceWorld); It; ++It) {
        if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) AllActors.Add(*It);
      }
    }
  } else {
    SourceWorld = McpHandlerUtils::GetEditorWorld();
    UEditorActorSubsystem *ActorSS =
        GEditor->GetEditorSubsystem<UEditorActorSubsystem>();
    if (!ActorSS) {
      SendStandardErrorResponse(this, Socket, RequestId, TEXT("SUBSYSTEM_MISSING"),
                                TEXT("EditorActorSubsystem unavailable"), nullptr);
      return true;
    }

    AllActors = McpHandlerUtils::GetAllLevelActors().FilterByPredicate([](const AActor *A) { return McpCapabilityPrincipal::ActiveRequestPermitsObject(A); });
  }

  // GetAllLevelActors deliberately hides templates, transient actors, the
  // builder brush and WorldSettings, so this list is always shorter than the
  // actorCount get_editor_state reports for the same world. Reporting the gap
  // turns what read as a contradiction into an explanation.
  int32 WorldActorCount = Saved ? SourceWorld->PersistentLevel->Actors.Num() : 0;
  if (SourceWorld && !Saved)
  {
    for (TActorIterator<AActor> It(SourceWorld); It; ++It) { WorldActorCount += McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) ? 1 : 0; }
  }

  // First pass: the actors that pass every filter and the radius.
  TArray<FMcpListedActor> Listed;
  for (AActor *Actor : AllActors) {
    if (!Actor)
      continue;
    if (!McpActorNameContains(Actor, Filter))
      continue;
    if (!Classes.ContainsByPredicate([&](const FString &Class) { return McpActorMatchesListFilters(Actor, TagFilter, Class, FolderFilter); }))
      continue;
    double BoundsSize = 0.0;
    const double Distance = bNear ? McpDistanceToActorBounds(Actor, Near, BoundsSize) : 0.0;
    if (bRadius && Distance > Radius)
      continue;
    Listed.Add({Actor, Distance, BoundsSize});
  }
  if (bNear) {
    // Nearest first; equally near, the smaller box first; then by path, so the order never depends on
    // the level's actor order.
    Listed.Sort([](const FMcpListedActor &A, const FMcpListedActor &B) {
      if (A.Distance != B.Distance) return A.Distance < B.Distance;
      if (A.BoundsSize != B.BoundsSize) return A.BoundsSize < B.BoundsSize;
      return A.Actor->GetPathName().Compare(B.Actor->GetPathName()) < 0;
    });
  }

  TArray<TSharedPtr<FJsonValue>> ActorsArray;
  int32 TotalCount = 0;
  // summary: counts by class, tag and outliner folder instead of one row per
  // actor. Learning what a 300-actor level is made of used to take a page of
  // transforms per 100 actors, or a reply too large to return at all.
  bool bSummary = false;
  Payload->TryGetBoolField(TEXT("summary"), bSummary);
  TMap<FString, int32> ByClass, ByTag, ByFolder;

  // Second pass: count, page and describe.
  for (const FMcpListedActor &Item : Listed) {
    AActor *Actor = Item.Actor;
    ++TotalCount;
    if (bSummary) {
      ++ByClass.FindOrAdd(Actor->GetClass()->GetName());
      for (const FName &Tag : Actor->Tags)
        ++ByTag.FindOrAdd(Tag.ToString());
      ++ByFolder.FindOrAdd(McpActorFolder(Actor));
      continue;
    }

    if (TotalCount <= Offset || (Limit > 0 && ActorsArray.Num() >= Limit))
      continue;

    TSharedPtr<FJsonObject> Entry = McpHandlerUtils::CreateResultObject();
    Entry->SetStringField(TEXT("label"), Actor->GetActorLabel());
    Entry->SetStringField(TEXT("name"), Actor->GetName());
    Entry->SetStringField(TEXT("path"), Actor->GetPathName());
    Entry->SetStringField(TEXT("class"), Actor->GetClass()
                                             ? Actor->GetClass()->GetPathName()
                                             : TEXT(""));
    if (bNear)
      Entry->SetNumberField(TEXT("distance"), McpRoundTo(Item.Distance, 10.0));
    // The layout in one call: without these, reading N placements took N get_transform calls.
    if (Actor->GetRootComponent()) {
      const FTransform Transform = Saved ? McpLevelHandlers::McpSavedTransform(Actor->GetRootComponent()) : Actor->GetActorTransform();
      Entry->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(Transform.GetLocation()));
      Entry->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(Transform.Rotator()));
      Entry->SetObjectField(TEXT("scale"), McpHandlerUtils::VectorToJson(Transform.GetScale3D()));
    }
    if (bBounds) {
      const FBox Box = McpListedActorBox(Actor);
      TSharedPtr<FJsonObject> Bounds = MakeShared<FJsonObject>();
      Bounds->SetObjectField(TEXT("min"), McpHandlerUtils::VectorToJson(Box.Min));
      Bounds->SetObjectField(TEXT("max"), McpHandlerUtils::VectorToJson(Box.Max));
      Entry->SetObjectField(TEXT("bounds"), Bounds);
    }
    if (PropertyNames.Num() > 0) {
      TSharedPtr<FJsonObject> Properties = McpHandlerUtils::CreateResultObject();
      // A name this actor's class lacks used to vanish from the reply, which
      // read exactly like "that property is empty". Each value is keyed as it was asked for.
      TArray<TSharedPtr<FJsonValue>> Missing;
      for (const FString &Wanted : PropertyNames) {
        UObject *Owner = nullptr;
        // As JSON, the form get_property answers in: a bool read "False", a float "2.200000" and an array of
        // actors a quoted export string a caller had to parse.
        if (FProperty *Property = McpResolveActorPropertyPath(Actor, Wanted, Owner)) {
          Properties->SetField(Wanted, McpPropertyReflection::ExportPropertyToJsonValueOrText(Owner, Property));
          continue;
        }
        // A struct member of the actor itself (a post process volume's Settings.BloomIntensity) or a deeper
        // path read as missing here while get_property found it: fall back to the resolver get_property uses.
        void *Container = nullptr;
        FString Resolved, Error;
        if (FProperty *Nested = McpResolvePropertyPath(Actor, Wanted, Container, Resolved, Error)) {
          Properties->SetField(Wanted, McpPropertyReflection::ExportPropertyToJsonValueOrText(Container, Nested));
        } else {
          Missing.Add(MakeShared<FJsonValueString>(Wanted));
        }
      }
      Entry->SetObjectField(TEXT("properties"), Properties);
      if (Missing.Num() > 0)
        Entry->SetArrayField(TEXT("missingProperties"), Missing);
    }
    ActorsArray.Add(MakeShared<FJsonValueObject>(Entry));
  }

  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetArrayField(TEXT("actors"), ActorsArray);
  Data->SetNumberField(TEXT("count"), ActorsArray.Num());
  Data->SetNumberField(TEXT("totalCount"), TotalCount);
  Data->SetNumberField(TEXT("excludedCount"), FMath::Max(0, WorldActorCount - AllActors.Num()));
  Data->SetNumberField(TEXT("limit"), Limit);
  Data->SetNumberField(TEXT("offset"), Offset);
  if (bSummary) {
    // [{name, count}], never {name: count}: receipt redaction reads a JSON key
    // as a field name, so a folder, tag or class named like a credential
    // ("Level/Stage/Secrets", a "Token" pickup) lost its count to [REDACTED].
    auto CountsToJson = [](TMap<FString, int32> &Counts) {
      Counts.KeySort(TLess<FString>());
      TArray<TSharedPtr<FJsonValue>> Out;
      for (const TPair<FString, int32> &Pair : Counts) {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Pair.Key.IsEmpty() ? TEXT("(none)") : Pair.Key);
        Row->SetNumberField(TEXT("count"), Pair.Value);
        Out.Add(MakeShared<FJsonValueObject>(Row));
      }
      return Out;
    };
    Data->SetArrayField(TEXT("byClass"), CountsToJson(ByClass));
    Data->SetArrayField(TEXT("byTag"), CountsToJson(ByTag));
    Data->SetArrayField(TEXT("byFolder"), CountsToJson(ByFolder));
  }
  const bool bHasMore = !bSummary && TotalCount > Offset + ActorsArray.Num();
  Data->SetBoolField(TEXT("hasMore"), bHasMore);
  if (bHasMore)
    Data->SetNumberField(TEXT("nextOffset"), Offset + ActorsArray.Num());
  Data->SetBoolField(TEXT("isPieWorld"), bUsingPieWorld);
  if (SourceWorld)
    Data->SetStringField(TEXT("worldName"), SourceWorld->GetName());
  if (Saved)
    Data->SetStringField(TEXT("readFrom"), Saved->bInMemory ? TEXT("memory") : TEXT("file"));
  if (!Filter.IsEmpty())
    Data->SetStringField(TEXT("filter"), Filter);
  SendAutomationResponse(Socket, RequestId, true, Saved ? TEXT("Actors of the saved level listed, without opening it") : TEXT("Actors listed"), Data);
  return true;
}
