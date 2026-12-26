#pragma once

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimPose.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AutomatedAssetImportData.h"
#include "CoreMinimal.h"
#include "Factories/FbxAnimSequenceImportData.h"
#include "Factories/FbxFactory.h"
#include "Factories/FbxImportUI.h"
#include "IAssetTools.h"
#include "MessageLogModule.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/BodySetup.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

// What an import asked of the FBX importer beyond bringing the file in.
struct FMcpFbxImportOptions {
  bool bImportAnimations = false;
  FString SkeletonPath;
  // With SkeletonPath: the skeletal mesh bound to that skeleton, not the take alone.
  bool bImportMesh = false;
  TOptional<bool> CreatePhysicsAsset;
  FString PhysicsAssetPath;
  TOptional<bool> ImportMorphTargets;
  bool Any() const {
    return bImportAnimations || !SkeletonPath.IsEmpty() || bImportMesh || CreatePhysicsAsset.IsSet() ||
           !PhysicsAssetPath.IsEmpty() || ImportMorphTargets.IsSet();
  }
};

inline FMcpFbxImportOptions McpReadFbxImportOptions(const TSharedPtr<FJsonObject> &Payload) {
  FMcpFbxImportOptions Options;
  Options.bImportAnimations = GetJsonBoolField(Payload, TEXT("importAnimations"), false);
  Options.SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
  Options.bImportMesh = GetJsonBoolField(Payload, TEXT("importMesh"), false);
  Options.PhysicsAssetPath = GetJsonStringField(Payload, TEXT("physicsAssetPath"));
  bool bValue = false;
  if (Payload.IsValid() && Payload->TryGetBoolField(TEXT("createPhysicsAsset"), bValue)) {
    Options.CreatePhysicsAsset = bValue;
  }
  if (Payload.IsValid() && Payload->TryGetBoolField(TEXT("importMorphTargets"), bValue)) {
    Options.ImportMorphTargets = bValue;
  }
  return Options;
}

// An FBX carrying a mocap take imports as a bare SkeletalMesh and the animation
// is silently dropped. AssetTools routes an automated import through Interchange
// whenever no factory is named, so naming UFbxFactory is what lets any of these
// options reach the importer at all. Returns nullptr when the caller asked for
// none of this, which leaves the default Interchange path untouched.
inline UFactory *McpMakeFbxFactory(UAutomatedAssetImportData *Owner,
                                   const FMcpFbxImportOptions &Options,
                                   FString &OutError,
                                   FString &OutErrorCode) {
  if (!Options.Any()) {
    return nullptr;
  }
  USkeleton *Skel = Options.SkeletonPath.IsEmpty()
                        ? nullptr
                        : LoadObject<USkeleton>(nullptr, *Options.SkeletonPath);
  // Falling back to a mesh import here would answer a request to retarget a
  // take onto a named rig with an unrelated asset, and call it success.
  if (Skel == nullptr && !Options.SkeletonPath.IsEmpty()) {
    OutError = FString::Printf(TEXT("No Skeleton at %s"), *Options.SkeletonPath);
    OutErrorCode = TEXT("SKELETON_NOT_FOUND");
    return nullptr;
  }
  UPhysicsAsset *Physics = Options.PhysicsAssetPath.IsEmpty()
                               ? nullptr
                               : LoadObject<UPhysicsAsset>(nullptr, *Options.PhysicsAssetPath);
  if (Physics == nullptr && !Options.PhysicsAssetPath.IsEmpty()) {
    OutError = FString::Printf(TEXT("No Physics Asset at %s"), *Options.PhysicsAssetPath);
    OutErrorCode = TEXT("PHYSICS_ASSET_NOT_FOUND");
    return nullptr;
  }
  // A skeleton alone means "import the take against this rig", which is what
  // retargeting a downloaded clip onto an existing character needs. With
  // importMesh the mesh itself is bound to the skeleton instead.
  const bool bTakeAlone = Skel != nullptr && !Options.bImportMesh;
  UFbxFactory *Fbx = NewObject<UFbxFactory>(Owner);
  Fbx->ImportUI->bImportAnimations = Options.bImportAnimations || bTakeAlone;
  Fbx->ImportUI->bAutomatedImportShouldDetectType = false;
  Fbx->ImportUI->bImportMesh = !bTakeAlone;
  Fbx->ImportUI->MeshTypeToImport = bTakeAlone ? FBXIT_Animation : FBXIT_SkeletalMesh;
  Fbx->ImportUI->Skeleton = Skel;
  Fbx->ImportUI->PhysicsAsset = Physics;
  Fbx->ImportUI->bCreatePhysicsAsset = Physics == nullptr && Options.CreatePhysicsAsset.Get(true);
  if (Options.ImportMorphTargets.IsSet()) {
    Fbx->ImportUI->SkeletalMeshImportData->bImportMorphTargets = Options.ImportMorphTargets.GetValue();
  }
  // Interchange, which takes every import without these options, honours the units the file was written in; this
  // factory leaves them unconverted by default, so a character exported in metres (Blender) came in at a hundredth
  // of the size its static meshes did. A file already in centimetres is untouched either way.
  Fbx->ImportUI->SkeletalMeshImportData->bConvertSceneUnit = true;
  Fbx->ImportUI->AnimSequenceImportData->bConvertSceneUnit = true;
  // Mocap rarely lands on a whole frame, and the importer rejects a take that
  // does not, with nobody here to answer the prompt it would otherwise raise.
#if MCP_HAS_FBX_ANIM_SNAP_TO_FRAME_BOUNDARY
  Fbx->ImportUI->AnimSequenceImportData->bSnapToClosestFrameBoundary = true;
#endif
  return Fbx;
}

// Factory imports can produce several assets. A conflict must be refused before any object is retired.
inline bool McpClearImportTarget(const FString &DestPath,
                                 const FString &DestName,
                                 const FString &SourceFile, bool bOverwrite,
                                 FString &OutError,
                                 FString &OutErrorCode, bool bExplicitFactory) {
  TArray<FString> Names;
  Names.Add(DestName);
  // An FBX with options can still write an asset under the source file's name (a take imported beside its
  // character); a plain import takes DestName alone (McpImportAndCollect).
  if (bExplicitFactory) {
    Names.AddUnique(ObjectTools::SanitizeObjectName(FPaths::GetBaseFilename(SourceFile)));
  }
  // Ask the registry, not memory: whether the asset happens to be loaded is
  // exactly the accident that made this call non-deterministic to begin with.
  IAssetRegistry &Registry =
      FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry")
          .Get();
  // The editor renames nothing while it still discovers assets (the first minute after a start), so an import that
  // takes another name than the source file's stood under that one: refused before anything changes.
  if (Names.Num() > 1 && Registry.IsLoadingAssets()) {
    OutError = TEXT("The editor is still discovering assets and renames nothing until it is done, so the import could not take its name. Nothing was changed: call again in a moment.");
    OutErrorCode = TEXT("ASSET_DISCOVERY_RUNNING");
    return false;
  }
  // Check the alternate before the destination. A factory import must never delete a live destination.
  for (int32 I = Names.Num() - 1; I >= 0; --I) {
    const FString& Name = Names[I];
    const FString Target = McpToObjectPath(DestPath / Name);
    McpMoveDeletedAside(DestPath / Name);
    if (!Registry.GetAssetByObjectPath(MCP_ASSET_REGISTRY_OBJECT_PATH(Target), false).IsValid() &&
        !FindObject<UObject>(nullptr, *Target) && !FPackageName::DoesPackageExist(DestPath / Name)) {
      continue;
    }
    // The source file's name when it is not the destination is no target of this call, yet the FBX importer would
    // replace that asset: a take imported beside its character deleted the character's mesh, and saving the wreck
    // crashed the editor. It is refused, never deleted.
    if (bExplicitFactory && Name != DestName) {
      OutError = FString::Printf(TEXT("%s/%s has the source file's name, so the importer would replace it instead of making %s. ")
                                 TEXT("Nothing was changed: import into a folder without it."), *DestPath, *Name, *DestName);
      OutErrorCode = TEXT("SOURCE_NAME_TAKEN");
      return false;
    }
    if (bOverwrite && !bExplicitFactory) {
      continue;
    }
    OutError = FString::Printf(TEXT("%s/%s already exists. %s Nothing was changed."), *DestPath, *Name, bExplicitFactory
        ? TEXT("An FBX with skeleton or animation options never replaces an asset: reimport puts the file into it, keeping its skeleton, its import options and what uses it. Or take a free name.")
        : TEXT("Pass overwrite: true to replace it in place, keeping what points at it, or choose an empty destination."));
    OutErrorCode = bOverwrite ? TEXT("REPLACE_FAILED") : TEXT("DESTINATION_OCCUPIED");
    return false;
  }
  return true;
}

// Why an import that brought something in did not do what was asked: a take asked alone (skeletonPath without
// importMesh) that came out as no take, which is not renamed onto the destination, or importAnimations on a file that
// held no take (the FBX importer made a skeletal mesh of a static one instead). Empty when it is what was asked.
inline FString McpTakeProblem(const FMcpFbxImportOptions &Options, const UObject &Asset, const TArray<UObject *> &Imported, FString &OutCode) {
  if (Options.bImportAnimations && Options.SkeletonPath.IsEmpty() && !Imported.ContainsByPredicate([](const UObject *O) { return O && O->IsA<UAnimSequence>(); })) {
    OutCode = TEXT("NO_ANIMATION_TAKE");
    return FString::Printf(TEXT("importAnimations asked for the file's animation takes, but it holds none (the importer made %s %s): import it without importAnimations for the mesh alone."),
                           *Asset.GetClass()->GetName(), *Asset.GetPathName());
  }
  if (Options.SkeletonPath.IsEmpty() || Options.bImportMesh || Asset.IsA<UAnimSequence>()) {
    return FString();
  }
  OutCode = TEXT("IMPORT_FAILED");
  return FString::Printf(TEXT("No animation take came out of the file (the importer made %s %s); the engine errors say why."),
                         *Asset.GetClass()->GetName(), *Asset.GetPathName());
}

// The asset an import is about: a mesh before its animations, before its materials and textures. The first one the
// importer happened to return could be a texture, which then took the destination name.
inline UObject *McpPickPrimaryImport(const TArray<UObject *> &Imported) {
  for (UClass *Kind : {USkeletalMesh::StaticClass(), UStaticMesh::StaticClass(), UAnimSequence::StaticClass(), UObject::StaticClass()}) {
    for (UObject *Object : Imported) {
      if (Object && Object->IsA(Kind)) {
        return Object;
      }
    }
  }
  return nullptr;
}

// Object paths of the assets directly in a folder.
inline TSet<FString> McpAssetPathsIn(const FString &Folder) {
  TArray<FAssetData> Found;
  FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().GetAssetsByPath(FName(*Folder), Found,
                                                                                                  false);
  TSet<FString> Paths;
  for (const FAssetData &Data : Found) {
    Paths.Add(MCP_ASSET_DATA_GET_SOFT_PATH(Data));
  }
  return Paths;
}

// The FBX factory hands back the mesh alone: the takes it made beside it were neither listed nor saved, so they were
// gone after a restart. What appeared in the folder during the import joins the list.
inline void McpAddFolderNewcomers(const FString &Folder, const TSet<FString> &Before, TArray<UObject *> &Imported) {
  for (const FString &Path : McpAssetPathsIn(Folder)) {
    UObject *Object = Before.Contains(Path) ? nullptr : FSoftObjectPath(Path).ResolveObject();
    if (Object && !Imported.Contains(Object)) {
      Imported.Add(Object);
    }
  }
}

// While one of these lives, no Message Log window opens. The legacy FBX importer (UFbxFactory, the FBX reimport factories)
// keeps its messages for the Message Log's FBX Import page and opens that window when it is done (FFbxLogger's
// destructor), on any message, a note that a file has no smoothing groups too: it brought a minimized editor to the front
// over whatever the user was doing. The messages still go to that page, and through the request's log capture into the
// reply's warnings; an error's window is held back as well. The display switch is the Message Log module's own, and the
// main frame turns it on at startup as !FApp::IsUnattended() on every 5.0-5.8, which is what it is set back to. Not
// FFbxLoggerSetter(Importer, true): it still opens the window on an error, and before 5.4 a plugin cannot link it
// (FFbxImporter's SetLogger and ClearLogger are exported from UnrealEd only from 5.4 on).
struct FMcpNoMessageLogWindow {
  FMcpNoMessageLogWindow() { Module().EnableMessageLogDisplay(false); }
  ~FMcpNoMessageLogWindow() { Module().EnableMessageLogDisplay(!FApp::IsUnattended()); }
  static FMessageLogModule &Module() { return FModuleManager::LoadModuleChecked<FMessageLogModule>(TEXT("MessageLog")); }
};

// Imports the file; with the FBX factory, what appeared in the folder joins what the factory handed back.
// A take whose root bone plays at another scale than the mesh's reference pose draws the character that much bigger or
// smaller. Blender's FBX "Armature" node does it: the importer leaves it out of the bones, so a metre file's unit scale
// on it reaches the mesh's root but not the takes, which are read relative to it (a 93 cm character played as a blob).
inline TArray<TSharedPtr<FJsonValue>> McpTakeScaleWarnings(const USkeletalMesh &Mesh, const TArray<UObject *> &Imported) {
  TArray<FString> Takes;
  double Ratio = 1.0;
  const FReferenceSkeleton &Ref = Mesh.GetRefSkeleton();
  const double RefScale = Ref.GetNum() > 0 ? Ref.GetRefBonePose()[0].GetScale3D().GetAbsMax() : 0.0;
  for (UObject *Object : Imported) {
    UAnimSequence *Take = Cast<UAnimSequence>(Object);
    if (!Take || RefScale <= 0.0 || Take->GetSkeleton() != Mesh.GetSkeleton()) {
      continue;
    }
    FAnimPose Pose;
    UAnimPoseExtensions::GetAnimPoseAtFrame(Take, 0, FAnimPoseEvaluationOptions(), Pose);
    const double TakeRatio =
        UAnimPoseExtensions::GetBonePose(Pose, Ref.GetBoneName(0), EAnimPoseSpaces::Local).GetScale3D().GetAbsMax() / RefScale;
    if (TakeRatio < 0.5 || TakeRatio > 2.0) {
      Ratio = Takes.Num() == 0 ? TakeRatio : Ratio;
      Takes.Add(Take->GetName());
    }
  }
  TArray<TSharedPtr<FJsonValue>> Warnings;
  if (Takes.Num() > 0) {
    Warnings.Add(MakeShared<FJsonValueString>(FString::Printf(
        TEXT("%d take(s) play the character at %g times its size (%s): their root bone is read relative to a node the "
             "mesh's reference pose includes (Blender's Armature node carrying the file's unit scale). Export the "
             "character in centimetres with that node at scale 1 (Blender: unit scale 0.01, the armature's scale "
             "applied), then import it again."),
        Takes.Num(), Ratio, *FString::Join(Takes, TEXT(", ")))));
  }
  return Warnings;
}

// The engine takes a picture whose colours look like one for a normal map, sRGB off: a scene of blue and violet blocks came in
// washed out, and nothing said why. A texture named as a normal map is one.
inline void McpWarnTakenForNormalMap(const TArray<UObject *> &Imported, const TSharedPtr<FJsonObject> &Resp) {
  for (const UObject *Object : Imported) {
    const UTexture *Texture = Cast<UTexture>(Object);
    const FString Name = Texture ? Texture->GetName().ToLower() : FString();
    if (!Texture || Texture->CompressionSettings != TC_Normalmap || Name.Contains(TEXT("norm")) || Name.Contains(TEXT("nrm")) ||
        Name.EndsWith(TEXT("_n")) || Name.EndsWith(TEXT("_nor"))) {
      continue;
    }
    McpHandlerUtils::AppendWarning(Resp, FString::Printf(TEXT("%s was taken for a normal map by its colours (TC_Normalmap, sRGB "
        "off). If it is a picture: manage_asset set_compression_settings TC_Default, then inspect set_property SRGB true."),
        *Texture->GetPathName()));
  }
}

// What a static mesh is after its import: the next call judged its size and painted its slots, and had to ask for both
// first. materials are rows as mesh_materials takes them.
inline TSharedPtr<FJsonObject> McpImportedMesh(const UStaticMesh &Mesh) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  // With Nanite LOD 0 is the fallback, a hundredth of what is drawn.
  Out->SetNumberField(TEXT("triangles"), Mesh.HasValidNaniteData() ? Mesh.GetNumNaniteTriangles() : Mesh.GetNumTriangles(0));
  Out->SetObjectField(TEXT("size"), McpHandlerUtils::VectorToJson(FVector(Mesh.GetBounds().BoxExtent) * 2.0));
  Out->SetBoolField(TEXT("nanite"), MCP_STATIC_MESH_NANITE_ENABLED(&Mesh));
  Out->SetNumberField(TEXT("collisionShapes"), Mesh.GetBodySetup() ? Mesh.GetBodySetup()->AggGeom.GetElementCount() : 0);
  TArray<TSharedPtr<FJsonValue>> Materials;
  for (const FStaticMaterial &Slot : Mesh.GetStaticMaterials()) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("slot"), Slot.MaterialSlotName.ToString());
    Row->SetStringField(TEXT("materialPath"), Slot.MaterialInterface ? Slot.MaterialInterface->GetPathName() : FString());
    Materials.Add(MakeShared<FJsonValueObject>(Row));
  }
  Out->SetArrayField(TEXT("materials"), Materials);
  return Out;
}

// Everything the import made besides the primary asset, what a static mesh is, and for a skeletal mesh the skeleton, physics
// asset, bone and morph target counts it ended up with, so the next call can use them without searching.
inline void McpDescribeImport(const TArray<UObject *> &Imported, const UObject *Primary, UObject *Reloaded,
                              const TSharedPtr<FJsonObject> &Resp) {
  TArray<TSharedPtr<FJsonValue>> Others;
  for (const UObject *Object : Imported) {
    if (Object && Object != Primary && Others.Num() < 50) {
      Others.Add(MakeShared<FJsonValueString>(Object->GetPathName()));
    }
  }
  if (Others.Num() > 0) {
    Resp->SetArrayField(TEXT("alsoImported"), Others);
  }
  if (const UStaticMesh *Static = Cast<UStaticMesh>(Reloaded)) {
    Resp->SetObjectField(TEXT("mesh"), McpImportedMesh(*Static));
  }
  if (USkeletalMesh *Mesh = Cast<USkeletalMesh>(Reloaded)) {
    Resp->SetStringField(TEXT("skeleton"), Mesh->GetSkeleton() ? Mesh->GetSkeleton()->GetPathName() : FString());
    Resp->SetStringField(TEXT("physicsAsset"), Mesh->GetPhysicsAsset() ? Mesh->GetPhysicsAsset()->GetPathName() : FString());
    Resp->SetNumberField(TEXT("bones"), Mesh->GetRefSkeleton().GetNum());
    Resp->SetNumberField(TEXT("morphTargets"), Mesh->GetMorphTargets().Num());
    const TArray<TSharedPtr<FJsonValue>> Warnings = McpTakeScaleWarnings(*Mesh, Imported);
    if (Warnings.Num() > 0) {
      Resp->SetArrayField(TEXT("warnings"), Warnings);
    }
  }
  McpWarnTakenForNormalMap(Imported, Resp);
}
