// =============================================================================
// McpVersionCompatibility.h
// =============================================================================
// UE 5.0 - 5.9 API Compatibility Macros
//
// These macros abstract API differences between UE versions to allow the same
// code to compile across UE 5.0, 5.1, 5.2, 5.3, 5.4, 5.5, 5.6, 5.7, 5.8, and 5.9.
//
// REFACTORING NOTES:
// - Extracted from McpHelpers.h for better organization
// - Include this file FIRST before other engine includes
// - All version-specific APIs should use these macros
//
// Copyright (c) 2025 EngineWire Contributors
// =============================================================================

#pragma once

// UE 5.0 engine headers (ConcurrentLinearAllocator.h among them) use Clang's __has_feature under MSVC.
// EngineWire.Build.cs defines it for the whole target on 5.0-5.2; this covers a file compiled without that.
#if defined(_MSC_VER) && !defined(__has_feature)
#define __has_feature(x) 0
#endif

#include "Runtime/Launch/Resources/Version.h"
#include "Misc/Crc.h"
#include <type_traits>

// The MCP_HAS_* feature macros (cinematic camera, media, MRQ, take recorder,
// replay, SMAA, ...) are always defined, to 1 or 0, by EngineWire.Build.cs.

// MCP_DISALLOW_SHRINKING is passed as the bAllowShrinking argument to
// TArray::RemoveAt. On UE 5.6+ it is the EAllowShrinking enum
// (EAllowShrinking::No on the modern path). On older UE it falls back to
// `false`, which maps to the legacy `bool bAllowShrinking` parameter that
// existed before the enum was introduced. Both paths mean "do not shrink";
// the fallback value is intentionally the legacy bool, not the modern enum.
#if __has_include("Containers/AllowShrinking.h")
#include "Containers/AllowShrinking.h"
#define MCP_DISALLOW_SHRINKING EAllowShrinking::No
#else
#define MCP_DISALLOW_SHRINKING false
#endif

// A TArray hashes as its elements combined (GetTypeHash(const TArray&)) from the engine that declares it
// (MCP_HAS_ARRAY_TYPE_HASH); before, a map keyed by an array has no hash, so the same one is given here.
#if !MCP_HAS_ARRAY_TYPE_HASH
#include "Containers/Array.h"
template <typename InElementType, typename InAllocatorType>
uint32 GetTypeHash(const TArray<InElementType, InAllocatorType>& A)
{
	uint32 Hash = 0;
	for (const InElementType& Each : A)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Each));
	}
	return Hash;
}
#endif

// FString::ConstructFromPtrSize makes a string of the first Size characters at Ptr; the engines before it take the
// count and pointer as a constructor.
#if MCP_HAS_STRING_CONSTRUCT_FROM_PTR_SIZE
#define MCP_STRING_FROM_PTR_SIZE(Ptr, Size) FString::ConstructFromPtrSize((Ptr), (Size))
#else
#define MCP_STRING_FROM_PTR_SIZE(Ptr, Size) FString((Size), (Ptr))
#endif

// A texture's Maximum Texture Size: read through UTexture::GetMaxTextureSize where the engine has it, else the property.
#if MCP_HAS_TEXTURE_MAX_SIZE_GETTER
#define MCP_TEXTURE_MAX_SIZE(Texture) ((Texture).GetMaxTextureSize())
#else
#define MCP_TEXTURE_MAX_SIZE(Texture) ((Texture).MaxTextureSize)
#endif

// A world's renderer feature level: UWorld::GetFeatureLevel where the engine has it (5.3 deprecates the field), else the
// public FeatureLevel field.
#if MCP_HAS_WORLD_GET_FEATURE_LEVEL
#define MCP_WORLD_FEATURE_LEVEL(World) ((World)->GetFeatureLevel())
#else
#define MCP_WORLD_FEATURE_LEVEL(World) (ERHIFeatureLevel::Type((World)->FeatureLevel))
#endif

// The max-distance cutoff below which a cloth vertex is kinematic: named on FClothTetherData from 5.8, the same 0.1
// literal in GenerateTethers before.
#if MCP_HAS_CLOTH_TETHER_KINEMATIC_THRESHOLD
#define MCP_CLOTH_KINEMATIC_DISTANCE_THRESHOLD (FClothTetherData::KinematicDistanceThreshold)
#else
#define MCP_CLOTH_KINEMATIC_DISTANCE_THRESHOLD (0.1f)
#endif

// A groom asset's source hair description: loaded by the namespace-level EHairDescriptionType from 5.7, and before it
// UGroomAsset's own EHairDescriptionType with GetHairDescription returning the source one.
#if MCP_HAS_GROOM_LOAD_HAIR_DESCRIPTION
#define MCP_GROOM_DESCRIPTION_SOURCE (EHairDescriptionType::Source)
#define MCP_GROOM_SOURCE_DESCRIPTION(Groom) ((Groom).LoadHairDescription(EHairDescriptionType::Source))
#else
#define MCP_GROOM_DESCRIPTION_SOURCE (UGroomAsset::EHairDescriptionType::Source)
#define MCP_GROOM_SOURCE_DESCRIPTION(Groom) ((Groom).GetHairDescription())
#endif

// Where a Niagara emitter instance simulates (CPU or GPU): its own GetSimTarget where the engine has it, else the
// emitter data it runs.
#if MCP_HAS_NIAGARA_EMITTER_GET_SIM_TARGET
#define MCP_NIAGARA_EMITTER_SIM_TARGET(Emitter) ((Emitter).GetSimTarget())
#elif MCP_HAS_NIAGARA_EMITTER_INSTANCE_CACHED_DATA
#define MCP_NIAGARA_EMITTER_SIM_TARGET(Emitter) ((Emitter).GetCachedEmitterData()->SimTarget)
#else
#define MCP_NIAGARA_EMITTER_SIM_TARGET(Emitter) ((Emitter).GetCachedEmitter()->SimTarget)
#endif

// A platform's extension folder (Engine/Platforms/<Platform>).
#if MCP_HAS_PATHS_ENGINE_PLATFORM_EXTENSION_DIR
#define MCP_ENGINE_PLATFORM_EXTENSION_DIR(Platform) FPaths::EnginePlatformExtensionDir(*(Platform))
#else
#define MCP_ENGINE_PLATFORM_EXTENSION_DIR(Platform) FPaths::Combine(FPaths::EnginePlatformExtensionsDir(), (Platform))
#endif

// =============================================================================
// StructUtils header relocation (UE 5.0-5.4 vs 5.5+)
// =============================================================================
// StructUtils merged into CoreUObject in 5.5 and the headers moved under a
// StructUtils/ prefix. The engine kept forwarding shims at the old paths behind
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_5, then DELETED them in 5.8:
//
//   UE 5.0-5.4  UUserDefinedStruct -> "Engine/UserDefinedStruct.h"
//               FInstancedStruct   -> "InstancedStruct.h"  (StructUtils plugin)
//   UE 5.5-5.7  both the new StructUtils/ paths and the old shims resolve
//   UE 5.8+     ONLY the StructUtils/ paths exist
//
// Five files included the StructUtils/ paths unconditionally, which cannot
// resolve on 5.0-5.4 — so the plugin could not compile there at all, despite
// claiming 5.0-5.9 support. Probing with __has_include rather than
// ENGINE_MINOR_VERSION keeps this correct if a path moves again, and mirrors
// the MCP_MOVIE_PIPELINE_CONFIG_HEADER pattern below.
#if __has_include("StructUtils/UserDefinedStruct.h")
#define MCP_USER_DEFINED_STRUCT_HEADER "StructUtils/UserDefinedStruct.h"
#else
#define MCP_USER_DEFINED_STRUCT_HEADER "Engine/UserDefinedStruct.h"
#endif

#if __has_include("StructUtils/InstancedStruct.h")
#define MCP_INSTANCED_STRUCT_HEADER "StructUtils/InstancedStruct.h"
#else
#define MCP_INSTANCED_STRUCT_HEADER "InstancedStruct.h"
#endif

// FHitResult has its own header from 5.1; 5.0 declares it in EngineTypes.h.
#if __has_include("Engine/HitResult.h")
#define MCP_HIT_RESULT_HEADER "Engine/HitResult.h"
#else
#define MCP_HIT_RESULT_HEADER "Engine/EngineTypes.h"
#endif

// USkeletalBodySetup has its own header on newer engines; older ones declare it in PhysicsAsset.h.
#if __has_include("PhysicsEngine/SkeletalBodySetup.h")
#define MCP_SKELETAL_BODY_SETUP_HEADER "PhysicsEngine/SkeletalBodySetup.h"
#else
#define MCP_SKELETAL_BODY_SETUP_HEADER "PhysicsEngine/PhysicsAsset.h"
#endif

// FSkinWeightProfileInfo is declared under Rendering/ on newer engines, under Animation/ on older ones.
#if __has_include("Rendering/SkinWeightProfile.h")
#define MCP_SKIN_WEIGHT_PROFILE_HEADER "Rendering/SkinWeightProfile.h"
#else
#define MCP_SKIN_WEIGHT_PROFILE_HEADER "Animation/SkinWeightProfile.h"
#endif

// EMaterialDomain has its own header from 5.2 (StaticEnum<EMaterialDomain>() needs it there); 5.0 and 5.1 declare it
// in MaterialShared.h.
#if __has_include("MaterialDomain.h")
#define MCP_MATERIAL_DOMAIN_HEADER "MaterialDomain.h"
#else
#define MCP_MATERIAL_DOMAIN_HEADER "MaterialShared.h"
#endif

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
#define MCP_HAS_MOVIE_SCENE_SHOT_METADATA 1
#else
#define MCP_HAS_MOVIE_SCENE_SHOT_METADATA 0
#endif

// ARecastNavMesh::GetNavMeshTilesAt(X, Y, ...) fills FNavTileRefs from 5.5 (the int32 tile index overload is deprecated
// there) and tile indices before.
#if MCP_HAS_NAV_TILE_REFS
#define MCP_NAV_TILE_ID FNavTileRef
#else
#define MCP_NAV_TILE_ID int32
#endif

// EGetObjectsFlags (UObject/FindObjectFlags.h) replaced the `bool bIncludeNestedObjects` parameter of
// ForEachObjectWithPackage/ForEachObjectWithOuter in 5.8; the bool overload still exists there but is
// deprecated. The enum does NOT exist before 5.8 (measured: it appears in no public CoreUObject header of
// 5.5/5.6/5.7), so naming it unconditionally is a hard compile error on those versions, not a warning.
// MCP_GET_OBJECTS_NO_NESTED expands to whichever spelling the compiling engine accepts; both mean "do not
// walk nested objects" (5.8's deprecated shim forwards `false` to exactly EGetObjectsFlags::None).
#ifndef MCP_HAS_GET_OBJECTS_FLAGS
  #if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
    #define MCP_HAS_GET_OBJECTS_FLAGS 1
  #else
    #define MCP_HAS_GET_OBJECTS_FLAGS 0
  #endif
#endif

#if MCP_HAS_GET_OBJECTS_FLAGS
  #define MCP_GET_OBJECTS_NO_NESTED EGetObjectsFlags::None
  #define MCP_GET_OBJECTS_NESTED EGetObjectsFlags::IncludeNestedObjects
#else
  #define MCP_GET_OBJECTS_NO_NESTED false
  #define MCP_GET_OBJECTS_NESTED true
#endif

// FCoreDelegates::GetOnPostEngineInit() replaces the OnPostEngineInit member, deprecated in 5.8 (FeatureDetection.json
// GET_ON_POST_ENGINE_INIT); MCP_ON_POST_ENGINE_INIT() names the same delegate on every engine.
#if MCP_HAS_GET_ON_POST_ENGINE_INIT
  #define MCP_ON_POST_ENGINE_INIT() FCoreDelegates::GetOnPostEngineInit()
#else
  #define MCP_ON_POST_ENGINE_INIT() FCoreDelegates::OnPostEngineInit
#endif

// FMath::CountBits64 counts a 64-bit word's set bits; 5.8 deprecates CountBits for 64-bit values in its favour, and engines
// before it count a uint64 with CountBits (FeatureDetection.json COUNT_BITS64).
#if MCP_HAS_COUNT_BITS64
  #define MCP_COUNT_BITS64(Bits) FMath::CountBits64(Bits)
#else
  #define MCP_COUNT_BITS64(Bits) FMath::CountBits(Bits)
#endif

// A property made at run time (new FIntProperty(Owner, Name MCP_PROPERTY_CTOR_FLAGS(RF_Transient))): engines before 5.8 take
// its object flags after the name, 5.8 constructs it from owner and name alone (FeatureDetection.json PROPERTY_CTOR_NO_FLAGS).
#if MCP_HAS_PROPERTY_CTOR_NO_FLAGS
  #define MCP_PROPERTY_CTOR_FLAGS(Flags)
#else
  #define MCP_PROPERTY_CTOR_FLAGS(Flags) , Flags
#endif

// ControlRigBlueprintFactory availability
// Available in all UE 5.x versions, but header location varies
#ifndef MCP_HAS_CONTROLRIG_FACTORY
  #if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
    #define MCP_HAS_CONTROLRIG_FACTORY 1
  #else
    #define MCP_HAS_CONTROLRIG_FACTORY 0
  #endif
#endif

// =============================================================================
// Material resource lookup (feature level through 5.6, shader platform from 5.7)
// =============================================================================
// UMaterial::GetMaterialResource took ERHIFeatureLevel::Type at the 5.1.1-5.6.1
// release tags (and locally in 5.0) and takes EShaderPlatform in 5.7 and 5.8.
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
  #define MCP_GET_MATERIAL_RESOURCE(Material) (Material)->GetMaterialResource(GMaxRHIShaderPlatform)
#else
  #define MCP_GET_MATERIAL_RESOURCE(Material) (Material)->GetMaterialResource(GMaxRHIFeatureLevel)
#endif

// UStaticMesh's Nanite switch is IsNaniteEnabled() from 5.3 and the NaniteSettings member before. Its settings are
// GetNaniteSettings() from 5.7, where the member is deprecated ("will become private soon"), and the member before;
// the non-const accessor hands back the member itself, as SetNaniteSettings writes it.
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 3)
  #define MCP_STATIC_MESH_NANITE_ENABLED(Mesh) ((Mesh)->IsNaniteEnabled())
#else
  #define MCP_STATIC_MESH_NANITE_ENABLED(Mesh) ((Mesh)->NaniteSettings.bEnabled)
#endif
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
  #define MCP_STATIC_MESH_NANITE_SETTINGS(Mesh) ((Mesh)->GetNaniteSettings())
#else
  #define MCP_STATIC_MESH_NANITE_SETTINGS(Mesh) ((Mesh)->NaniteSettings)
#endif

// A mesh component's overlay material (UMeshComponent::SetOverlayMaterial, a translucent second pass over the mesh's
// own materials) arrived in 5.1; 5.0 draws a mesh with its own materials only.
#ifndef MCP_HAS_MESH_OVERLAY_MATERIAL
  #if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1)
    #define MCP_HAS_MESH_OVERLAY_MATERIAL 1
  #else
    #define MCP_HAS_MESH_OVERLAY_MATERIAL 0
  #endif
#endif

// =============================================================================
// Material API Compatibility (UE 5.0 vs 5.1+)
// =============================================================================
// UE 5.0: Material->Expressions (direct TArray access)
// UE 5.1+: Material->GetEditorOnlyData()->ExpressionCollection.Expressions

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
  #define MCP_GET_MATERIAL_EXPRESSIONS(Material) \
    (Material)->GetEditorOnlyData()->ExpressionCollection.Expressions
  #define MCP_GET_FUNCTION_EXPRESSIONS(Function) \
    (Function)->GetEditorOnlyData()->ExpressionCollection.Expressions
  #define MCP_GET_MATERIAL_INPUT(Material, InputName) \
    (Material)->GetEditorOnlyData()->InputName
  // The object a material's or a material function's graph lives in beside the host itself (none on 5.0): an undo
  // step records it with the host.
  #define MCP_MATERIAL_GRAPH_HOLDER(Host) \
    static_cast<UObject*>((Host)->GetEditorOnlyData())
#else
  #define MCP_MATERIAL_GRAPH_HOLDER(Host) \
    static_cast<UObject*>(nullptr)
  #define MCP_GET_MATERIAL_EXPRESSIONS(Material) \
    (Material)->Expressions
  #define MCP_GET_FUNCTION_EXPRESSIONS(Function) \
    (Function)->FunctionExpressions
  #define MCP_GET_MATERIAL_INPUT(Material, InputName) \
    (Material)->InputName
#endif

// =============================================================================
// Niagara API Compatibility (UE 5.0 vs 5.1+)
// =============================================================================
// UE 5.0: FNiagaraEmitterHandle::GetInstance() returns UNiagaraEmitter*
// UE 5.1+: Returns FVersionedNiagaraEmitter

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
  #define MCP_NIAGARA_EMITTER_DATA_TYPE FVersionedNiagaraEmitterData
  #define MCP_GET_EMITTER_DATA(Handle) (Handle).GetEmitterData()
  #define MCP_GET_LATEST_EMITTER_DATA(Emitter) (Emitter)->GetLatestEmitterData()
  // The reflected type an emitter's data is read through by property name.
  #define MCP_NIAGARA_EMITTER_DATA_STRUCT() FVersionedNiagaraEmitterData::StaticStruct()
#else
  #define MCP_NIAGARA_EMITTER_DATA_TYPE UNiagaraEmitter
  #define MCP_GET_EMITTER_DATA(Handle) (&(Handle))->GetInstance()
  #define MCP_GET_LATEST_EMITTER_DATA(Emitter) (Emitter)
  #define MCP_NIAGARA_EMITTER_DATA_STRUCT() UNiagaraEmitter::StaticClass()
#endif

// =============================================================================
// AssetRegistry API Compatibility (UE 5.0 vs 5.1+)
// =============================================================================
// UE 5.0: FARFilter uses ClassNames (TArray<FName>)
// UE 5.1+: FARFilter uses ClassPaths (TArray<FTopLevelAssetPath>)

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
  #define MCP_HAS_ASSET_CLASS_PATHS 1
#else
  #define MCP_HAS_ASSET_CLASS_PATHS 0
#endif

// A class as the registry and the Blueprint interface calls name it (MCP_CLASS_ID), and a class added to an
// FARFilter, loaded (MCP_AR_FILTER_ADD_CLASS) or by its package and name (MCP_AR_FILTER_ADD_CLASS_PATH).
#if MCP_HAS_ASSET_CLASS_PATHS
  #define MCP_CLASS_ID(Class) (Class)->GetClassPathName()
  #define MCP_AR_FILTER_ADD_CLASS(Filter, Class) (Filter).ClassPaths.Add((Class)->GetClassPathName())
  #define MCP_AR_FILTER_ADD_CLASS_PATH(Filter, Package, Name) (Filter).ClassPaths.Add(FTopLevelAssetPath(FName(Package), FName(Name)))
#else
  #define MCP_CLASS_ID(Class) (Class)->GetFName()
  #define MCP_AR_FILTER_ADD_CLASS(Filter, Class) (Filter).ClassNames.Add((Class)->GetFName())
  #define MCP_AR_FILTER_ADD_CLASS_PATH(Filter, Package, Name) (Filter).ClassNames.Add(FName(Name))
#endif

// =============================================================================
// FAssetData API Compatibility (UE 5.0 vs 5.1+)
// =============================================================================
// UE 5.0: AssetClass (FName), no GetSoftObjectPath()
// UE 5.1+: AssetClassPath (FTopLevelAssetPath), GetSoftObjectPath()

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
  #define MCP_ASSET_DATA_GET_CLASS_PATH(AssetData) (AssetData).AssetClassPath.ToString()
  #define MCP_ASSET_DATA_GET_SOFT_PATH(AssetData) (AssetData).GetSoftObjectPath().ToString()
  // IAssetRegistry::GetAssetByObjectPath's argument for an object path string.
  #define MCP_ASSET_REGISTRY_OBJECT_PATH(Path) FSoftObjectPath(Path)
#else
  #define MCP_ASSET_DATA_GET_CLASS_PATH(AssetData) (AssetData).AssetClass.ToString()
  // ObjectPath, not PackageName: ObjectPath yields "/Game/Foo.Foo" while
  // PackageName yields "/Game/Foo", so the old fallback handed callers a package
  // path where they expected an object path — a different string shape, not just
  // an older spelling. UE 5.0's FAssetData::ObjectPath is the exact equivalent
  // of the 5.1+ GetSoftObjectPath() used in the branch above.
  #define MCP_ASSET_DATA_GET_SOFT_PATH(AssetData) (AssetData).ObjectPath.ToString()
  #define MCP_ASSET_REGISTRY_OBJECT_PATH(Path) FName(*(Path))
#endif

// =============================================================================
// FProperty ExportText API Compatibility (UE 5.0 vs 5.1+)
// =============================================================================
// UE 5.0: ExportTextItem()
// UE 5.1+: ExportTextItem_Direct()
// Both always write the value. UE 5.0's ExportText_Direct skips a value identical to the default it is handed, and a
// null default reads as zeroed memory, so every 0 and false exported as an empty string there.

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
  #define MCP_PROPERTY_EXPORT_TEXT(Property, OutText, ValuePtr, DefaultValuePtr, Container, Flags) \
    (Property)->ExportTextItem_Direct(OutText, ValuePtr, DefaultValuePtr, Container, Flags)
#else
  #define MCP_PROPERTY_EXPORT_TEXT(Property, OutText, ValuePtr, DefaultValuePtr, Container, Flags) \
    (Property)->ExportTextItem(OutText, ValuePtr, DefaultValuePtr, Container, Flags, nullptr)
#endif

// UE 5.0: ImportText(Text, ValuePtr, Flags, Owner)
// UE 5.1+: ImportText_Direct(Text, ValuePtr, Owner, Flags)
// Both report a refusal to GWarn, their default error device, and return null for text the property does not take.
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 1
  #define MCP_PROPERTY_IMPORT_TEXT(Property, Text, ValuePtr, Owner, Flags) \
    (Property)->ImportText_Direct(Text, ValuePtr, Owner, Flags)
#else
  #define MCP_PROPERTY_IMPORT_TEXT(Property, Text, ValuePtr, Owner, Flags) \
    (Property)->ImportText(Text, ValuePtr, Flags, Owner)
#endif
// The same, with the refusal reported to ErrorText (never null: a null device crashes an enum or struct import).
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 1
  #define MCP_PROPERTY_IMPORT_TEXT_TO(Property, Text, ValuePtr, Owner, Flags, ErrorText) \
    (Property)->ImportText_Direct(Text, ValuePtr, Owner, Flags, ErrorText)
#else
  #define MCP_PROPERTY_IMPORT_TEXT_TO(Property, Text, ValuePtr, Owner, Flags, ErrorText) \
    (Property)->ImportText(Text, ValuePtr, Flags, Owner, ErrorText)
#endif

// =============================================================================
// FAssetCompilingManager API Compatibility (UE 5.0 vs 5.1+)
// =============================================================================
// Grepped out of Engine/Source/Runtime/Engine/Public/AssetCompilingManager.h at
// each release tag in EpicGames/UnrealEngine:
//   5.0.3 5.1.1 -> absent
//   5.2.1 5.3.2 5.4.4 5.5.4 5.6.1 -> PRESENT  (5.7 declares it at line 76)
// The boundary is 5.2, not 5.1. The old >= 1 guard made UE 5.1 call
// FinishCompilationForObjects, which does not exist there — a compile error on
// that version. 5.1 now takes the FinishAllCompilation() fallback with 5.0.
//
// UE 5.0-5.1: Only FinishAllCompilation() exists (no object-specific compilation)
// UE 5.2+: FinishCompilationForObjects(TArrayView<UObject* const>) for selective compilation

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 2
#define MCP_FINISH_COMPILATION_FOR_OBJECTS(Manager, Objects) (Manager).FinishCompilationForObjects(Objects)
#else
// UE 5.0-5.1: Fall back to global compilation finish
#define MCP_FINISH_COMPILATION_FOR_OBJECTS(Manager, Objects) (Manager).FinishAllCompilation()
#endif


// =============================================================================
// UWidgetBlueprint API Compatibility (UE 5.0 vs 5.1 vs 5.2-5.6 vs 5.7+)
// =============================================================================
// Grepped out of Engine/Source/Editor/UMGEditor/Public/WidgetBlueprint.h at each
// release tag in EpicGames/UnrealEngine:
//   5.0.3 5.1.0 5.1.1 5.2.1 5.3.2 5.4.4 5.5.4 -> absent
//   5.6.0 5.6.1 -> PRESENT   (5.7 / 5.8 confirmed in the installed engines)
// The member appears in 5.6.0 and never goes away, so the boundary is a plain
// >= 6. The previous guard claimed it existed in 5.1 and NOT in 5.6: the 5.1
// half was a COMPILE ERROR on that version (the member is not there), and the
// 5.6 half silently dropped the GUID registration on an engine that supports it.
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
    #define MCP_HAS_WIDGET_VARIABLE_GUID_MAP 1
    #define MCP_WIDGET_BP_GET_GUID_MAP(WidgetBP) (WidgetBP)->WidgetVariableNameToGuidMap
#else
    // UE 5.0-5.5: WidgetVariableNameToGuidMap does not exist.
    // The macro is never used because MCP_HAS_WIDGET_VARIABLE_GUID_MAP is 0,
    // but we define it to a no-op to avoid "macro redefined" warnings.
    #define MCP_HAS_WIDGET_VARIABLE_GUID_MAP 0
    #define MCP_WIDGET_BP_GET_GUID_MAP(WidgetBP) (void)(WidgetBP)
#endif

// =============================================================================
// IKRig Editor API Compatibility (UE 5.0 vs 5.1 vs 5.2 vs 5.3+)
// =============================================================================
// UE 5.0: No CreateNewIKRigAsset, use NewObject; separate SetSourceIKRig/SetTargetIKRig
// UE 5.1: CreateNewIKRigAsset exists; SetIKRig with enum
// UE 5.2: CreateNewIKRigAsset DOES NOT exist (use NewObject); SetIKRig with enum exists
// UE 5.3+: CreateNewIKRigAsset DOES NOT exist (factory has no static method); SetIKRig with enum exists

// CreateNewIKRigAsset availability. Grepped out of
// Engine/Plugins/Animation/IKRig/Source/IKRigEditor/Public/RigEditor/
// IKRigDefinitionFactory.h at each release tag in EpicGames/UnrealEngine:
//   5.0.3 5.1.0 5.1.1 5.2.1 5.3.2 5.4.4 5.5.4 -> absent
//   5.6.0 5.6.1 -> PRESENT   (5.7 / 5.8 confirmed in the installed engines)
//     static UE_API UIKRigDefinition* CreateNewIKRigAsset(
//         const FString& InPackagePath, const FString& InAssetName);
// This read "only UE 5.1 has it", which was wrong in BOTH directions. 5.1 does
// not have it, so that branch was a compile error on the one version it claimed
// to serve. And every engine from 5.6 on does have it, so the guard fell back to
// NewObject there — a path that creates the package and object but never calls
// FAssetRegistryModule::AssetCreated, leaving a rig made through create_ik_rig
// unregistered and missing from the Content Browser until a rescan.
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
    #define MCP_HAS_IKRIG_CREATE_NEW_ASSET 1
#else
    #define MCP_HAS_IKRIG_CREATE_NEW_ASSET 0
#endif

// SetIKRig with enum availability. Grepped out of
// Engine/Plugins/Animation/IKRig/Source/IKRigEditor/Public/RetargetEditor/
// IKRetargeterController.h at each release tag in EpicGames/UnrealEngine:
//   5.0.3          -> SetSourceIKRig + SetTargetIKRig; SetIKRig absent
//   5.1.1          -> SetSourceIKRig ONLY; SetTargetIKRig was dropped and SetIKRig had not landed
//   5.2.1 - 5.6.1  -> SetIKRig(ERetargetSourceOrTarget, ...); the pair is gone
// Before 5.2 nothing public assigns the target rig (5.0's SetTargetIKRig only remaps the chains, and
// UIKRetargeter keeps TargetIKRigAsset private), so McpSetRetargetTargetRig (McpAnimSupport.h) writes it
// through its UPROPERTY.
#if MCP_HAS_IKRETARGETER_SET_IK_RIG
    #define MCP_IKRETARGETER_SET_SOURCE_IKRIG(Controller, Rig) (Controller)->SetIKRig(ERetargetSourceOrTarget::Source, Rig)
    #define MCP_IKRETARGETER_SET_TARGET_IKRIG(Controller, Rig) (Controller)->SetIKRig(ERetargetSourceOrTarget::Target, Rig)
#else
    #define MCP_IKRETARGETER_SET_SOURCE_IKRIG(Controller, Rig) (Controller)->SetSourceIKRig(Rig)
    #define MCP_IKRETARGETER_SET_TARGET_IKRIG(Controller, Rig) McpSetRetargetTargetRig(Controller, Rig)
#endif

// CreateNewIKRigAsset macro (only when available)
#if MCP_HAS_IKRIG_CREATE_NEW_ASSET
    #define MCP_IKRIG_CREATE_NEW_ASSET(Path, Name) UIKRigDefinitionFactory::CreateNewIKRigAsset(Path, Name)
#else
    // No macro for creation – code will fall back to NewObject
#endif

// =============================================================================
// Deterministic GUID generator (for widget/anim variable GUIDs)
// =============================================================================
#ifndef MCP_NEW_DETERMINISTIC_GUID
    #define MCP_NEW_DETERMINISTIC_GUID(PathString) \
        [Path = FString(PathString)]() -> FGuid \
        { \
            uint32 Hash = FCrc::StrCrc32(*Path); \
            uint32 Hash2 = FCrc::StrCrc32(*FString::Printf(TEXT("%s_salt"), *Path)); \
            return FGuid(Hash, Hash2, Hash, Hash2); \
        }()
#endif

// =============================================================================
// FAssetData Object Path Compatibility (UE 5.0 vs 5.1+)
// =============================================================================
// UE 5.0: ObjectPath member (FName), no GetObjectPathString()
// UE 5.1+: GetObjectPathString() method

#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 1
#define MCP_ASSET_DATA_GET_OBJECT_PATH(AssetData) (AssetData).GetObjectPathString()
#else
#define MCP_ASSET_DATA_GET_OBJECT_PATH(AssetData) (AssetData).ObjectPath.ToString()
#endif

// =============================================================================
// UUserDefinedEnum::SetEnums Compatibility (UE 5.8 signature change)
// =============================================================================
// UE 5.8: UUserDefinedEnum overrides SetEnums with a 5-parameter signature
//         (Names, CppForm, UnderlyingType, Flags, AddMaxKeyIfMissing). The
//         2/4-argument UEnum overload is deprecated AND final, and the override
//         hides it, so a 2-argument call no longer compiles.
// UE 5.0-5.7: the 2-argument UEnum::SetEnums(Names, CppForm) is the way.
//
// On 5.8 the underlying type is read back with GetUnderlyingType() so the
// enum keeps its own type. Note this is deliberately NOT what the deprecated
// 2-argument overload does -- that one forwards EUnderlyingType::int64
// unconditionally. Reading the type back matches Engine's own
// FEnumEditorUtils, which is the behaviour you want when editing an existing
// user-defined enum (creating one uses uint8, so int64 would rewrite it).

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
  #define MCP_SET_ENUMS(EnumPtr, Names, CppForm)                                \
    (EnumPtr)->SetEnums((Names), (CppForm), (EnumPtr)->GetUnderlyingType(),     \
                        EEnumFlags::None, UEnum::EAddMaxKeyIfMissing::Yes)
#else
  #define MCP_SET_ENUMS(EnumPtr, Names, CppForm)                                \
    (EnumPtr)->SetEnums((Names), (CppForm))
#endif

// UImage::GetBrush, UImage::GetColorAndOpacity and UButton::GetStyle arrive in 5.2; earlier engines expose the
// UPROPERTYs directly.
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 2
#define MCP_UIMAGE_GET_BRUSH(Image) (Image)->GetBrush()
#define MCP_UIMAGE_GET_COLOR(Image) (Image)->GetColorAndOpacity()
#define MCP_UBUTTON_GET_STYLE(Button) (Button)->GetStyle()
#else
#define MCP_UIMAGE_GET_BRUSH(Image) (Image)->Brush
#define MCP_UIMAGE_GET_COLOR(Image) (Image)->ColorAndOpacity
#define MCP_UBUTTON_GET_STYLE(Button) (Button)->WidgetStyle
#endif

// UMovieScene master tracks became plain root tracks in 5.2: GetMasterTracks -> GetTracks, AddMasterTrack ->
// AddTrack(Class), and RemoveTrack removes root tracks too (on 5.0 and 5.1 it only searches bindings). Checked in
// the 5.0/5.7/5.8 headers and the 5.1.1-5.6.1 tags: 5.1 still has only the Master spellings.
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 2
#define MCP_GET_MOVIESCENE_TRACKS(MovieScene) (MovieScene)->GetTracks()
#define MCP_ADD_MOVIESCENE_TRACK(MovieScene, TrackClass) (MovieScene)->AddTrack(TrackClass)
#define MCP_REMOVE_MOVIESCENE_TRACK(MovieScene, Track) (MovieScene)->RemoveTrack(Track)
#define MCP_FIND_MOVIESCENE_TRACK(MovieScene, TrackClass) (MovieScene)->FindTrack<TrackClass>()
#else
#define MCP_GET_MOVIESCENE_TRACKS(MovieScene) (MovieScene)->GetMasterTracks()
#define MCP_ADD_MOVIESCENE_TRACK(MovieScene, TrackClass) (MovieScene)->AddMasterTrack(TrackClass)
#define MCP_REMOVE_MOVIESCENE_TRACK(MovieScene, Track) ((MovieScene)->RemoveMasterTrack(Track) || (MovieScene)->RemoveTrack(Track))
#define MCP_FIND_MOVIESCENE_TRACK(MovieScene, TrackClass) (MovieScene)->FindMasterTrack<TrackClass>()
#endif

// UDataTable::AddRow(Name, RowMemory, RowStruct) arrives in 5.5. Before it, the FTableRowBase& overload copies the
// row with the table's own RowStruct, which is the struct every caller here built the row memory for.
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 5
#define MCP_DATATABLE_ADD_ROW(Table, RowName, RowMemory) (Table)->AddRow(RowName, RowMemory, (Table)->RowStruct)
#else
#define MCP_DATATABLE_ADD_ROW(Table, RowName, RowMemory) (Table)->AddRow(RowName, *reinterpret_cast<const FTableRowBase*>(RowMemory))
#endif

// UE 5.0's non-const UNiagaraSystem::GetEmitterHandles() returns a const array; 5.1+ returns a mutable one.
#define MCP_MUTABLE_EMITTER_HANDLES(System) const_cast<TArray<FNiagaraEmitterHandle>&>((System)->GetEmitterHandles())

// A skinned mesh component's mesh: a USkinnedAsset where the engine has that type (GetSkinnedAsset), else the
// USkeletalMesh in its SkeletalMesh member.
#if __has_include("Engine/SkinnedAsset.h")
#define MCP_SKINNED_ASSET_HEADER "Engine/SkinnedAsset.h"
#define MCP_SKINNED_ASSET_OF(Component) (Component).GetSkinnedAsset()
#else
#define MCP_SKINNED_ASSET_HEADER "Engine/SkeletalMesh.h"
#define MCP_SKINNED_ASSET_OF(Component) (Component).SkeletalMesh.Get()
#endif

// Whether an animation sequence loops: its bLoop flag where sequences carry one; a sequence of an engine without the
// flag reads as one that does not loop, as an unflagged sequence does where the flag exists.
#if MCP_HAS_ANIM_SEQUENCE_LOOP
#define MCP_SEQUENCE_LOOPS(Sequence) ((Sequence).bLoop)
#else
#define MCP_SEQUENCE_LOOPS(Sequence) false
#endif

// A skeletal mesh component's mesh: GetSkeletalMeshAsset arrives in 5.1; 5.0 reads the SkeletalMesh member.
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 1
#define MCP_SKELETAL_MESH_ASSET(Component) (Component)->GetSkeletalMeshAsset()
#else
#define MCP_SKELETAL_MESH_ASSET(Component) (Component)->SkeletalMesh
#endif

// USkeleton::IsCompatible is IsCompatibleForEditor from 5.2 (deprecated there, gone by 5.8).
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 2
#define MCP_SKELETON_COMPATIBLE(Skeleton, Other) (Skeleton)->IsCompatibleForEditor(Other)
#else
#define MCP_SKELETON_COMPATIBLE(Skeleton, Other) (Skeleton)->IsCompatible(Other)
#endif

// =============================================================================
// Engine API boundaries read by handler code
// =============================================================================
// Every engine-version comparison lives in this folder. Code elsewhere reads the named macro for the API or behaviour
// it depends on, so a boundary that turns out wrong (or that a later engine moves) is corrected in one place.
// MCP_ENGINE_AT_LEAST holds on every later major version too.
#define MCP_ENGINE_AT_LEAST(Major, Minor) \
  (ENGINE_MAJOR_VERSION > (Major) || (ENGINE_MAJOR_VERSION == (Major) && ENGINE_MINOR_VERSION >= (Minor)))

// IPlatformFile::IsSymlink and ESymlinkResult arrive in 5.1.
#define MCP_HAS_PLATFORM_FILE_IS_SYMLINK MCP_ENGINE_AT_LEAST(5, 1)

// FImageUtils reads a texture source or render target into an FImage and saves one by extension from 5.1.
#define MCP_HAS_IMAGE_UTILS_FIMAGE MCP_ENGINE_AT_LEAST(5, 1)

// Before 5.3 Play In Editor takes the level viewport's screen percentage over r.ScreenPercentage while
// r.Editor.Viewport.OverridePIEScreenPercentage is on.
#define MCP_PIE_TAKES_EDITOR_SCREEN_PERCENTAGE (!MCP_ENGINE_AT_LEAST(5, 3))

// UMaterialInstance::GetStaticParameterValues from 5.1 (GetStaticParameters before). UE 5.1 alone keeps the static
// switch list in FStaticParameterSet::EditorOnly; 5.0 and 5.2+ hold it on the set itself.
#define MCP_HAS_GET_STATIC_PARAMETER_VALUES MCP_ENGINE_AT_LEAST(5, 1)
#define MCP_STATIC_SWITCHES_IN_EDITOR_ONLY_DATA (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 1)

// UMaterialExpression::GetOutputValueType returns EMaterialValueType from 5.6, which deprecates the uint32 GetOutputType.
#if MCP_ENGINE_AT_LEAST(5, 6)
#define MCP_MATERIAL_OUTPUT_VALUE_TYPE(Expression, Output) ((Expression)->GetOutputValueType(Output))
#else
#define MCP_MATERIAL_OUTPUT_VALUE_TYPE(Expression, Output) static_cast<EMaterialValueType>((Expression)->GetOutputType(Output))
#endif

// UE 5.0's BlendSpaceBase.h is deprecated and still reached through the animation headers (MSVC C4996).
#define MCP_BLEND_SPACE_BASE_HEADER_DEPRECATED (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 0)

// ControlRigBlueprintFactory.h sits in ControlRigEditor's Public folder, with CreateNewControlRigAsset and
// CreateControlRigFromSkeletalMeshOrSkeleton, from 5.5.
#define MCP_HAS_PUBLIC_CONTROLRIG_FACTORY MCP_ENGINE_AT_LEAST(5, 5)

// GeometryScripting's skinning calls: MeshBoneWeightFunctions.h arrives in 5.2, TransferBoneWeightsFromMesh in 5.3 and
// bUseOriginalVertexOrder in 5.5, so the skinning handlers start at 5.5. Callers also test the headers with
// __has_include, since the plugin may be absent.
#define MCP_HAS_GEOMETRY_SCRIPT_SKIN_BINDING_API MCP_ENGINE_AT_LEAST(5, 5)

// GeometryScripting's smooth binding rebuilds LOD 0 without its morph targets before 5.7.
#define MCP_SMOOTH_BINDING_DROPS_MORPH_TARGETS (!MCP_ENGINE_AT_LEAST(5, 7))

// A skeletal mesh LOD's source data is its mesh description from 5.4 (FSkeletalMeshImportData before).
#define MCP_SKIN_SOURCE_IS_MESH_DESCRIPTION MCP_ENGINE_AT_LEAST(5, 4)

// UGeometryScriptLibrary_MeshNormalsFunctions::RecomputeNormals takes bDeferChangeNotifications from 5.3, and
// UE::Geometry::FMeshPlaneCut::SplitEdgesOnly an OptionalTriangleSelection from 5.3. The calls stay at their sites,
// behind the GeometryScripting guard.
#define MCP_RECOMPUTE_NORMALS_TAKES_DEFER_NOTIFICATIONS MCP_ENGINE_AT_LEAST(5, 3)
#define MCP_PLANE_CUT_SPLIT_EDGES_TAKES_TRIANGLE_SELECTION MCP_ENGINE_AT_LEAST(5, 3)

// UBTTask_RunBehaviorDynamic::GetInjectionTag arrives in 5.3; the tag is a protected UPROPERTY before.
#define MCP_HAS_BT_RUN_DYNAMIC_INJECTION_TAG_GETTER MCP_ENGINE_AT_LEAST(5, 3)

// State Tree authoring (the StateTree plugin's editor data, compiler and schema) is served from 5.3.
#define MCP_HAS_STATE_TREE_ENGINE_SUPPORT MCP_ENGINE_AT_LEAST(5, 3)

// FEnhancedActionKeyMapping::GetMappingName (the player-mappable key settings' name) is read from 5.3.
#define MCP_HAS_INPUT_MAPPING_NAME MCP_ENGINE_AT_LEAST(5, 3)

// World Partition actor descriptors are read through FWorldPartitionActorDescInstance from 5.4
// (FWorldPartitionHelpers::ForEachActorDescInstance); before, audit_world_partition reads the loaded actors.
#define MCP_HAS_WP_ACTOR_DESC_INSTANCE MCP_ENGINE_AT_LEAST(5, 4)

// TraceServices timer names come from ITimingProfilerProvider::GetTimerReader in 5.8 (ReadTimers, before, is deprecated there).
#define MCP_HAS_TRACE_TIMER_READER MCP_ENGINE_AT_LEAST(5, 8)

// UGameplayEffect::GetGrantedTags (what its tag components grant) is read from 5.3; before, the inheritable owned tags.
#define MCP_HAS_GE_GRANTED_TAGS MCP_ENGINE_AT_LEAST(5, 3)

// EGameplayModOp::AddFinal (added to the final value, after the multipliers) arrives in 5.5; Additive is AddBase.
#define MCP_HAS_GE_MOD_OP_ADD_FINAL MCP_ENGINE_AT_LEAST(5, 5)

// From 5.7 applying an undo step that holds an enum's saved state crashes the editor: restoring the enum loads its
// values over the ones it holds, which UEnum::FNameData::Initialize asserts against.
#define MCP_UNDO_ENUM_RESTORE_CRASHES MCP_ENGINE_AT_LEAST(5, 7)

// FTraceAuxiliary::Pause, Resume and IsPaused arrive in 5.5.
#define MCP_HAS_TRACE_PAUSE MCP_ENGINE_AT_LEAST(5, 5)

// ULandscapeSplinesComponent::GetSegments and GetControlPoints arrive in 5.3 (protected UPROPERTYs before).
#define MCP_HAS_LANDSCAPE_SPLINE_ACCESSORS MCP_ENGINE_AT_LEAST(5, 3)

// From 5.5 ALandscape::Import takes the edit layers to create and owns the landscape GUID and its ULandscapeInfo, as
// the engine's own New Landscape flow uses it; before, the caller seeds both and creates the default layer.
#define MCP_HAS_LANDSCAPE_IMPORT_EDIT_LAYERS MCP_ENGINE_AT_LEAST(5, 5)

// UNiagaraEmitter::SetUniqueEmitterName compares the plain name (no "_<number>" suffix) from 5.4, GetName() before.
#define MCP_NIAGARA_UNIQUE_NAME_IS_PLAIN_NAME MCP_ENGINE_AT_LEAST(5, 4)

// UFoliageType::WorldPositionOffsetDisableDistance (how far a foliage type's wind, its world position offset, runs)
// arrives in 5.1.
#define MCP_HAS_FOLIAGE_WPO_DISABLE_DISTANCE MCP_ENGINE_AT_LEAST(5, 1)

// UPCGSpawnActorSettings::SetTemplateActorClass arrives in 5.5; the TemplateActorClass property is written before.
#define MCP_HAS_PCG_SET_TEMPLATE_ACTOR_CLASS MCP_ENGINE_AT_LEAST(5, 5)

// APlayerCameraManager::GetCameraCacheView (by reference) from 5.1, where GetCameraCachePOV turns deprecated; GetCameraCachePOV (by value) before.
#define MCP_HAS_CAMERA_CACHE_VIEW MCP_ENGINE_AT_LEAST(5, 1)

// 5.1+: a replay's streaming source whose name has not replicated yet is named "Source {i}"; 5.0 leaves it None, which
// MassLOD asserts on during playback.
#define MCP_HAS_NAMED_REPLAY_STREAMING_SOURCES MCP_ENGINE_AT_LEAST(5, 1)

// ECustomVersionSerializationFormat is a struct around `enum Type` in UE 5.0 and an enum class later. A custom version
// container's format read from a file as an integer is cast to whichever this engine has (by the type itself, so no
// version boundary has to be known).
namespace McpCompat
{
template <class TFormat>
auto CustomVersionFormat(int32 Value)
{
    if constexpr (std::is_enum_v<TFormat>)
    {
        return static_cast<TFormat>(Value);
    }
    else
    {
        return static_cast<typename TFormat::Type>(Value);
    }
}
}
#define MCP_CUSTOM_VERSION_FORMAT(Value) McpCompat::CustomVersionFormat<ECustomVersionSerializationFormat>(Value)

// =============================================================================
// APIs UE 5.0 lacks (each feature probed in FeatureDetection.json)
// =============================================================================
// The UE_-prefixed math constants (UE_PI, UE_SMALL_NUMBER, ...) replace PI, SMALL_NUMBER and the rest from 5.1; where
// the engine defines only the old names they are given here.
#include "Math/UnrealMathUtility.h"
#ifndef UE_PI
#define UE_PI PI
#define UE_TWO_PI (2.0f * PI)
#define UE_HALF_PI HALF_PI
#define UE_DOUBLE_PI DOUBLE_PI
#define UE_DOUBLE_TWO_PI (2.0 * DOUBLE_PI)
#define UE_DOUBLE_HALF_PI DOUBLE_HALF_PI
#define UE_SMALL_NUMBER SMALL_NUMBER
#define UE_KINDA_SMALL_NUMBER KINDA_SMALL_NUMBER
#define UE_BIG_NUMBER BIG_NUMBER
#define UE_DOUBLE_SMALL_NUMBER DOUBLE_SMALL_NUMBER
#define UE_DOUBLE_KINDA_SMALL_NUMBER DOUBLE_KINDA_SMALL_NUMBER
#define UE_DOUBLE_BIG_NUMBER DOUBLE_BIG_NUMBER
#endif

// Text read into a property of Container: ImportText_InContainer, else ImportText into the property's value in it.
#if MCP_HAS_PROPERTY_IMPORT_TEXT_IN_CONTAINER
#define MCP_PROPERTY_IMPORT_TEXT_IN_CONTAINER(Property, Text, Container, Owner, Flags) \
    (Property)->ImportText_InContainer(Text, Container, Owner, Flags)
#else
#define MCP_PROPERTY_IMPORT_TEXT_IN_CONTAINER(Property, Text, Container, Owner, Flags) \
    (Property)->ImportText(Text, (Property)->ContainerPtrToValuePtr<void>(Container), Flags, Owner)
#endif

// Whether the asset manager exists yet.
#if MCP_HAS_ASSET_MANAGER_IS_INITIALIZED
#define MCP_ASSET_MANAGER_READY() UAssetManager::IsInitialized()
#else
#define MCP_ASSET_MANAGER_READY() UAssetManager::IsValid()
#endif

// A class found by its short name in any package (null when none or several are).
#if MCP_HAS_CLASS_TRY_FIND_TYPE_SLOW
#define MCP_FIND_CLASS_BY_SHORT_NAME(Name) UClass::TryFindTypeSlow<UClass>(Name, EFindFirstObjectOptions::ExactClass)
#else
#define MCP_FIND_CLASS_BY_SHORT_NAME(Name) FindObject<UClass>(ANY_PACKAGE, *(Name), true)
#endif

// An asset's class as its short name (Blueprint) and as the loaded class (null when not loaded).
#if MCP_HAS_ASSET_CLASS_PATHS
#define MCP_ASSET_DATA_CLASS_NAME(AssetData) (AssetData).AssetClassPath.GetAssetName().ToString()
#define MCP_ASSET_DATA_FIND_CLASS(AssetData) FindObject<UClass>((AssetData).AssetClassPath)
#else
#define MCP_ASSET_DATA_CLASS_NAME(AssetData) (AssetData).AssetClass.ToString()
#define MCP_ASSET_DATA_FIND_CLASS(AssetData) FindObject<UClass>(ANY_PACKAGE, *(AssetData).AssetClass.ToString())
#endif

// The pipeline file cache's static interface.
#if MCP_HAS_PIPELINE_FILE_CACHE_MANAGER
#define MCP_PIPELINE_FILE_CACHE FPipelineFileCacheManager
#else
#define MCP_PIPELINE_FILE_CACHE FPipelineFileCache
#endif

// The parameters BatchReplaceInstancesOfClass takes (both default constructed mean the same replacement).
#if MCP_HAS_REINSTANCE_BATCH_TAKES_PARAMS
#define MCP_REINSTANCE_BATCH_PARAMS FReplaceInstancesOfClassParameters
#else
#define MCP_REINSTANCE_BATCH_PARAMS FBatchReplaceInstancesOfClassParameters
#endif

// UMG's colour and style accessors, and the UPROPERTYs they wrap where the engine has no accessor.
#if MCP_HAS_UMG_BORDER_BRUSH_COLOR_GETTER
#define MCP_UBORDER_GET_BRUSH_COLOR(Border) (Border)->GetBrushColor()
#else
#define MCP_UBORDER_GET_BRUSH_COLOR(Border) (Border)->BrushColor
#endif
#if MCP_HAS_UMG_TEXT_COLOR_GETTER
#define MCP_UTEXTBLOCK_GET_COLOR(Text) (Text)->GetColorAndOpacity()
#else
#define MCP_UTEXTBLOCK_GET_COLOR(Text) (Text)->ColorAndOpacity
#endif
#if MCP_HAS_UMG_BUTTON_BACKGROUND_GETTER
#define MCP_UBUTTON_GET_BACKGROUND_COLOR(Button) (Button)->GetBackgroundColor()
#else
#define MCP_UBUTTON_GET_BACKGROUND_COLOR(Button) (Button)->BackgroundColor
#endif
#if MCP_HAS_UMG_PROGRESS_BAR_STYLE_ACCESSORS
#define MCP_UPROGRESSBAR_GET_STYLE(Bar) (Bar)->GetWidgetStyle()
#define MCP_UPROGRESSBAR_SET_STYLE(Bar, Style) (Bar)->SetWidgetStyle(Style)
#define MCP_UPROGRESSBAR_GET_FILL_COLOR(Bar) (Bar)->GetFillColorAndOpacity()
#else
#define MCP_UPROGRESSBAR_GET_STYLE(Bar) (Bar)->WidgetStyle
// As SetWidgetStyle does: the live Slate bar, when there is one, is brought up to date (a designer-only bar has none).
#define MCP_UPROGRESSBAR_SET_STYLE(Bar, Style) ((Bar)->WidgetStyle = (Style), (Bar)->GetCachedWidget().IsValid() ? (Bar)->SynchronizeProperties() : void())
#define MCP_UPROGRESSBAR_GET_FILL_COLOR(Bar) (Bar)->FillColorAndOpacity
#endif
#if MCP_HAS_UMG_SLIDER_STYLE_ACCESSORS
#define MCP_USLIDER_GET_STYLE(Slider) (Slider)->GetWidgetStyle()
#define MCP_USLIDER_SET_STYLE(Slider, Style) (Slider)->SetWidgetStyle(Style)
#else
#define MCP_USLIDER_GET_STYLE(Slider) (Slider)->WidgetStyle
#define MCP_USLIDER_SET_STYLE(Slider, Style) ((Slider)->WidgetStyle = (Style), (Slider)->GetCachedWidget().IsValid() ? (Slider)->SynchronizeProperties() : void())
#endif
#if MCP_HAS_UMG_CHECKBOX_STYLE_ACCESSORS
#define MCP_UCHECKBOX_GET_STYLE(Check) (Check)->GetWidgetStyle()
#define MCP_UCHECKBOX_SET_STYLE(Check, Style) (Check)->SetWidgetStyle(Style)
#else
#define MCP_UCHECKBOX_GET_STYLE(Check) (Check)->WidgetStyle
#define MCP_UCHECKBOX_SET_STYLE(Check, Style) ((Check)->WidgetStyle = (Style), (Check)->GetCachedWidget().IsValid() ? (Check)->SynchronizeProperties() : void())
#endif

// A skinned mesh following another's pose.
#if MCP_HAS_SKINNED_LEADER_POSE
#define MCP_SET_LEADER_POSE_COMPONENT(Follower, Leader) (Follower)->SetLeaderPoseComponent(Leader)
#else
#define MCP_SET_LEADER_POSE_COMPONENT(Follower, Leader) (Follower)->SetMasterPoseComponent(Leader)
#endif

// A pointer to an optional's value, null when unset.
#if MCP_HAS_OPTIONAL_GET_PTR_OR_NULL
#define MCP_OPTIONAL_PTR(Optional) (Optional).GetPtrOrNull()
#else
#define MCP_OPTIONAL_PTR(Optional) ((Optional).IsSet() ? &(Optional).GetValue() : nullptr)
#endif

// A Niagara emitter instance's particles.
#if MCP_HAS_NIAGARA_EMITTER_INSTANCE_PARTICLE_DATA
#define MCP_NIAGARA_EMITTER_PARTICLE_DATA(Emitter) (Emitter).GetParticleData()
#else
#define MCP_NIAGARA_EMITTER_PARTICLE_DATA(Emitter) (Emitter).GetData()
#endif

// FIntVector4 as a map key, where the engine gives it no hash.
#if !MCP_HAS_INT_VECTOR4_TYPE_HASH
#include "Math/IntVector.h"
inline uint32 GetTypeHash(const FIntVector4& V)
{
	return HashCombineFast(HashCombineFast(::GetTypeHash(V.X), ::GetTypeHash(V.Y)), HashCombineFast(::GetTypeHash(V.Z), ::GetTypeHash(V.W)));
}
#endif

// An integer point of int64 (FInt64Point), where the engine has none.
#if MCP_HAS_INT64_POINT
#include "Math/IntPoint.h"
using FMcpInt64Point = FInt64Point;
#else
struct FMcpInt64Point
{
	int64 X = 0;
	int64 Y = 0;
	FMcpInt64Point() = default;
	FMcpInt64Point(int64 InX, int64 InY) : X(InX), Y(InY) {}
	bool operator==(const FMcpInt64Point& Other) const { return X == Other.X && Y == Other.Y; }
	bool operator!=(const FMcpInt64Point& Other) const { return !(*this == Other); }
	friend uint32 GetTypeHash(const FMcpInt64Point& P) { return HashCombineFast(::GetTypeHash(P.X), ::GetTypeHash(P.Y)); }
};
#endif

// A DMX fixture type's new mode, named Name (made unique among its modes): AddMode takes the name, else the mode is
// added and then renamed.
#if MCP_HAS_DMX_ADD_MODE_NAMED
#define MCP_DMX_ADD_MODE(Type, Name) (Type)->AddMode(Name)
#else
#define MCP_DMX_ADD_MODE(Type, Name) [&]() { const int32 Added = (Type)->AddMode(); FString Unique; (Type)->SetModeName(Added, (Name), Unique); return Added; }()
#endif

// A platform's own config hierarchy, or null for a platform this engine has no data-driven info for. 5.0 loads the
// known platforms' configs up front and asserts on any other name; later engines load one on demand.
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
inline FConfigCacheIni* McpConfigForPlatform(FName Platform)
{
	return FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos().Contains(Platform) ? FConfigCacheIni::ForPlatform(Platform) : nullptr;
}

// Whether a landscape edits through layers: every one does once 5.7 deprecates non-edit-layer landscapes.
#if MCP_HAS_LANDSCAPE_EDIT_LAYERS_ONLY
#define MCP_LANDSCAPE_HAS_LAYERS_CONTENT(Landscape) true
#else
#define MCP_LANDSCAPE_HAS_LAYERS_CONTENT(Landscape) (Landscape)->HasLayersContent()
#endif

// The layer that set a console variable last. The enum's values shift between versions (5.3 added Hotfix, 5.8 plugin,
// preview and temp layers); the engine names them itself where it has GetConsoleVariableSetByName, and before that each
// version's own enumerators are compared.
#include "HAL/IConsoleManager.h"
inline const TCHAR* McpConsoleVariableSetByName(EConsoleVariableFlags Flags)
{
#if MCP_HAS_CONSOLE_VARIABLE_SET_BY_NAME
	return GetConsoleVariableSetByName(Flags);
#else
	switch (static_cast<uint32>(Flags) & static_cast<uint32>(ECVF_SetByMask))
	{
	case ECVF_SetByConstructor: return TEXT("Constructor");
	case ECVF_SetByScalability: return TEXT("Scalability");
	case ECVF_SetByGameSetting: return TEXT("GameSetting");
	case ECVF_SetByProjectSetting: return TEXT("ProjectSetting");
	case ECVF_SetBySystemSettingsIni: return TEXT("SystemSettingsIni");
	case ECVF_SetByDeviceProfile: return TEXT("DeviceProfile");
	case ECVF_SetByGameOverride: return TEXT("GameOverride");
	case ECVF_SetByConsoleVariablesIni: return TEXT("ConsoleVariablesIni");
	case ECVF_SetByCommandline: return TEXT("Commandline");
	case ECVF_SetByCode: return TEXT("Code");
	case ECVF_SetByConsole: return TEXT("Console");
	default: return TEXT("<UNKNOWN>");
	}
#endif
}

// Whether a compiled material's shaders offset positions: FMaterial::MaterialUsesWorldPositionOffset_GameThread where
// the engine has it, UsesWorldPositionOffset_GameThread (its 5.0 name) before.
#if MCP_HAS_MATERIAL_USES_WPO_GAME_THREAD
#define MCP_MATERIAL_USES_WPO_GAME_THREAD(Resource) (Resource)->MaterialUsesWorldPositionOffset_GameThread()
#else
#define MCP_MATERIAL_USES_WPO_GAME_THREAD(Resource) (Resource)->UsesWorldPositionOffset_GameThread()
#endif
