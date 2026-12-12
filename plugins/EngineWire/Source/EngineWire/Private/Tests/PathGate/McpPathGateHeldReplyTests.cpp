#include "Core/Security/McpReplyScope.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "MCP/Execute/Guidance/McpAssetNotFoundGuidance.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateHeldReplyTest, "EngineWire.PathGate.HeldReply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpHeldReplyTest
{
// Text with {A} and {B} for Team A's folder and Team B's.
FString Fill(const FMcpPathGateFixture& Fixture, const FString& Text)
{
	constexpr ESearchCase::Type Exact = ESearchCase::CaseSensitive;
	return Text.Replace(TEXT("{A}"), *Fixture.TeamA, Exact).Replace(TEXT("{B}"), *Fixture.TeamB, Exact);
}

TSharedPtr<FJsonObject> Json(const FString& Text)
{
	TSharedPtr<FJsonObject> Object;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
	return Object;
}

FString Write(const TSharedPtr<FJsonObject>& Object)
{
	FString Out;
	if (Object.IsValid())
	{
		FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
	}
	return Out;
}

// The reply Send makes under Id, as a run that waits on it (a script step) or a test takes it: never sent on a wire.
FMcpCapturedResponse Taken(const FString& Id, TFunctionRef<void()> Send)
{
	FMcpResponseCaptureRegistry::Get().Begin(Id, false);
	Send();
	return FMcpResponseCaptureRegistry::Get().End(Id);
}
} // namespace McpHeldReplyTest

// A reply to Team A is built and taken as Team A, however it ends: a script step's reply is confined before the script
// reads it (and still says back what the step named), a dialog holding the editor is not described to it, and while
// its reply is built Team A is the caller every filter on the way answers for, and what its request named is said
// back by each confinement until the reply has gone. The owner and a batch's step are left as they were.
bool FMcpPathGateHeldReplyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	UEngineWireSubsystem* Bridge = NewObject<UEngineWireSubsystem>();
	const FString Shown = McpReplyScope::Placeholder;

	// A script step's reply listing every team's maps: its script gets Team A's only, and is told something was left out.
	const TSharedPtr<FJsonObject> Maps = McpHeldReplyTest::Json(McpHeldReplyTest::Fill(Fixture,
		TEXT(R"({"allMaps": [{"name": "L_B", "path": "{B}/Maps/L_B"}, {"name": "L_A", "path": "{A}/Maps/L_A"}]})")));
	const FString StepId = TEXT("held-reply#step1");
	McpPrequeueGate::RememberRequestPrincipal(StepId, Fixture.A);
	const FMcpCapturedResponse Step = McpHeldReplyTest::Taken(StepId, [&]()
	{
		const FString Said = McpHeldReplyTest::Fill(Fixture, TEXT("{B}/M_B and {A}/M_A listed"));
		Bridge->SendAutomationResponse(nullptr, StepId, true, Said, Maps);
	});
	McpPrequeueGate::ForgetRequestPrincipal(StepId);
	const FString StepSaid = McpHeldReplyTest::Write(Step.Result) + Step.Message;
	TestTrue(TEXT("the step's reply is taken"), Step.bCaptured && Step.bSuccess);
	TestFalse(TEXT("the script reads nothing of Team B's"), StepSaid.Contains(Fixture.TeamB) || StepSaid.Contains(TEXT("L_B")));
	TestTrue(TEXT("and all of its own"),
		Step.Message.Contains(Fixture.TeamA + TEXT("/M_A")) && StepSaid.Contains(Fixture.TeamA + TEXT("/Maps/L_A")));
	TestTrue(TEXT("with the warning the script's reply carries on"), Step.Result.IsValid() && Step.Result->HasField(TEXT("warnings")));
	TestEqual(TEXT("the handler's own object is not changed"), Maps->GetArrayField(TEXT("allMaps")).Num(), 2);

	// A batch's step has no caller of its own: it is taken as the handler sent it (the batch's own reply is confined).
	const FMcpCapturedResponse Batch = McpHeldReplyTest::Taken(TEXT("held-reply-batch"), [&]()
	{
		Bridge->SendAutomationResponse(nullptr, TEXT("held-reply-batch"), true, TEXT("listed"), Maps);
	});
	TestTrue(TEXT("a batch's step is taken whole"), Batch.bCaptured && Batch.Result == Maps);

	// A step naming Team B's content is refused before its handler runs, and the refusal says back what the step named,
	// as a direct call's does.
	TestTrue(TEXT("a handler for the step"), Bridge->RegisterHandler(TEXT("held_reply_step"),
		[](const FString&, const FString&, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket>) { return true; }));
	const TSharedPtr<FJsonObject> Asked = McpHeldReplyTest::Json(McpHeldReplyTest::Fill(Fixture, TEXT(R"({"assetPath": "{B}/SM_Asked"})")));
	const FString Named = TEXT("held-reply#step2");
	McpPrequeueGate::RememberRequestPrincipal(Named, Fixture.A);
	const FMcpCapturedResponse Refused = McpHeldReplyTest::Taken(Named, [&]()
	{
		const McpCapabilityPrincipal::FActiveRequestScope Script(&Fixture.A); // the script's dispatch
		Bridge->RunHandlerInProcess(Named, TEXT("held_reply_step"), Asked, nullptr);
	});
	McpPrequeueGate::ForgetRequestPrincipal(Named);
	TestEqual(TEXT("a step naming Team B's content is refused"), Refused.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestTrue(TEXT("naming what the step named"), Refused.Message.Contains(Fixture.TeamB + TEXT("/SM_Asked")));

	// A dialog holding the editor: Team A hears only that one is up; the owner is told which, as before.
	const FString Title = TEXT("Save changes to L_BossArena?");
	const FString Modal = TEXT("held-reply-modal");
	McpPrequeueGate::RememberRequestPrincipal(Modal, Fixture.A);
	const FMcpCapturedResponse Held = McpHeldReplyTest::Taken(Modal, [&]()
	{
		Bridge->SendModalRefusal(nullptr, Modal, Title, ERequestOrigin::WebSocket);
	});
	McpPrequeueGate::ForgetRequestPrincipal(Modal);
	TestEqual(TEXT("Team A is refused EDITOR_MODAL_ACTIVE"), Held.ErrorCode, FString(TEXT("EDITOR_MODAL_ACTIVE")));
	const bool bDescribed = Held.Result.IsValid() && (Held.Result->HasField(TEXT("dialog")) || Held.Result->HasField(TEXT("modalWindowTitle")));
	TestFalse(TEXT("without the dialog's title, words or buttons"),
		bDescribed || (McpHeldReplyTest::Write(Held.Result) + Held.Message).Contains(TEXT("L_BossArena")));
	const FMcpCapturedResponse Owner = McpHeldReplyTest::Taken(TEXT("held-reply-modal-owner"), [&]()
	{
		Bridge->SendModalRefusal(nullptr, TEXT("held-reply-modal-owner"), Title, ERequestOrigin::WebSocket);
	});
	TestTrue(TEXT("the owner is told which dialog"), Owner.Message.Contains(TEXT("L_BossArena")) && Owner.Result.IsValid() &&
		Owner.Result->HasField(TEXT("modalWindowTitle")));

	// While Team A's reply is built and sent: Team A is the caller (the world the reply names, the near names a miss is
	// given), and what its request named is said back by the funnel's confinement and the route's after it, until the
	// reply has gone.
	UMaterial* Theirs = Fixture.Make<UMaterial>(Fixture.TeamB, TEXT("M_HeldReplyBoss"));
	const TSharedPtr<FJsonObject> Missing = McpHeldReplyTest::Json(McpHeldReplyTest::Fill(Fixture, TEXT(R"({"assetPath": "{A}/M_HeldReplyBos"})")));
	const auto Miss = []()
	{
		return McpHeldReplyTest::Json(TEXT(R"({"status": "error", "errorCode": "ASSET_NOT_FOUND", "message": "Asset not found"})"));
	};
	const FString Reply = TEXT("held-reply-reply");
	McpPrequeueGate::RememberRequestPrincipal(Reply, Fixture.A);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Dispatch(&Fixture.A);
		McpReplyScope::Remember(Reply, Asked);
	}
	{
		const McpReplyScope::FHeldReply AsTeamA(Reply);
		const FMcpCapabilityPrincipal* const Caller = AsTeamA.Caller();
		TestTrue(TEXT("Team A's reply is built as Team A"),
			Caller && Caller->Identity == Fixture.A.Identity && McpCapabilityPrincipal::ActiveRequestPrincipal() == Caller);
		TestNull(TEXT("it names no world Team A is not given"), McpHandlerUtils::GetPlayOrEditorWorld());
		const TSharedPtr<FJsonObject> Receipt = Miss();
		McpAssetNotFoundGuidance::Add(Receipt, Missing);
		TestTrue(TEXT("a miss is guided"), Receipt->HasField(TEXT("similarAssets")));
		TestFalse(TEXT("to none of Team B's assets"), McpHeldReplyTest::Write(Receipt).Contains(Fixture.TeamB));
		TSharedPtr<FJsonObject> None;
		FString Funnel = McpHeldReplyTest::Fill(Fixture, TEXT("{B}/SM_Asked is not there"));
		McpReplyScope::Confine(Fixture.A, Reply, Funnel, None);
		FString Route = Funnel;
		McpReplyScope::Confine(Fixture.A, Reply, Route, None);
		TestEqual(TEXT("the route's confinement says back what the request named, as the funnel's does"), Route,
			McpHeldReplyTest::Fill(Fixture, TEXT("{B}/SM_Asked is not there")));
	}
	McpPrequeueGate::ForgetRequestPrincipal(Reply);
	TestNull(TEXT("no caller is left active once it has gone"), McpCapabilityPrincipal::ActiveRequestPrincipal());
	FString Later = McpHeldReplyTest::Fill(Fixture, TEXT("{B}/SM_Asked"));
	TSharedPtr<FJsonObject> None;
	McpReplyScope::Confine(Fixture.A, Reply, Later, None);
	TestEqual(TEXT("nor is what it named said back after"), Later, Shown);

	// The owner's reply is built as before: no caller is made active, and a miss is guided to near names anywhere.
	{
		const McpReplyScope::FHeldReply AsOwner(TEXT("held-reply-owner"));
		TestNull(TEXT("an unrestricted caller's reply confines nothing"), AsOwner.Caller());
		TestNull(TEXT("and makes no caller active"), McpCapabilityPrincipal::ActiveRequestPrincipal());
		const TSharedPtr<FJsonObject> Receipt = Miss();
		McpAssetNotFoundGuidance::Add(Receipt, Missing);
		TestTrue(TEXT("its miss is guided to the nearest name, whoever's"),
			McpHeldReplyTest::Write(Receipt).Contains(FMcpPathGateFixture::PathOf(Theirs)));
	}
	return true;
}
#endif
