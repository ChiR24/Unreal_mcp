// McpAssetNotFoundGuidanceTests.cpp — a call refused as not found while a path it was given names no asset
// (MCP/Execute/Guidance/McpAssetNotFoundGuidance.h) says which path is missing and lists the assets with the nearest names; other
// refusals, successes and paths that exist are left as the handler answered them.

#include "MCP/Execute/Guidance/McpActorNotFoundGuidance.h"
#include "MCP/Execute/Guidance/McpAssetNotFoundGuidance.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "Testing/McpIsolatedTest.h"

namespace
{
TSharedPtr<FJsonObject> Refusal(const TCHAR* Code)
{
	TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
	Receipt->SetStringField(TEXT("status"), TEXT("error"));
	Receipt->SetStringField(TEXT("errorCode"), Code);
	return Receipt;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpAssetNotFoundGuidanceTest,
	"EngineWire.Gateway.AssetNotFoundGuidance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAssetNotFoundGuidanceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TSharedPtr<FJsonObject> Arguments = MakeShared<FJsonObject>();
	Arguments->SetStringField(TEXT("widgetPath"), TEXT("/Game/NoSuchFolder/WBP_NoSuchMenu.WBP_NoSuchMenu"));
	Arguments->SetStringField(TEXT("materialPath"), TEXT("/Engine/EngineMaterials/DefaultMaterial"));
	Arguments->SetStringField(TEXT("classPath"), TEXT("/Script/Engine.Actor"));
	Arguments->SetStringField(TEXT("name"), TEXT("/Game/NotAPathArgument"));
	const TArray<FString> Missing = McpAssetNotFoundGuidance::MissingPaths(Arguments);
	TestEqual(TEXT("only the path argument naming nothing is missing"), Missing.Num(), 1);
	if (Missing.Num() == 1) TestEqual(TEXT("it is read as its package"), Missing[0], FString(TEXT("/Game/NoSuchFolder/WBP_NoSuchMenu")));

	const TSharedPtr<FJsonObject> NotFound = Refusal(TEXT("ASSET_NOT_FOUND"));
	McpAssetNotFoundGuidance::Add(NotFound, Arguments);
	const TArray<TSharedPtr<FJsonValue>>* Suggestions = nullptr;
	TestTrue(TEXT("a not-found refusal gains a suggestion"), NotFound->TryGetArrayField(TEXT("suggestions"), Suggestions) && Suggestions->Num() == 1);
	if (Suggestions && Suggestions->Num() == 1)
	{
		TestTrue(TEXT("the suggestion names the missing path"), (*Suggestions)[0]->AsString().Contains(TEXT("/Game/NoSuchFolder/WBP_NoSuchMenu")));
	}
	TestTrue(TEXT("similarAssets is set, empty or not"), NotFound->HasTypedField<EJson::Array>(TEXT("similarAssets")));

	// A native class sent where an asset is asked for is named as a class, with what reads one.
	const TSharedPtr<FJsonObject> AsAsset = MakeShared<FJsonObject>();
	AsAsset->SetStringField(TEXT("assetPath"), TEXT("/Script/Engine.Actor"));
	const TSharedPtr<FJsonObject> ClassRefused = Refusal(TEXT("ASSET_NOT_FOUND"));
	McpAssetNotFoundGuidance::Add(ClassRefused, AsAsset);
	const TArray<TSharedPtr<FJsonValue>>* ClassSaid = nullptr;
	TestTrue(TEXT("a class path sent as an asset is named as a class"), ClassRefused->TryGetArrayField(TEXT("suggestions"), ClassSaid)
		&& ClassSaid->Num() == 1 && (*ClassSaid)[0]->AsString().Contains(TEXT("inspect_class")));

	const TSharedPtr<FJsonObject> Other = Refusal(TEXT("INVALID_ARGUMENT"));
	McpAssetNotFoundGuidance::Add(Other, Arguments);
	TestFalse(TEXT("another refusal is left alone"), Other->HasField(TEXT("suggestions")));
	TSharedPtr<FJsonObject> Done = MakeShared<FJsonObject>();
	Done->SetStringField(TEXT("status"), TEXT("success"));
	McpAssetNotFoundGuidance::Add(Done, Arguments);
	TestFalse(TEXT("a success is left alone"), Done->HasField(TEXT("suggestions")));

	TestTrue(TEXT("a script's step is told it in one line"), McpAssetNotFoundGuidance::Hint(TEXT("ASSET_NOT_FOUND"), Arguments).StartsWith(TEXT(" No asset is at /Game/NoSuchFolder/WBP_NoSuchMenu")));
	TestTrue(TEXT("and nothing of another refusal"), McpAssetNotFoundGuidance::Hint(TEXT("INVALID_ARGUMENT"), Arguments).IsEmpty());

	TestEqual(TEXT("an empty name has no neighbours"), McpAssetNotFoundGuidance::Nearest(TEXT("/Game/__")).Num(), 0);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpActorNotFoundGuidanceTest,
	"EngineWire.Gateway.ActorNotFoundGuidance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An actor that is not there: the labels nearest its name are told, a role of the running game (PlayerPawn) is explained, since
// no actor is labelled so, and one that several share is answered with the names that reach each.
bool FMcpActorNotFoundGuidanceTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	const auto Guided = [](const TCHAR* Name, const TCHAR* Code = TEXT("ACTOR_NOT_FOUND"), const TCHAR* Key = TEXT("actorName"))
	{
		const TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
		Receipt->SetStringField(TEXT("errorCode"), Code);
		const TSharedPtr<FJsonObject> Arguments = MakeShared<FJsonObject>();
		Arguments->SetStringField(Key, Name);
		McpActorNotFoundGuidance::Add(Receipt, Arguments);
		return Receipt;
	};
	const auto Said = [](const TSharedPtr<FJsonObject>& Receipt)
	{
		const TArray<TSharedPtr<FJsonValue>>* Suggestions = nullptr;
		return Receipt->TryGetArrayField(TEXT("suggestions"), Suggestions) && Suggestions->Num() == 1 ? (*Suggestions)[0]->AsString() : FString();
	};
	TestTrue(TEXT("a name nothing comes near is told so"), Said(Guided(TEXT("Zqxj_Vwkp"))).Contains(TEXT("nor near it")));
	TestTrue(TEXT("a role is explained"), Said(Guided(TEXT("playerpawn"))).Contains(TEXT("is a role in the running game")));
	TestTrue(TEXT("whichever call names it"), Said(Guided(TEXT("GameInstance"), TEXT("OBJECT_NOT_FOUND"))).Contains(TEXT("is a role in the running game")));

	UWorld* World = McpHandlerUtils::GetEditorWorld();
	AActor* Twins[] = {World->SpawnActor<AActor>(), World->SpawnActor<AActor>()};
	for (AActor* Twin : Twins) Twin->SetActorLabel(TEXT("McpGuidanceTwin"));
	const TSharedPtr<FJsonObject> Shared = Guided(TEXT("mcpguidancetwin"));
	TestTrue(TEXT("a name two actors share is answered with the name of each: ") + Said(Shared), Said(Shared).Contains(Twins[0]->GetName() + TEXT(", ") + Twins[1]->GetName()));
	Twins[1]->SetActorLabel(TEXT("BP_McpGuidance_Lamp_07"));
	const FString Lamp = Said(Guided(TEXT("mcpguidance lamp7")));
	TestTrue(TEXT("one written another way is answered with its label: ") + Lamp, Lamp.Contains(TEXT("nearest labels: BP_McpGuidance_Lamp_07")));
	TestEqual(TEXT("so is one asked for as an object"), Said(Guided(TEXT("mcpguidance lamp7"), TEXT("OBJECT_NOT_FOUND"), TEXT("objectPath"))), Lamp);
	const auto Miss = Guided(TEXT("mcpguidance lamp7"), TEXT("NOT_FOUND"));
	TestTrue(TEXT("a generic miss alone is not an actor lookup"), Said(Miss).IsEmpty());
	Miss->SetStringField(TEXT("capabilityId"), TEXT("animation_physics.bind_groom"));
	const auto Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("actorName"), TEXT("mcpguidance lamp7"));
	McpActorNotFoundGuidance::Add(Miss, Args);
	TestEqual(TEXT("a groom miss suggests the actor without selecting it"), Said(Miss), Lamp);
	TestEqual(TEXT("the refusal code is unchanged"), Miss->GetStringField(TEXT("errorCode")), FString(TEXT("NOT_FOUND")));
	TestTrue(TEXT("nothing is said of one that is there"), Said(Guided(TEXT("McpGuidanceTwin"), TEXT("OBJECT_NOT_FOUND"))).IsEmpty());
	for (AActor* Twin : Twins) World->DestroyActor(Twin);
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
