#pragma once

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/SCS/McpSCSHandlers.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectHash.h"
#include "Foundation/BridgeHelpers/Properties/McpComponentLookup.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"

// A component template edit only rewrote the class default: placed actors copy
// their old component values across the recompile, so the change never reached
// an actor already in a level (a widened trigger stayed narrow in play). Do what
// the Blueprint editor does -- an instance still holding the old default takes
// the new one; an instance someone overrode keeps its value.
//
// SCS components are DUPLICATED from their template, not instanced from it, so
// the template has no archetype instances to walk. Like the engine's fallback in
// FComponentEditorUtils::PropagateDefaultValueChange, go through the owning
// class's instances and find each one's component by name.
namespace McpScsPropagate
{
inline bool ExportNested(UObject *Obj, const FString &Path, FString &Out)
{
  void *Container = nullptr;
  FString Error;
  FProperty *Prop = ResolveNestedPropertyPath(Obj, Path, Container, Error);
  if (!Prop || !Container)
    return false;
  Out.Reset();
  MCP_PROPERTY_EXPORT_TEXT(Prop, Out, Prop->ContainerPtrToValuePtr<void>(Container), nullptr, Obj, PPF_None);
  return true;
}

// A placed copy recorded before it takes a new default, as the Blueprint editor records one
// (FComponentEditorUtils::ApplyDefaultValueChange): a component a construction script made is not transactional and
// must not be (an actor keeps such parts out of the buffer), so its owner is recorded and undo rebuilds the part from
// its template; any other is recorded itself. Only in a step of the edit's own, which ends before the compile
// (FMcpScsEditStep): in any other the copy's package is marked dirty and nothing is recorded, as before.
inline void RecordCopy(UObject *Component)
{
  UActorComponent *Placed = FMcpScsEditStep::bOwnStepOpen ? Cast<UActorComponent>(Component) : nullptr;
  if (Placed && !Placed->IsCreatedByConstructionScript())
    Component->SetFlags(RF_Transactional);
  Component->Modify();
  if (AActor *Owner = Placed ? Placed->GetOwner() : nullptr)
    Owner->Modify();
}

// Old values captured before the template changes, pushed out afterwards.
struct FDefaults
{
  UObject *Template = nullptr;
  UBlueprint *Blueprint = nullptr;
  FName ComponentName;
  TArray<TPair<FString, FString>> Old;

  // The first value read for a path is the one placed copies hold: a second write to it in the same edit reads the
  // first one's value, which a copy moved there by hand holds as its own.
  void Capture(const FString &Path)
  {
    FString Text;
    if (!Old.ContainsByPredicate([&Path](const TPair<FString, FString> &Entry) { return Entry.Key == Path; }) && ExportNested(Template, Path, Text))
      Old.Emplace(Path, Text);
  }

  // A collision setter writes more than the key it was given (a profile also sets
  // the object type and every channel response, and a static mesh stops using its
  // mesh's default collision), so all of it is captured: copies that kept
  // bUseDefaultCollision took the mesh's profile back when they next registered.
  void CaptureCollision()
  {
    for (const TCHAR *Path : {TEXT("BodyInstance.CollisionProfileName"), TEXT("BodyInstance.CollisionEnabled"),
                              TEXT("BodyInstance.ObjectType"), TEXT("BodyInstance.CollisionResponses"),
                              TEXT("BodyInstance.PhysMaterialOverride"), TEXT("bUseDefaultCollision")})
      Capture(Path);
  }

  // The placed actor's own copy of the template: by the name the caller used, or for an inherited native component
  // by its object name (ACharacter's CapsuleComponent is "CollisionCylinder" on every instance).
  UObject *PlacedCopy(UObject *Object) const
  {
    AActor *Actor = Cast<AActor>(Object);
    const UWorld *World = IsValid(Actor) ? Actor->GetWorld() : nullptr;
    if (!World || World->WorldType != EWorldType::Editor)
      return nullptr;
    UObject *Component = static_cast<UObject *>(FindObjectWithOuter(Actor, Template->GetClass(), ComponentName));
    if (!Component)
      Component = static_cast<UObject *>(FindObjectWithOuter(Actor, Template->GetClass(), Template->GetFName()));
    return IsValid(Component) ? Component : nullptr;
  }

  // The placed components still holding a captured value, read before the template changes: Propagate writes them.
  TArray<UObject *> Followers() const
  {
    TArray<UObject *> Actors, Out;
    if (Blueprint && Blueprint->GeneratedClass)
      Blueprint->GeneratedClass->GetDefaultObject()->GetArchetypeInstances(Actors);
    for (UObject *Object : Actors)
    {
      UObject *Component = PlacedCopy(Object);
      FString Current;
      if (Component && Old.ContainsByPredicate([this, Component, &Current](const TPair<FString, FString> &Entry)
                                               { return ExportNested(Component, Entry.Key, Current) && Current == Entry.Value; }))
        Out.Add(Component);
    }
    return Out;
  }

  // Number of placed components that took at least one new default; their paths
  // go to OutPaths when given. A value that did not hold is never counted: it
  // goes to OutFailed as "component path: property", read back after the write.
  int32 Propagate(TArray<FString> *OutPaths = nullptr, TArray<FString> *OutFailed = nullptr) const
  {
    if (Old.Num() == 0 || !Blueprint || !Blueprint->GeneratedClass)
      return 0;
    TArray<UObject *> Actors;
    Blueprint->GeneratedClass->GetDefaultObject()->GetArchetypeInstances(Actors);
    int32 Updated = 0;
    for (UObject *Object : Actors)
    {
      // Placed actors only. The Content Browser's thumbnail scene spawns an
      // instance of the class too, and counting it made instancesUpdated claim a
      // change the level never received.
      UObject *Component = PlacedCopy(Object);
      if (!Component)
        continue;
      // Written the way control_actor edit_component writes a live component,
      // the path whose values are known to hold: Modify, a typed copy of the
      // template's value, then the shared render refresh. The previous
      // no-Modify, text-import, full-reregister write reported every bool
      // (bVisible, CastShadow) as updated while the component kept its old value.
      TArray<TPair<FString, FString>> Written;
      for (const TPair<FString, FString> &Entry : Old)
      {
        FString NewText, Current;
        void *Container = nullptr;
        void *TemplateContainer = nullptr;
        FString Error;
        FProperty *Prop = ResolveNestedPropertyPath(Component, Entry.Key, Container, Error);
        FProperty *TemplateProp = ResolveNestedPropertyPath(Template, Entry.Key, TemplateContainer, Error);
        if (!Prop || !Container || Prop != TemplateProp || !TemplateContainer ||
            !ExportNested(Template, Entry.Key, NewText) || NewText == Entry.Value ||
            !ExportNested(Component, Entry.Key, Current) || Current != Entry.Value)
          continue;
        if (Written.Num() == 0)
          RecordCopy(Component);
        // A mesh through SetStaticMesh, as the JSON writer sets the template's: a raw copy left KnownStaticMesh stale.
        if (UStaticMeshComponent *Mesh = McpStaticMeshOwner(Prop, Container))
          Mesh->SetStaticMesh(McpStaticMeshOwner(TemplateProp, TemplateContainer)->GetStaticMesh());
        // A skeletal mesh likewise: a raw copy kept the bone buffers of the mesh before.
        else if (USkeletalMeshComponent *Skeletal = McpSkeletalMeshOwner(Prop, Container))
          Skeletal->SetSkeletalMesh(Cast<USkeletalMesh>(CastField<FObjectProperty>(TemplateProp)->GetObjectPropertyValue_InContainer(TemplateContainer)), true);
        // An instanced subobject must not be shared with the template, so those
        // still go through text (which resolves to a reference, as before).
        else if (Prop->HasAnyPropertyFlags(CPF_InstancedReference | CPF_ContainsInstancedReference))
          MCP_PROPERTY_IMPORT_TEXT(Prop, *NewText, Prop->ContainerPtrToValuePtr<void>(Container), Component, PPF_None);
        else
          Prop->CopyCompleteValue_InContainer(Container, TemplateContainer);
        Written.Emplace(Entry.Key, NewText);
      }
      if (Written.Num() == 0)
        continue;
      UActorComponent *Live = Cast<UActorComponent>(Component);
      McpRefreshComponentAfterEdit(Live);
      if (Live)
        Live->MarkPackageDirty();
      bool bAllHeld = true;
      for (const TPair<FString, FString> &Entry : Written)
      {
        FString After;
        if (ExportNested(Component, Entry.Key, After) && After == Entry.Value)
          continue;
        bAllHeld = false;
        if (OutFailed)
          OutFailed->Add(FString::Printf(TEXT("%s: %s"), *Component->GetPathName(), *Entry.Key));
      }
      if (!bAllHeld)
        continue;
      if (OutPaths)
        OutPaths->Add(Component->GetPathName());
      ++Updated;
    }
    return Updated;
  }
};

// A later operation in the same batch (any add_component) recompiles the
// Blueprint and re-creates the placed actors, and a placed value that still
// differs from the new template then reads as a deliberate override from that
// point on (a template hidden in op 3 stayed visible on the level instance).
// Every batch operation's defaults are kept here and pushed once more after the
// batch's final compile; an instance that already took the new value, or that
// someone overrode, is left alone by the same old-value test, and one that
// still will not take it is named in the batch's warnings.
inline TArray<TPair<TWeakObjectPtr<UObject>, FDefaults>> &Pending()
{
  static TArray<TPair<TWeakObjectPtr<UObject>, FDefaults>> List;
  return List;
}

inline int32 RepropagatePending(TArray<FString> *OutFailed = nullptr)
{
  int32 Updated = 0;
  for (const TPair<TWeakObjectPtr<UObject>, FDefaults> &Entry : Pending())
  {
    if (Entry.Key.IsValid() && IsValid(Entry.Value.Blueprint))
      Updated += Entry.Value.Propagate(nullptr, OutFailed);
  }
  Pending().Reset();
  return Updated;
}

// The first Max entries only: instancesUpdated carries the count. Every placed path
// for every operation made a 29-operation batch reply 60 KB.
inline TArray<TSharedPtr<FJsonValue>> ToJsonStrings(const TArray<FString> &In, int32 Max = 3)
{
  TArray<TSharedPtr<FJsonValue>> Out;
  for (int32 Index = 0; Index < In.Num() && Index < Max; ++Index)
    Out.Add(MakeShared<FJsonValueString>(In[Index]));
  return Out;
}

// Push one operation's new defaults to the placed instances and record the ones
// that took them. One that did not is retried, and named if it still did not,
// after the batch's final compile (RepropagatePending). instancesUpdated is set
// for every operation that changed a default, 0 included: leaving it out when
// nothing moved read the same as an operation that never propagates.
inline void PropagateAndReport(const FDefaults &Defaults, const TSharedPtr<FJsonObject> &OpSummary)
{
  if (Defaults.Old.Num() == 0)
    return;
  TArray<FString> UpdatedPaths;
  const int32 Updated = Defaults.Propagate(&UpdatedPaths);
  OpSummary->SetNumberField(TEXT("instancesUpdated"), Updated);
  if (Updated > 0)
    OpSummary->SetArrayField(TEXT("updatedInstances"), ToJsonStrings(UpdatedPaths));
}
}
