#include "Domains/Blueprint/Variables/McpBPVariableObjectDefault.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonValue.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVariableArrayDefaultTest, "EngineWire.Blueprint.VariableArrayDefault",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace {
TSharedPtr<FJsonValue> Numbers(const TArray<double> &Values) {
  TArray<TSharedPtr<FJsonValue>> Items;
  for (const double Value : Values) {
    Items.Add(MakeShared<FJsonValueNumber>(Value));
  }
  return MakeShared<FJsonValueArray>(Items);
}

// The compiled class default's Weights, read from the class the last compile made.
TArray<double> CompiledWeights(UBlueprint *Blueprint) {
  UObject *CDO = Blueprint->GeneratedClass->GetDefaultObject();
  const FArrayProperty *Array = FindFProperty<FArrayProperty>(CDO->GetClass(), TEXT("Weights"));
  TArray<double> Out;
  if (Array) {
    FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(CDO));
    for (int32 Item = 0; Item < Helper.Num(); ++Item) {
      Out.Add(*reinterpret_cast<const double *>(Helper.GetRawPtr(Item)));
    }
  }
  return Out;
}
} // namespace

// McpApplyVariableDefault compiles after an array default, and that compile rebuilds the class: the property the old
// default was kept through is gone by then. The kept copy used to be freed through it after the compile, and the editor
// crashed on the first array, map, set or struct default add_variable wrote (a guard's patrol points, a behaviour's
// surface table).
// Written twice, so the second write runs on the class the first one's compile made.
bool FMcpVariableArrayDefaultTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  UPackage *Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpArrayDefault_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
  UBlueprint *Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_ArrayDefault"), BPTYPE_Normal,
                                                                  UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
  if (!TestNotNull(TEXT("an Actor Blueprint"), Blueprint)) {
    Package->MarkAsGarbage();
    return false;
  }
  FEdGraphPinType Real;
  Real.PinCategory = UEdGraphSchema_K2::PC_Real;
  Real.PinSubCategory = UEdGraphSchema_K2::PC_Double;
  Real.ContainerType = EPinContainerType::Array;
  FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Weights"), Real);
  McpSafeCompileBlueprint(Blueprint);

  FString Error;
  TestTrue(TEXT("an array default is written"),
           McpBlueprintHandlers::McpApplyVariableDefault(Blueprint, TEXT("Weights"), Numbers({1.5, 9.0}), Error));
  TestEqual(TEXT("with no error"), Error, FString());
  TArray<double> Weights = CompiledWeights(Blueprint);
  // Read from the class default: a full compile moves a variable's default text there and clears it.
  TestTrue(TEXT("and the compiled class default holds both items"), Weights.Num() == 2 && Weights[0] == 1.5 && Weights[1] == 9.0);

  TestTrue(TEXT("a second array default on the rebuilt class is written"),
           McpBlueprintHandlers::McpApplyVariableDefault(Blueprint, TEXT("Weights"), Numbers({0.25, 0.5, 0.125}), Error));
  Weights = CompiledWeights(Blueprint);
  TestTrue(TEXT("and replaces the first"), Weights.Num() == 3 && Weights[0] == 0.25 && Weights[2] == 0.125);

  // A behaviour run again writes every default, then compiles once: a compile per array default took most of its time.
  const UObject *Default = Blueprint->GeneratedClass->GetDefaultObject();
  TestTrue(TEXT("a default written without a compile is taken"),
           McpBlueprintHandlers::McpWriteVariableDefault(Blueprint, TEXT("Weights"), Numbers({4.0}), Error));
  TestTrue(TEXT("and the class is not rebuilt"), Blueprint->GeneratedClass->GetDefaultObject() == Default);
  Weights = CompiledWeights(Blueprint);
  TestTrue(TEXT("the class default holds it at once"), Weights.Num() == 1 && Weights[0] == 4.0);
  McpSafeCompileBlueprint(Blueprint);
  TestTrue(TEXT("a compile rebuilds the class"), Blueprint->GeneratedClass->GetDefaultObject() != Default);
  Weights = CompiledWeights(Blueprint);
  TestTrue(TEXT("and keeps the default"), Weights.Num() == 1 && Weights[0] == 4.0);

  McpLetGoBlueprint(Blueprint);
  Package->MarkAsGarbage();
  return true;
}
#endif
