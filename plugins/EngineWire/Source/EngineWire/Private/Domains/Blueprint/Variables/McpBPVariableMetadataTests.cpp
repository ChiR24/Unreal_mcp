// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Blueprint/McpBPDecls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVariableMetadataTest, "EngineWire.Blueprint.VariableMetadata",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// category moves the variable, and a replication key is refused: both were written as metadata text and answered as
// applied, so the variable kept its category and did not replicate.
bool FMcpVariableMetadataTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  UPackage *Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpVariableMetadata_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
  UBlueprint *Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Metadata"), BPTYPE_Normal,
                                                                  UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
  if (!TestNotNull(TEXT("an Actor Blueprint"), Blueprint)) {
    Package->MarkAsGarbage();
    return false;
  }
  FEdGraphPinType Whole;
  Whole.PinCategory = UEdGraphSchema_K2::PC_Int;
  const TArray<FName> Names = {TEXT("Health"), TEXT("Mana")};
  for (const FName &Name : Names) {
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, Name, Whole);
  }
  Blueprint->NewVariables[0].SetMetaData(TEXT("Category"), TEXT("Left by an older call"));
  McpSafeCompileBlueprint(Blueprint);

  FJsonObject Metadata;
  Metadata.SetStringField(TEXT("tooltip"), TEXT("Points left"));
  Metadata.SetStringField(TEXT("category"), TEXT("Stats"));
  TestEqual(TEXT("both keys are applied"), McpBlueprintHandlers::McpWriteVariableMetadata(Blueprint, Names, Metadata).Num(), 2);
  McpSafeCompileBlueprint(Blueprint);
  for (int32 Index = 0; Index < Names.Num(); ++Index) {
    const FString Name = Names[Index].ToString();
    TestEqual(Name + TEXT(" is in the category"), Blueprint->NewVariables[Index].Category.ToString(), FString(TEXT("Stats")));
    const FProperty *Property = FindFProperty<FProperty>(Blueprint->GeneratedClass, Names[Index]);
    TestEqual(Name + TEXT(" and on the class"), Property ? Property->GetMetaData(TEXT("Category")) : FString(), FString(TEXT("Stats")));
    TestEqual(Name + TEXT(" has the tooltip"), Property ? Property->GetMetaData(TEXT("tooltip")) : FString(), FString(TEXT("Points left")));
  }

  const FString Id = TEXT("blueprint-variable-metadata-test");
  const TSharedPtr<FJsonObject> Flag = MakeShared<FJsonObject>();
  Flag->SetStringField(TEXT("replicated"), TEXT("true"));
  const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
  Payload->SetStringField(TEXT("action"), TEXT("set_variable_metadata"));
  Payload->SetStringField(TEXT("blueprintPath"), Package->GetName());
  Payload->SetStringField(TEXT("variableName"), TEXT("Health"));
  Payload->SetObjectField(TEXT("metadata"), Flag);
  const FMcpCapturedResponse Refused = McpCaptureResponse(Id, [&] {
    GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr);
  }, false);
  TestEqual(TEXT("a replication key is refused"), Refused.ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
  TestTrue(TEXT("naming what sets it"), Refused.Message.Contains(TEXT("configure_replication")));

  McpLetGoBlueprint(Blueprint);
  Package->ClearDirtyFlag();
  Package->MarkAsGarbage();
  return true;
}
#endif
