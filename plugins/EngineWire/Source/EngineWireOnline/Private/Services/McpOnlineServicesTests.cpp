// Copyright (c) 2025 EngineWire Contributors

#include "Config/McpIniEdit.h"
#include "Services/McpOnlineServices.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOnlineServicesTest, "EngineWire.Online.Services", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool OsHas(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field, const TCHAR* Check)
{
	for (const TSharedPtr<FJsonValue>& Row : Result->GetArrayField(Field))
	{
		if (Row->AsObject()->GetStringField(TEXT("check")) == Check)
		{
			return true;
		}
	}
	return false;
}
} // namespace

bool FMcpOnlineServicesTest::RunTest(const FString& Parameters)
{
	const FString Key = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEF");
	McpOnlineServices::FFacts Eos;
	Eos.Service = TEXT("EOS");
	Eos.ServicePlugin = TEXT("OnlineSubsystemEOS");
	Eos.bServicePlugin = Eos.bServicePluginExists = Eos.bServiceLoaded = Eos.bUseConnect = true;
	Eos.DefaultArtifact = TEXT("Game");
	Eos.Artifacts = {{TEXT("Game"), TEXT("p"), TEXT("s"), TEXT("d"), TEXT("c"), TEXT("secret"), Key}};
	TSharedPtr<FJsonObject> Result = McpOnlineServices::Verify(Eos);
	TestEqual(TEXT("a complete EOS setup is sound"), Result->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestTrue(TEXT("secrets reported as present only"), Result->GetObjectField(TEXT("eos"))->GetBoolField(TEXT("clientSecret")));

	McpOnlineServices::FFacts NoLogin = Eos;
	NoLogin.bUseConnect = false;
	TestTrue(TEXT("no login flag"), OsHas(McpOnlineServices::Verify(NoLogin), TEXT("problems"), TEXT("eos_login_not_configured")));

	McpOnlineServices::FFacts Unnamed = Eos;
	Unnamed.DefaultArtifact = TEXT("Other");
	TestTrue(TEXT("no artifact by that name"), OsHas(McpOnlineServices::Verify(Unnamed), TEXT("problems"), TEXT("eos_artifact_missing")));
	Unnamed.Artifacts[0].Name.Empty();
	TestFalse(TEXT("an unnamed artifact is the fallback"), OsHas(McpOnlineServices::Verify(Unnamed), TEXT("problems"), TEXT("eos_artifact_missing")));

	McpOnlineServices::FFacts Partial = Eos;
	Partial.Artifacts[0].SandboxId.Empty();
	Partial.Artifacts[0].EncryptionKey = TEXT("short");
	Result = McpOnlineServices::Verify(Partial);
	TestTrue(TEXT("a missing sandbox"), OsHas(Result, TEXT("problems"), TEXT("eos_artifact_incomplete")));
	TestTrue(TEXT("a short key"), OsHas(Result, TEXT("problems"), TEXT("eos_encryption_key_invalid")));

	McpOnlineServices::FFacts Off = Eos;
	Off.bServicePlugin = false;
	Off.bVoice = true;
	Off.DenylistedKeys = {TEXT("EOSSDK.Platform.Game")};
	Result = McpOnlineServices::Verify(Off);
	TestTrue(TEXT("the plugin off"), OsHas(Result, TEXT("problems"), TEXT("service_plugin_missing")));
	TestTrue(TEXT("voice with no EOSVoiceChat"), OsHas(Result, TEXT("problems"), TEXT("voice_unavailable")));
	TestTrue(TEXT("an EncryptionKey key stripped when packaged"), OsHas(Result, TEXT("problems"), TEXT("denylisted_encryption_key")));

	McpOnlineServices::FFacts V2;
	V2.Services = TEXT("Epic");
	V2.ServicesPlugin = TEXT("OnlineServicesEOS");
	Result = McpOnlineServices::Verify(V2);
	TestTrue(TEXT("Epic services with no plugin"), OsHas(Result, TEXT("problems"), TEXT("services_plugin_missing")));
	TestTrue(TEXT("and no platform config"), OsHas(Result, TEXT("problems"), TEXT("eos_platform_missing")));
	TestTrue(TEXT("Null as the subsystem"), OsHas(Result, TEXT("notes"), TEXT("null_service")));

	const TMap<FString, FString> Fields = McpIniEdit::ParseStruct(TEXT("(ArtifactName=\"A,B\",ProductId=p1, SandboxId=\"s\")"));
	TestEqual(TEXT("a quoted comma stays in its field"), Fields.FindRef(TEXT("ArtifactName")), FString(TEXT("A,B")));
	TestEqual(TEXT("an unquoted field"), Fields.FindRef(TEXT("ProductId")), FString(TEXT("p1")));
	TestEqual(TEXT("formatted back"), McpIniEdit::FormatStruct({{TEXT("A"), TEXT("1")}, {TEXT("B"), TEXT("x")}}), FString(TEXT("(A=\"1\",B=\"x\")")));
	const FString Tricky(TEXT("a\",B=\"x\\"));
	TestEqual(TEXT("a quote and backslash survive a round trip"), McpIniEdit::ParseStruct(McpIniEdit::FormatStruct({{TEXT("A"), Tricky}})).FindRef(TEXT("A")), Tricky);
	TestFalse(TEXT("a line break is no ini text"), McpIniEdit::IsLineSafe(TEXT("x\n[Other]")));
	TestTrue(TEXT("64 hex is a key"), McpOnlineServices::ValidEncryptionKey(Key));
	TestEqual(TEXT("eos is EOS"), McpOnlineServices::CanonicalService(TEXT("eos")), FString(TEXT("EOS")));
	TestEqual(TEXT("Epic services come from OnlineServicesEOS"), McpOnlineServices::ServicesPlugins(TEXT("epic"))[0], FString(TEXT("OnlineServicesEOS")));
	return true;
}
#endif
