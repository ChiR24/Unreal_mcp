// Copyright (c) 2025 EngineWire Contributors

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBlueprintReadPropertyTest, "EngineWire.Blueprint.ReadProperty",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// One default of a Blueprint is read as what it is, whoever declares it: a number, true or false, a list. They came as
// property text ("7.500000", "False", "(\"a\",\"b\")"), which no set takes back and a script reads as true.
bool FMcpBlueprintReadPropertyTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  const FString Path = TEXT("/Game/McpReadProperty_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/BP_Read");
  UPackage *Package = CreatePackage(*Path);
  UBlueprint *Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Read"), BPTYPE_Normal,
                                                                  UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
  if (!TestNotNull(TEXT("an Actor Blueprint"), Blueprint)) {
    Package->MarkAsGarbage();
    return false;
  }
  FAssetRegistryModule::AssetCreated(Blueprint);
  FEdGraphPinType Type;
  Type.PinCategory = UEdGraphSchema_K2::PC_Real;
  Type.PinSubCategory = UEdGraphSchema_K2::PC_Double;
  FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Speed"), Type, TEXT("7.5"));
  Type = FEdGraphPinType();
  Type.PinCategory = UEdGraphSchema_K2::PC_Boolean;
  FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("bLocked"), Type, TEXT("false"));
  Type.PinCategory = UEdGraphSchema_K2::PC_String;
  Type.ContainerType = EPinContainerType::Array;
  FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Lines"), Type, TEXT("(\"a\",\"b\")"));
  McpSafeCompileBlueprint(Blueprint);

  const auto Answer = [&Path](const TCHAR *Name, const TCHAR *Field) {
    const FString Id = TEXT("blueprint-read-property-test");
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("action"), TEXT("get_blueprint"));
    Payload->SetStringField(TEXT("blueprintPath"), Path);
    if (*Name) {
      Payload->SetStringField(TEXT("propertyName"), Name);
    }
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] {
      GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr);
    }, false);
    const TSharedPtr<FJsonValue> Value = Reply.Result.IsValid() ? Reply.Result->TryGetField(Field) : nullptr;
    return Value.IsValid() ? Value : TSharedPtr<FJsonValue>(MakeShared<FJsonValueNull>());
  };
  const auto Read = [&Answer](const TCHAR *Name) { return Answer(Name, TEXT("propertyValue")); };
  const TSharedPtr<FJsonValue> Speed = Read(TEXT("Speed"));
  TestTrue(TEXT("a number"), Speed->Type == EJson::Number && FMath::IsNearlyEqual(Speed->AsNumber(), 7.5));
  const TSharedPtr<FJsonValue> Locked = Read(TEXT("bLocked"));
  TestTrue(TEXT("false, not its name"), Locked->Type == EJson::Boolean && !Locked->AsBool());
  const TSharedPtr<FJsonValue> Lines = Read(TEXT("Lines"));
  TestTrue(TEXT("a list"), Lines->Type == EJson::Array && Lines->AsArray().Num() == 2 && Lines->AsArray()[1]->AsString() == TEXT("b"));
  TestTrue(TEXT("what it inherits"), Read(TEXT("bReplicates"))->Type == EJson::Boolean);
  TestTrue(TEXT("and a component's default"), Read(TEXT("DefaultSceneRoot.bVisible"))->Type == EJson::Boolean);

  // Read whole, each variable's row holds its default: it stood in defaults alone, though the contract lists it here.
  TMap<FString, FString> Rows;
  const TSharedPtr<FJsonValue> Variables = Answer(TEXT(""), TEXT("variables"));
  for (const TSharedPtr<FJsonValue> &Row : Variables->Type == EJson::Array ? Variables->AsArray() : TArray<TSharedPtr<FJsonValue>>()) {
    FString Default;
    Row->AsObject()->TryGetStringField(TEXT("defaultValue"), Default);
    Rows.Add(Row->AsObject()->GetStringField(TEXT("name")), Default);
  }
  TestEqual(TEXT("a variable's row holds its number"), Rows.FindRef(TEXT("Speed")), FString(TEXT("7.500000")));
  TestEqual(TEXT("and its list"), Rows.FindRef(TEXT("Lines")), FString(TEXT("(\"a\",\"b\")")));

  FAssetRegistryModule::AssetDeleted(Blueprint);
  McpLetGoBlueprint(Blueprint);
  Package->ClearDirtyFlag();
  Package->MarkAsGarbage();
  return true;
}
#endif
