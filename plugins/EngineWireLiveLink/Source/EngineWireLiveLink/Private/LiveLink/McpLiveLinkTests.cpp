// Copyright (c) 2025 EngineWire Contributors

#include "LiveLink/McpLiveLink.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLiveLinkBindingsTest, "EngineWire.Cinematics.LiveLinkBindings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpLiveLink::FSubject LlSubject(const FString& Name, const FString& Role, TArray<FString> Roles)
{
	McpLiveLink::FSubject Subject;
	Subject.Name = Name;
	Subject.Role = Role;
	Subject.Source = TEXT("Live Link Broadcast");
	Subject.bHasData = true;
	Subject.Roles = MoveTemp(Roles);
	return Subject;
}

McpLiveLink::FBinding LlBinding(const FString& Actor, const FString& Subject, const FString& Role, const FString& Target)
{
	McpLiveLink::FBinding Binding;
	Binding.Actor = Actor;
	Binding.Component = TEXT("LiveLinkController");
	Binding.Subject = Subject;
	Binding.Role = Role;
	Binding.Controller = TEXT("LiveLinkTransformController");
	Binding.Target = Target;
	Binding.TargetPath = Actor + TEXT(".") + Target;
	Binding.bFollowChecked = true;
	return Binding;
}

TMap<FString, int32> LlCounts(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}
} // namespace

bool FMcpLiveLinkBindingsTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("short role"), McpLiveLink::ShortRole(TEXT("LiveLinkCameraRole")), FString(TEXT("Camera")));
	TestEqual(TEXT("role class"), McpLiveLink::RoleClassName(TEXT("Transform")), FString(TEXT("LiveLinkTransformRole")));

	const TArray<McpLiveLink::FSubject> Stage = {LlSubject(TEXT("Tracker"), TEXT("Transform"), {TEXT("Basic"), TEXT("Transform")}),
		LlSubject(TEXT("CineCam"), TEXT("Camera"), {TEXT("Basic"), TEXT("Transform"), TEXT("Camera")})};
	const TSharedPtr<FJsonObject> Ok = McpLiveLink::Verify(Stage, {LlBinding(TEXT("Prop"), TEXT("Tracker"), TEXT("Transform"), TEXT("Root")),
		LlBinding(TEXT("Camera"), TEXT("CineCam"), TEXT("Camera"), TEXT("CameraComponent"))}, {}, false);
	TestEqual(TEXT("following bindings are ok"), Ok->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("nothing unbound"), LlCounts(Ok, TEXT("notes")).FindRef(TEXT("unbound_subject")), 0);

	// Two sources send Tracker, the second switched off: a component gets the one that is on.
	TArray<McpLiveLink::FSubject> Twice = Stage;
	Twice.Add(LlSubject(TEXT("Tracker"), TEXT("Transform"), {TEXT("Transform")}));
	Twice.Last().bEnabled = false;
	TestEqual(TEXT("one name from two sources, one of them off"),
		LlCounts(McpLiveLink::Verify(Twice, {LlBinding(TEXT("Prop"), TEXT("Tracker"), TEXT("Transform"), TEXT("Root"))}, {}, false), TEXT("problems")).FindRef(TEXT("disabled_subject")), 0);

	TArray<McpLiveLink::FSubject> Broken = Stage;
	Broken[0].bEnabled = false;
	Broken.Add(LlSubject(TEXT("Silent"), TEXT("Transform"), {TEXT("Transform")}));
	Broken.Last().bHasData = false;
	Broken.Add(LlSubject(TEXT("Gone"), TEXT("Transform"), {TEXT("Transform")}));
	Broken.Last().bSourceAlive = false;
	Broken.Add(LlSubject(TEXT("Spare"), TEXT("Transform"), {TEXT("Transform")}));
	TArray<McpLiveLink::FBinding> Bindings = {
		LlBinding(TEXT("A"), TEXT("Tracker"), TEXT("Transform"), TEXT("Root")),     // disabled subject
		LlBinding(TEXT("B"), TEXT("Nobody"), TEXT("Transform"), TEXT("Root")),      // unknown
		LlBinding(TEXT("C"), TEXT("Tracker"), TEXT("Camera"), TEXT("Root")),        // a transform is not a camera
		LlBinding(TEXT("D"), TEXT("Silent"), TEXT("Transform"), TEXT("Root")),      // no data
		LlBinding(TEXT("E"), TEXT("Gone"), TEXT("Transform"), TEXT("Root")),        // dead source
		LlBinding(TEXT("F"), TEXT("CineCam"), TEXT("Camera"), FString()),           // no target
		LlBinding(TEXT("G"), TEXT("CineCam"), TEXT("Camera"), TEXT("Root")),        // lagging
		LlBinding(TEXT("G"), TEXT("CineCam"), TEXT("Transform"), TEXT("Root")),     // the same target from a second component
		LlBinding(TEXT("H"), TEXT("CineCam"), TEXT("Camera"), TEXT("Root")),        // no controller, editor update off
	};
	Bindings[5].TargetPath.Reset();
	Bindings[6].ErrorCm = 12.0;
	Bindings[7].Component = TEXT("LiveLinkController2");
	Bindings[8].Controller.Reset();
	Bindings[8].bUpdateInEditor = false;
	Bindings[8].bFollowChecked = false;
	const TSharedPtr<FJsonObject> Bad = McpLiveLink::Verify(Broken, Bindings, {TEXT("Tracker"), TEXT("Witness")}, false);
	const TMap<FString, int32> Problems = LlCounts(Bad, TEXT("problems"));
	const TMap<FString, int32> Notes = LlCounts(Bad, TEXT("notes"));
	TestEqual(TEXT("problems"), Bad->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	TestEqual(TEXT("disabled_subject"), Problems.FindRef(TEXT("disabled_subject")), 1);
	TestEqual(TEXT("unknown_subject"), Problems.FindRef(TEXT("unknown_subject")), 1);
	TestEqual(TEXT("role_unsupported"), Problems.FindRef(TEXT("role_unsupported")), 1);
	TestEqual(TEXT("no_data"), Problems.FindRef(TEXT("no_data")), 1);
	TestEqual(TEXT("dead_source"), Problems.FindRef(TEXT("dead_source")), 1);
	TestEqual(TEXT("no_target"), Problems.FindRef(TEXT("no_target")), 1);
	TestEqual(TEXT("no_controller"), Problems.FindRef(TEXT("no_controller")), 1);
	TestEqual(TEXT("not_following"), Problems.FindRef(TEXT("not_following")), 1);
	TestEqual(TEXT("double_driven: G.Root by both of G's components"), Problems.FindRef(TEXT("double_driven")), 1);
	TestEqual(TEXT("missing_preset_subject"), Problems.FindRef(TEXT("missing_preset_subject")), 1);
	TestEqual(TEXT("unbound_subject"), Notes.FindRef(TEXT("unbound_subject")), 1);
	TestEqual(TEXT("editor_update_off"), Notes.FindRef(TEXT("editor_update_off")), 1);
	TestEqual(TEXT("in Play, editor_update_off does not apply"), LlCounts(McpLiveLink::Verify(Broken, Bindings, {}, true), TEXT("notes")).FindRef(TEXT("editor_update_off")), 0);
	TestEqual(TEXT("no_subjects"), LlCounts(McpLiveLink::Verify({}, {}, {}, false), TEXT("notes")).FindRef(TEXT("no_subjects")), 1);
	return true;
}
#endif
