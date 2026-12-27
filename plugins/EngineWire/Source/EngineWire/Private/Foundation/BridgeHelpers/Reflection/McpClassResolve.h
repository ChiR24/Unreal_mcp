#pragma once

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/PackageName.h"
#include "Runtime/Launch/Resources/Version.h"
#include "UObject/UObjectIterator.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "EditorAssetLibrary.h"

// A class a Blueprint compile left behind (a newer version exists, or named REINST_, SKEL_ or TRASHCLASS_): it carries
// the real class's names, but the game never loads it.
inline bool McpIsCompileDebrisClass(const UClass *Class) {
  const FString Name = Class->GetName();
  return Class->HasAnyClassFlags(CLASS_NewerVersionExists) || Name.StartsWith(TEXT("REINST_")) ||
         Name.StartsWith(TEXT("SKEL_")) || Name.StartsWith(TEXT("TRASHCLASS_"));
}

// A type a lookup found, or null when the active caller may not use it: to a path-restricted caller another team's
// Blueprint class, struct or enum is absent, whatever name or path reached it (ActiveRequestPermitsReferenceTo).
template <typename T> static inline T *McpHeldType(T *Type) {
  return McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Type) ? Type : nullptr;
}

// Whether a path a lookup is about to load lies where the active caller may reach; nothing else is loaded.
static inline bool McpHeldPath(const FString &Path) {
  return McpCapabilityPrincipal::ActiveRequestPermitsReference(FPackageName::ObjectPathToPackageName(Path));
}

// A native class by name or path: the object of that exact name, a path that loads, the short name under the common
// /Script packages, then any loaded class so named. A Blueprint class is not its concern (a name ending in _C is not
// probed, and a Blueprint asset path names the asset, not its class): ResolveClassByName below resolves those.
static inline UClass *ResolveUClass(const FString &Input) {
  if (Input.IsEmpty())
    return nullptr;

  UClass *Found = McpHeldType(FindObject<UClass>(nullptr, *Input));
  if (Found)
    return Found;

  // Only a path can be loaded: LoadObject on a short name ("AudioComponent")
  // always failed and logged "Failed to find object 'Class AudioComponent'"
  // before the /Script probe below found the class anyway. Quietly: a
  // Blueprint's asset path ("/Game/X/BP_Door") names the Blueprint, not its
  // class, so the load fails there too, and every caller then resolves it as an
  // asset path; the logged failure still reached the reply as a warning.
  if (Input.Contains(TEXT("/")) && McpHeldPath(Input)) {
    Found = LoadObject<UClass>(nullptr, *Input, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (Found)
      return Found;
  }

  if (Input.EndsWith(TEXT("_C"))) {
    return nullptr;
  }

  const TArray<FString> ScriptPackages = {
      TEXT("/Script/Engine"),       TEXT("/Script/CoreUObject"),
      TEXT("/Script/UMG"),          TEXT("/Script/AIModule"),
      TEXT("/Script/NavigationSystem"), TEXT("/Script/Niagara")};

  // Native classes are registered as soon as their module loads, so FindObject
  // is enough; a LoadObject per package only logged one failure per miss.
  for (const FString &Pkg : ScriptPackages) {
    const FString TryPath = FString::Printf(TEXT("%s.%s"), *Pkg, *Input);
    Found = FindObject<UClass>(nullptr, *TryPath);
    if (Found)
      return Found;
  }

  for (TObjectIterator<UClass> It; It; ++It) {
    if (It->GetName() == Input && McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(*It)) {
      return *It;
    }
  }

  return nullptr;
}

// UClass::TryFindTypeSlow without its log. Given a short name ("BP_Door_C"),
// TryFindTypeSlow logs "Short type name ... provided for TryFindType" with a
// callstack even when it finds the class, and a reply carries every engine
// warning raised during its call, so a lookup that worked read as a failure.
static inline UClass *McpFindTypeQuiet(const FString &NameOrPath) {
  if (NameOrPath.IsEmpty() || NameOrPath == TEXT("None"))
    return nullptr;
#if MCP_HAS_FIND_FIRST_OBJECT
  if (FPackageName::IsShortPackageName(NameOrPath)) {
    UClass *First = FindFirstObject<UClass>(*NameOrPath, EFindFirstObjectOptions::NativeFirst);
    if (McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(First))
      return First;
    // Another team's class of that name came first: one the caller may use, if any.
    for (TObjectIterator<UClass> It; It; ++It) {
      if (It->GetName() == NameOrPath && !McpIsCompileDebrisClass(*It) && McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(*It))
        return *It;
    }
    return nullptr;
  }
#endif
  return McpHeldType(FindObject<UClass>(nullptr, *NameOrPath));
}

// The /Game assets named like the last segment of a class path that did not resolve, so a
// wrong folder ("/Game/X/Gameplay/BP_Enemy" for /Game/X/Enemies/BP_Enemy) names the right one.
static inline FString McpSameNamedAssetPaths(const FString &ClassNameOrPath) {
  FString Name = ClassNameOrPath;
  int32 Slash = INDEX_NONE;
  if (Name.FindLastChar(TEXT('/'), Slash))
    Name = Name.RightChop(Slash + 1);
  FString Left, Right;
  if (Name.Split(TEXT("."), &Left, &Right))
    Name = Left;
  Name.RemoveFromEnd(TEXT("_C"));
  TArray<FAssetData> Assets;
  FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().GetAssetsByPath(FName(TEXT("/Game")), Assets, true);
  TArray<FString> Paths;
  for (const FAssetData &Asset : Assets) {
    if (Paths.Num() < 4 && Asset.AssetName.ToString().Equals(Name, ESearchCase::IgnoreCase) &&
        McpCapabilityPrincipal::ActiveRequestPermitsReference(Asset.PackageName.ToString()))
      Paths.Add(Asset.PackageName.ToString());
  }
  return FString::Join(Paths, TEXT(", "));
}

static inline UClass *ResolveClassByName(const FString &ClassNameOrPath) {
  if (ClassNameOrPath.IsEmpty())
    return nullptr;

  // A '..._C' path names a Blueprint's GENERATED CLASS, not an asset. Handing
  // it to UEditorAssetLibrary logged "The AssetData '..._C' could not be found
  // in the Asset Registry" and returned null - a scary error for a path that
  // resolved fine one line later. Ask for the class directly, and load the
  // owning Blueprint (the path without the suffix) when it is not in memory.
  // One whose own name ends so (BP_Crate_C beside _A and _B) is itself first:
  // it was never found.
  if (ClassNameOrPath.EndsWith(TEXT("_C")) && ClassNameOrPath.Contains(TEXT("/"))) {
    if (!McpHeldPath(ClassNameOrPath))
      return nullptr;
    if (UClass *Generated = FindObject<UClass>(nullptr, *ClassNameOrPath))
      return Generated;
    UObject *const Named = McpLoadAsset(ClassNameOrPath);
    UObject *const Asset = Named ? Named : McpLoadAsset(ClassNameOrPath.LeftChop(2));
    if (UBlueprint *BP = Cast<UBlueprint>(Asset))
      return BP->GeneratedClass;
    return LoadObject<UClass>(nullptr, *ClassNameOrPath);
  }

  if ((ClassNameOrPath.StartsWith(TEXT("/")) ||
       ClassNameOrPath.Contains(TEXT("/"))) &&
      !ClassNameOrPath.StartsWith(TEXT("/Script/"))) {
    UObject *Loaded = McpLoadAsset(ClassNameOrPath);
    if (Loaded) {
      if (UBlueprint *BP = Cast<UBlueprint>(Loaded))
        return BP->GeneratedClass;
      if (UClass *C = Cast<UClass>(Loaded))
        return C;
    }
  }

  if (UClass *Direct = McpHeldType(FindObject<UClass>(nullptr, *ClassNameOrPath)))
    return Direct;

  if (!ClassNameOrPath.Contains(TEXT("/")) &&
      !ClassNameOrPath.Contains(TEXT("."))) {
    const FString EnginePath =
        FString::Printf(TEXT("/Script/Engine.%s"), *ClassNameOrPath);
    // FindObject only: native /Script/Engine classes are always registered, so
    // a LoadObject here could never find more -- it only logged "Failed to find
    // object 'Class /Script/Engine.X'" for every class of another module
    // (InputModifierNegate, ...) before the scan below resolved it anyway.
    if (UClass *EngineClass = FindObject<UClass>(nullptr, *EnginePath))
      return EngineClass;

    const FString UMGPath =
        FString::Printf(TEXT("/Script/UMG.%s"), *ClassNameOrPath);
    if (UClass *UMGClass = FindObject<UClass>(nullptr, *UMGPath))
      return UMGClass;
  }

  if (ClassNameOrPath.Equals(TEXT("NiagaraComponent"),
                             ESearchCase::IgnoreCase)) {
    if (UClass *NiagaraComp = FindObject<UClass>(
            nullptr, TEXT("/Script/Niagara.NiagaraComponent"))) {
      return NiagaraComp;
    }
  }

  UClass *BestMatch = nullptr;
  for (TObjectIterator<UClass> It; It; ++It) {
    UClass *C = *It;
    if (!C)
      continue;

    const bool bNamed = C->GetName().Equals(ClassNameOrPath, ESearchCase::IgnoreCase);
    if ((!bNamed && !C->GetPathName().EndsWith(FString::Printf(TEXT(".%s"), *ClassNameOrPath), ESearchCase::IgnoreCase)) ||
        !McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(C))
      continue;
    if (bNamed && C->GetPathName().StartsWith(TEXT("/Script/")))
      return C;
    if (!BestMatch)
      BestMatch = C;
  }

  if (BestMatch || ClassNameOrPath.Contains(TEXT("/")) || ClassNameOrPath.Contains(TEXT(".")))
    return BestMatch;

  // A short Blueprint name ("BP_Door" or "BP_Door_C") whose class is not in
  // memory yet used to answer CLASS_NOT_FOUND. Find the asset by name in the
  // registry and load its generated class; unlike UEditorAssetLibrary this also
  // works during PIE. It scans /Game, so it runs only after every cheaper miss.
  const FString AssetName = ClassNameOrPath.EndsWith(TEXT("_C")) ? ClassNameOrPath.LeftChop(2) : ClassNameOrPath;
  TArray<FAssetData> Assets;
  FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().GetAssetsByPath(FName(TEXT("/Game")), Assets, true);
  for (const FAssetData &Asset : Assets) {
    if (!Asset.AssetName.ToString().Equals(AssetName, ESearchCase::IgnoreCase) ||
        !McpCapabilityPrincipal::ActiveRequestPermitsReference(Asset.PackageName.ToString()))
      continue;
    const FString GeneratedPath = FString::Printf(TEXT("%s.%s_C"), *Asset.PackageName.ToString(), *Asset.AssetName.ToString());
    if (UClass *Generated = LoadObject<UClass>(nullptr, *GeneratedPath, nullptr, LOAD_NoWarn | LOAD_Quiet))
      return Generated;
  }
  return nullptr;
}

// A struct from any spelling a request uses: a /Script path (/Script/CoreUObject.Vector), a user struct's object path
// (/Game/Data/S_Row.S_Row) or package path (/Game/Data/S_Row), or the short name of a loaded struct with or without the
// F a C++ name carries (Vector, FVector, S_Row), a native one first. Null when none resolves; a miss logs nothing.
static inline UScriptStruct *McpResolveStructByName(const FString &Identifier) {
  const FString Name = Identifier.TrimStartAndEnd();
  if (Name.IsEmpty())
    return nullptr;
  if (!FPackageName::IsShortPackageName(Name)) {
    if (!McpHeldPath(Name))
      return nullptr;
    if (UScriptStruct *Struct = LoadObject<UScriptStruct>(nullptr, *Name, nullptr, LOAD_NoWarn | LOAD_Quiet))
      return Struct;
    return Name.Contains(TEXT(".")) ? nullptr
                                    : LoadObject<UScriptStruct>(nullptr, *(Name + TEXT(".") + FPackageName::GetShortName(Name)),
                                                                nullptr, LOAD_NoWarn | LOAD_Quiet);
  }
  const FString Unprefixed = Name.StartsWith(TEXT("F"), ESearchCase::CaseSensitive) ? Name.Mid(1) : Name;
  UScriptStruct *Found = nullptr;
  for (TObjectIterator<UScriptStruct> It; It; ++It) {
    if ((It->GetName().Equals(Name, ESearchCase::IgnoreCase) || It->GetName().Equals(Unprefixed, ESearchCase::IgnoreCase)) &&
        McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(*It)) {
      if (It->GetPathName().StartsWith(TEXT("/Script/")))
        return *It;
      Found = Found ? Found : *It;
    }
  }
  return Found;
}

// An enum from any spelling a request uses: a /Script path (/Script/Engine.EMovementMode), a Blueprint enum's object path
// (/Game/Enums/E_Weapon.E_Weapon) or package path (/Game/Enums/E_Weapon), or the short name of a loaded enum with or
// without the E a C++ name carries (EMovementMode, MovementMode, E_Weapon), a native one first. Null when none resolves;
// a miss logs nothing.
static inline UEnum *McpResolveEnumByName(const FString &Identifier) {
  const FString Name = Identifier.TrimStartAndEnd();
  if (Name.IsEmpty())
    return nullptr;
  if (!FPackageName::IsShortPackageName(Name)) {
    if (!McpHeldPath(Name))
      return nullptr;
    if (UEnum *Enum = LoadObject<UEnum>(nullptr, *Name, nullptr, LOAD_NoWarn | LOAD_Quiet))
      return Enum;
    return Name.Contains(TEXT(".")) ? nullptr
                                    : LoadObject<UEnum>(nullptr, *(Name + TEXT(".") + FPackageName::GetShortName(Name)),
                                                        nullptr, LOAD_NoWarn | LOAD_Quiet);
  }
  const FString Prefixed = TEXT("E") + Name;
  UEnum *Found = nullptr;
  for (TObjectIterator<UEnum> It; It; ++It) {
    if ((It->GetName().Equals(Name, ESearchCase::IgnoreCase) || It->GetName().Equals(Prefixed, ESearchCase::IgnoreCase)) &&
        McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(*It)) {
      if (It->GetPathName().StartsWith(TEXT("/Script/")))
        return *It;
      Found = Found ? Found : *It;
    }
  }
  return Found;
}

// Why ClassName names no class, as a find says it: the forms a class takes, and where an asset of that name lives
// (a wrong folder was the usual miss). A find that answered 0 for a class that does not exist read like a level
// with none of them.
static inline FString McpClassNotFoundMessage(const FString &ClassName) {
  const FString SameNamed = McpSameNamedAssetPaths(ClassName);
  const FString Where = SameNamed.IsEmpty() ? FString() : FString::Printf(TEXT(" Assets with that name: %s."), *SameNamed);
  return FString::Printf(TEXT("Class '%s' did not resolve to a UClass, so no actors could be matched. A Blueprint "
                              "takes its asset name (BP_Thing) or generated-class path (/Game/Path/BP_Thing.BP_Thing_C); "
                              "native classes take a short name (StaticMeshActor) or /Script/Engine.Actor.%s"),
                         *ClassName, *Where);
}
