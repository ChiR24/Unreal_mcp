// Copyright (c) 2025 EngineWire Contributors
// The theme kept as a Blueprint of variables, made beside the UI when missing: a Linear Color per role (Theme<Role>),
// ThemeTypeScale (points, Caption to Display), ThemeSpacing, and the contrast targets it was solved for. A widget
// graph reads them with Get Class Defaults; audit_ui_theme and a later compile read them back. A theme written before
// the Secondary family is read with that family solved from its own Surface and Text.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpUiTheme {
namespace {
const FString Kind = TEXT("Theme");
FString VarOf(ERole Role) { return FString(TEXT("Theme")) + RoleName(Role); }
const TCHAR *const TypeVar = TEXT("ThemeTypeScale"), *const SpaceVar = TEXT("ThemeSpacing"), *const DarkVar = TEXT("ThemeDark"), *const BodyVar = TEXT("ThemeBodyAchieved");
const TPair<const TCHAR *, double FSpec::*> Targets[] = {{TEXT("ThemeMinContrast"), &FSpec::MinContrast}, {TEXT("ThemeUiContrast"), &FSpec::UiContrast},
                                                         {TEXT("ThemeBodyContrast"), &FSpec::BodyContrast}, {TEXT("ThemeLargeContrast"), &FSpec::LargeContrast}};
} // namespace

UBlueprint *WriteAsset(UEngineWireSubsystem &Bridge, const FString &RequestId, const FString &Path, const FSpec &Spec, const FTheme &Theme, FString &OutWhy) {
  const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
  const FString ObjectPath = PackageName + TEXT(".") + FPackageName::GetShortName(PackageName);
  UObject *Any = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
  UBlueprint *Asset = Cast<UBlueprint>(Any);
  if (Any && !Asset) {
    OutWhy = FString::Printf(TEXT("%s is not a Blueprint: give themePath another name"), *PackageName);
    return nullptr;
  }
  if (!Asset) {
    FString Code;
    UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
    Asset = Package ? FKismetEditorUtilities::CreateBlueprint(UObject::StaticClass(), Package, FName(*FPackageName::GetShortName(PackageName)), BPTYPE_Normal,
                                                              UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass())
                    : nullptr;
    if (!Asset) {
      OutWhy = OutWhy.IsEmpty() ? FString::Printf(TEXT("Could not create %s"), *PackageName) : OutWhy;
      return nullptr;
    }
    FAssetRegistryModule::AssetCreated(Asset);
  }
  using namespace McpRecipeSteps;
  TArray<TSharedPtr<FJsonValue>> Vars;
  for (int32 R = 0; R < RoleCount; ++R) {
    Vars.Add(Variable(VarOf(static_cast<ERole>(R)), TEXT("LinearColor"), FLinearColor::FromSRGBColor(Theme.Colors[R]).ToString(), true, Kind));
  }
  Vars.Add(Ints(TypeVar, Theme.TypeScale, Kind));
  Vars.Add(Reals(SpaceVar, Theme.SpacingScale, Kind));
  for (const TPair<const TCHAR *, double FSpec::*> &Each : Targets) {
    Vars.Add(Variable(Each.Key, TEXT("Double"), Num(Spec.*Each.Value), true, Kind));
  }
  Vars.Add(Variable(DarkVar, TEXT("Bool"), Spec.bDark ? TEXT("true") : TEXT("false"), true, Kind));
  Vars.Add(Variable(BodyVar, TEXT("Bool"), Theme.bBodyAchieved ? TEXT("true") : TEXT("false"), true, Kind));
  const TSharedPtr<FJsonObject> Recipe = MakeShared<FJsonObject>();
  Recipe->SetStringField(TEXT("description"), TEXT("UI theme: colour roles, type scale and spacing scale, solved for contrast."));
  Recipe->SetStringField(TEXT("tag"), TEXT("UITheme"));
  Recipe->SetArrayField(TEXT("variables"), Vars);
  const McpBlueprintBehaviour::FAuthorResult R = McpBlueprintBehaviour::Author(Bridge, RequestId, nullptr, Asset->GetPathName(), Recipe);
  OutWhy = R.bApplied ? FString() : R.Message;
  return R.bApplied ? Asset : nullptr;
}

bool ReadAsset(const UBlueprint &Asset, FSpec &OutSpec, FTheme &OutTheme, bool *OutDerived) {
  const UClass *Class = Asset.GeneratedClass;
  const UObject *Defaults = Class ? Class->GetDefaultObject() : nullptr;
  if (!Defaults) {
    return false;
  }
  bool bAll = true, bDerive = false;
  for (int32 R = 0; R < RoleCount; ++R) {
    const ERole Role = static_cast<ERole>(R);
    const FStructProperty *P = CastField<FStructProperty>(Class->FindPropertyByName(*VarOf(Role)));
    const bool bHas = P && P->Struct == TBaseStructure<FLinearColor>::Get();
    const bool bSecondary = Role == ERole::Secondary || Role == ERole::SecondaryHover || Role == ERole::SecondaryPressed;
    bDerive = bDerive || (!bHas && bSecondary);
    bAll = bAll && (bHas || bSecondary);
    OutTheme.Colors[R] = bHas ? P->ContainerPtrToValuePtr<FLinearColor>(Defaults)->ToFColor(true) : FColor::Black;
  }
  const McpRecipeSteps::FVars V(*Class, Defaults);
  bAll = V.Ints(TypeVar, OutTheme.TypeScale) && V.ArrayOf<FDoubleProperty>(SpaceVar, OutTheme.SpacingScale) && bAll;
  for (const TPair<const TCHAR *, double FSpec::*> &Each : Targets) {
    bAll = V.Scalar(Each.Key, OutSpec.*Each.Value) && bAll;
  }
  bAll = V.Scalar(DarkVar, OutSpec.bDark) && V.Scalar(BodyVar, OutTheme.bBodyAchieved) && bAll;
  FString Why;
  bAll = bAll && (!bDerive || SolveSecondary(OutSpec, OutTheme, Why));
  if (OutDerived) {
    *OutDerived = bAll && bDerive;
  }
  return bAll;
}
} // namespace McpUiTheme
