// What inspect_class lists of a class's properties, on a real engine class: its own by default with the inherited
// ones counted, the ones named (by name or by a word their names hold), or every one.

#include "Domains/Inspect/McpInspectShared.h"
#include "EngineWireSettings.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "GameFramework/Character.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpInspectClassListingTest,
	"EngineWire.Inspect.ClassListing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpInspectClassListingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpInspectHandlers;
	const auto NamesOf = [](const TSharedPtr<FJsonObject>& Reply, const TCHAR* Field)
	{
		TArray<FString> Out;
		for (const TSharedPtr<FJsonValue>& Row : Reply->GetArrayField(TEXT("properties"))) Out.Add(Row->AsObject()->GetStringField(Field));
		return Out;
	};

	// By default: what the class itself declares, and what it inherits counted per ancestor.
	const TSharedPtr<FJsonObject> Own = MakeShared<FJsonObject>();
	McpDescribeClass(ACharacter::StaticClass(), Own);
	const TArray<FString> Owners = NamesOf(Own, TEXT("declaredIn"));
	TestTrue(TEXT("only the class's own properties are listed"),
		Owners.Num() > 0 && !Owners.ContainsByPredicate([](const FString& Owner) { return !Owner.Equals(TEXT("Character")); }));
	const TSharedPtr<FJsonObject>* Counts = nullptr;
	TestTrue(TEXT("what it inherits is counted per ancestor"), Own->TryGetObjectField(TEXT("inheritedProperties"), Counts) && Counts &&
		(*Counts)->GetNumberField(TEXT("Actor")) > 50 && (*Counts)->GetNumberField(TEXT("Pawn")) > 5);
	TestTrue(TEXT("the total still counts every property"), Own->GetNumberField(TEXT("propertyCount")) > Owners.Num());
	bool bDefault = false;
	for (const TSharedPtr<FJsonValue>& Row : Own->GetArrayField(TEXT("properties")))
	{
		bDefault = bDefault || (Row->AsObject()->GetStringField(TEXT("name")) == TEXT("JumpMaxCount") && Row->AsObject()->GetStringField(TEXT("defaultValue")) == TEXT("1"));
	}
	TestTrue(TEXT("each row carries its default, and no object beside the list repeats them"), bDefault && !Own->HasField(TEXT("defaultProperties")));
	TestFalse(TEXT("nothing asked for was cut"), Own->GetBoolField(TEXT("propertiesTruncated")));

	// By name: an exact name is that property alone, wherever it is declared; a word lists the names that hold it.
	const TSharedPtr<FJsonObject> Named = MakeShared<FJsonObject>();
	McpDescribeClass(ACharacter::StaticClass(), Named, {TEXT("tags"), TEXT("jumpmax"), TEXT("NoSuchProperty")});
	const TArray<FString> Names = NamesOf(Named, TEXT("name"));
	TestTrue(TEXT("an inherited property by its exact name, in any case"), Names.Contains(TEXT("Tags")));
	TestTrue(TEXT("the properties whose names hold a word"), Names.Contains(TEXT("JumpMaxCount")) && Names.Contains(TEXT("JumpMaxHoldTime")));
	TestEqual(TEXT("and no other"), Names.Num(), 3);
	const TArray<TSharedPtr<FJsonValue>>* Missing = nullptr;
	TestTrue(TEXT("an entry that matches nothing is named"), Named->TryGetArrayField(TEXT("missingProperties"), Missing) && Missing &&
		Missing->Num() == 1 && (*Missing)[0]->AsString() == TEXT("NoSuchProperty"));
	TestFalse(TEXT("a named listing counts no ancestors"), Named->HasField(TEXT("inheritedProperties")));

	// Everything, on request.
	const TSharedPtr<FJsonObject> All = MakeShared<FJsonObject>();
	McpDescribeClass(ACharacter::StaticClass(), All, TArray<FString>(), true);
	const int32 Whole = NamesOf(All, TEXT("name")).Num();
	TestTrue(TEXT("inherited lists the ancestors' properties too"), Whole > Owners.Num() && Whole <= 200 && !All->HasField(TEXT("inheritedProperties")));

	// The plugin's own settings class holds the capability token as a default. Every reply is masked on its way out,
	// and the mask reads a row's name beside its defaultValue: the token's row leaves masked.
	const TSharedPtr<FJsonObject> Settings = MakeShared<FJsonObject>();
	McpDescribeClass(UEngineWireSettings::StaticClass(), Settings);
	McpMaskSecretsDeep(Settings);
	bool bTokenRow = false;
	bool bTokenMasked = true;
	for (const TSharedPtr<FJsonValue>& Row : Settings->GetArrayField(TEXT("properties")))
	{
		if (!Row->AsObject()->GetStringField(TEXT("name")).Contains(TEXT("Token"))) continue;
		bTokenRow = true;
		bTokenMasked = bTokenMasked && Row->AsObject()->GetStringField(TEXT("defaultValue")) == TEXT("[REDACTED]");
	}
	TestTrue(TEXT("a token's default leaves masked"), bTokenRow && bTokenMasked);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
