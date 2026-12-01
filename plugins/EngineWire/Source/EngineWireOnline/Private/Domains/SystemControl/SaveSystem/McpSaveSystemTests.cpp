// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSaveSystemTest, "EngineWire.System.SaveSystem", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace {
McpSaveSystem::FSaveField Field(const TCHAR *Name, const TCHAR *Type, const TCHAR *From = TEXT("")) {
  McpSaveSystem::FSaveField F;
  F.Name = Name;
  F.Type = Type;
  F.RenamedFrom = From;
  return F;
}
} // namespace

// Canonical types, the schema planner's versions, renames and refusals, the history's text round trip, the conversions
// it offers, and the value a migrated field must hold.
bool FMcpSaveSystemTest::RunTest(const FString &) {
  using namespace McpSaveSystem;
  FString Why;
  TestEqual(TEXT("Float is a double in a Blueprint"), Canonical(TEXT("Float"), Why), FString(TEXT("Double")));
  TestEqual(TEXT("a vector keeps its short name"), Canonical(TEXT("Vector"), Why), FString(TEXT("Vector")));
  TestEqual(TEXT("containers nest"), Canonical(TEXT("Map:Name,Int"), Why), FString(TEXT("Map:Name,Int")));
  TestEqual(TEXT("an array of strings"), Canonical(TEXT("Array:String"), Why), FString(TEXT("Array:String")));
  TestTrue(TEXT("a type that does not resolve is refused"), Canonical(TEXT("Nope"), Why).IsEmpty());

  TArray<FVersion> V1, V2, V3, Same;
  TArray<FString> Notes;
  TestTrue(TEXT("the first schema is version 1"), Plan({}, {Field(TEXT("Coins"), TEXT("Int")), Field(TEXT("Score"), TEXT("Int"))}, V1, Why, Notes) && V1.Num() == 1);
  TestTrue(TEXT("the same fields, reordered, keep the version"),
           Plan(V1, {Field(TEXT("Score"), TEXT("Int")), Field(TEXT("Coins"), TEXT("Int"))}, Same, Why, Notes) && Same.Num() == 1);
  TestTrue(TEXT("a rename with a conversion and a numeric change in place make version 2"),
           Plan(V1, {Field(TEXT("Gold"), TEXT("String"), TEXT("Coins")), Field(TEXT("Score"), TEXT("Double"))}, V2, Why, Notes) && V2.Num() == 2 &&
               V2[1].Renames.FindRef(TEXT("Gold")) == TEXT("Coins"));
  TestEqual(TEXT("the renamed-away name stays for old saves"), MigrationFields(V2).FindRef(TEXT("Coins")), FString(TEXT("Int")));
  TestFalse(TEXT("a string cannot become a number in place"), Plan(V1, {Field(TEXT("Coins"), TEXT("String")), Field(TEXT("Score"), TEXT("Int"))}, V3, Why, Notes));
  TestFalse(TEXT("a renamed-away name cannot come back as a new field"),
            Plan(V2, {Field(TEXT("Gold"), TEXT("String")), Field(TEXT("Score"), TEXT("Double")), Field(TEXT("Coins"), TEXT("Bool"))}, V3, Why, Notes));
  TestFalse(TEXT("a rename from a field still kept is refused"),
            Plan(V1, {Field(TEXT("Coins"), TEXT("Int")), Field(TEXT("Gold"), TEXT("Int"), TEXT("Coins")), Field(TEXT("Score"), TEXT("Int"))}, V3, Why, Notes));
  TestFalse(TEXT("a rename no conversion covers is refused"), Plan(V1, {Field(TEXT("Pos"), TEXT("Vector"), TEXT("Coins")), Field(TEXT("Score"), TEXT("Int"))}, V3, Why, Notes));
  TestTrue(TEXT("a chained rename makes version 3"), Plan(V2, {Field(TEXT("Wealth"), TEXT("String"), TEXT("Gold")), Field(TEXT("Score"), TEXT("Double"))}, V3, Why, Notes) &&
                                                         V3.Num() == 3);

  FSaveField Richer = Field(TEXT("Coins"), TEXT("Int"));
  Richer.Default = TEXT("5");
  TestFalse(TEXT("a kept field's default cannot change: old saves that held it would read the new one"), Plan(V1, {Richer, Field(TEXT("Score"), TEXT("Int"))}, Same, Why, Notes));
  FString Literal;
  TestTrue(TEXT("an int old name is cleared to its default literal"), Clearable(TEXT("Int"), TEXT("5"), Literal) && Literal == TEXT("5"));
  TestFalse(TEXT("a vector with a default other than zero is left as it is"), Clearable(TEXT("Vector"), TEXT("(X=1,Y=0,Z=0)"), Literal));

  TArray<FVersion> Read;
  TestTrue(TEXT("the history reads back as written"), ReadHistory(WriteHistory(V3), Read) && Read.Num() == 3 && Read[2].Renames.FindRef(TEXT("Wealth")) == TEXT("Gold") &&
                                                          Read[1].Fields == V3[1].Fields);
  TestFalse(TEXT("history that skips a version is refused"), ReadHistory(TEXT("[{\"v\":2,\"fields\":[]}]"), Read));

  TestNotNull(TEXT("an int becomes a string through the string library"), Conversion(TEXT("Int"), TEXT("String")));
  TestNotNull(TEXT("a string becomes a double"), Conversion(TEXT("String"), TEXT("Double")));
  TestTrue(TEXT("numbers change type in place"), Convertible(TEXT("Int"), TEXT("Double"), true) && !Convertible(TEXT("Bool"), TEXT("Int"), true));
  TestFalse(TEXT("nothing turns a vector into a rotator"), Convertible(TEXT("Vector"), TEXT("Rotator"), false));

  // Version 1 Coins=7 (Int) and Score=9 (Int); 2 renames Coins to Gold (String) and turns Score into a Double; 3 renames
  // Gold to Wealth. From a version 1 save: Wealth "7", Score 9.0. From version 2: Wealth is Gold's text.
  const TMap<FString, FString> One = {{TEXT("Coins"), TEXT("7")}, {TEXT("Score"), TEXT("9")}};
  FString Want;
  bool bDefault = false;
  TestTrue(TEXT("a chained rename carries the converted value"), Expected(V3, 1, One, TEXT("Wealth"), *UObject::StaticClass(), Want, bDefault) && !bDefault && Want == TEXT("7"));
  TestTrue(TEXT("an in-place change converts as the engine does"), Expected(V3, 1, One, TEXT("Score"), *UObject::StaticClass(), Want, bDefault) && FCString::Atod(*Want) == 9.0);
  TArray<FVersion> V4;
  Plan(V3, {Field(TEXT("Wealth"), TEXT("String")), Field(TEXT("Score"), TEXT("Double")), Field(TEXT("Level"), TEXT("Int"))}, V4, Why, Notes);
  TestTrue(TEXT("a field newer than the save takes its default"), Expected(V4, 2, {{TEXT("Gold"), TEXT("s")}}, TEXT("Level"), *UObject::StaticClass(), Want, bDefault) && bDefault);
  const TMap<FString, FString> Real = {{TEXT("Coins"), TEXT("1")}, {TEXT("Score"), TEXT("7.75")}};
  TArray<FVersion> Down;
  Plan(V1, {Field(TEXT("Coins"), TEXT("Int")), Field(TEXT("Score"), TEXT("Double"))}, Down, Why, Notes);
  TArray<FVersion> Back;
  Plan(Down, {Field(TEXT("Coins"), TEXT("Int")), Field(TEXT("Score"), TEXT("Int"))}, Back, Why, Notes);
  TestTrue(TEXT("a double read into an int is truncated, as the engine's cast"), Expected(Back, 2, Real, TEXT("Score"), *UObject::StaticClass(), Want, bDefault) && Want == TEXT("7"));

  const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
  FSpec Spec;
  TestFalse(TEXT("fields are required"), ReadSpec(Payload, Spec, Why));
  Payload->SetStringField(TEXT("saveGamePath"), TEXT("/Game/SG_Test"));
  Payload->SetArrayField(TEXT("fields"), {MakeShared<FJsonValueString>(TEXT("Coins"))});
  TestFalse(TEXT("a field without a type needs an owner"), ReadSpec(Payload, Spec, Why));
  Payload->SetStringField(TEXT("ownerPath"), TEXT("/Game/BP_Owner"));
  TestTrue(TEXT("a field named as the owner's variable"), ReadSpec(Payload, Spec, Why) && Spec.Fields[0].Source == TEXT("Coins") && Spec.SlotName == TEXT("Save"));
  return true;
}
#endif
