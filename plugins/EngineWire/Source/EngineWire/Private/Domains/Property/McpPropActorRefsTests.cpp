// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Property/McpPropActorRefs.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Property/McpPropTarget.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Tests/McpTestFixtures.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
TSharedPtr<FJsonValue> McpRefText(const FString& Text)
{
	return MakeShared<FJsonValueString>(Text);
}

TSharedPtr<FJsonValue> McpRefList(const TArray<FString>& Texts)
{
	TArray<TSharedPtr<FJsonValue>> Items;
	for (const FString& Text : Texts)
	{
		Items.Add(McpRefText(Text));
	}
	return MakeShared<FJsonValueArray>(Items);
}

// The actors a capture's ShowOnlyActors holds, read through the property so no engine version's member type matters.
TArray<UObject*> McpHeldActors(FArrayProperty* List, UObject* Capture)
{
	TArray<UObject*> Held;
	const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(List->Inner);
	FScriptArrayHelper Helper(List, List->ContainerPtrToValuePtr<void>(Capture));
	for (int32 Index = 0; Inner && Index < Helper.Num(); ++Index)
	{
		Held.Add(Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index)));
	}
	return Held;
}
}

// set_property takes an actor reference by the name every other call gives an actor. A path-restricted caller is told
// nothing of an actor in a level outside its prefixes: the name is answered as one no actor has (the reply of the
// refused write named the actor's full path), and a list element the engine's text import finds there anyway (by its
// path, or its bare object name in any level) is refused instead of written.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPropActorRefsCallerPathsTest, "EngineWire.Property.ActorRefs.CallerPaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPropActorRefsCallerPathsTest::RunTest(const FString&)
{
	using namespace McpPropertyTarget;
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	FProperty* OwnerProperty = FindFProperty<FProperty>(AActor::StaticClass(), TEXT("Owner"));
	FArrayProperty* ShowOnly =
		FindFProperty<FArrayProperty>(USceneCaptureComponent2D::StaticClass(), TEXT("ShowOnlyActors"));
	if (!TestNotNull(TEXT("an editor world"), World) || !TestNotNull(TEXT("an actor's Owner"), OwnerProperty) ||
		!TestNotNull(TEXT("a scene capture's ShowOnlyActors"), ShowOnly))
	{
		return false;
	}
	AActor* Target = World->SpawnActor<AActor>();
	AActor* Holder = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("the referenced actor"), Target) || !TestNotNull(TEXT("the capture's actor"), Holder) ||
		!TestNotNull(TEXT("the referenced actor's level"), Target->GetLevel()))
	{
		for (AActor* Made : { Target, Holder })
		{
			if (Made)
			{
				World->EditorDestroyActor(Made, false);
			}
		}
		return false;
	}
	const FString Unique = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Label = TEXT("McpActorRefProbe_") + Unique;
	const FString Missing = TEXT("McpNoSuchActor_") + Unique;
	Target->SetActorLabel(Label);
	// Read after the label is set: the editor may rename the object to match it.
	const FString ObjectName = Target->GetName();
	const FString ActorPath = Target->GetPathName();
	// The capture is the written object, in the same world; it is never registered, so it captures nothing.
	USceneCaptureComponent2D* Capture = NewObject<USceneCaptureComponent2D>(Holder);

	const FMcpCapabilityPrincipal Inside = McpTestPrincipal(TEXT("scoped:actor-refs"), { EMcpCapabilityScope::Write },
		{ Target->GetLevel()->GetOutermost()->GetName() });
	const FMcpCapabilityPrincipal Outside = McpTestPrincipal(TEXT("scoped:actor-refs"), { EMcpCapabilityScope::Write },
		{ TEXT("/Game/McpActorRefsElsewhere_") + Unique });

	TestEqual(TEXT("with no caller active a label becomes the actor's path"),
		ActorNamesToPaths(Capture, OwnerProperty, McpRefText(Label))->AsString(), ActorPath);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Inside);
		TestEqual(TEXT("a caller whose prefixes hold the level gets the actor's path"),
			ActorNamesToPaths(Capture, OwnerProperty, McpRefText(Label))->AsString(), ActorPath);
		const TArray<TSharedPtr<FJsonValue>> Items =
			ActorNamesToPaths(Capture, ShowOnly, McpRefList({ ObjectName }))->AsArray();
		TestTrue(TEXT("and a list element by object name becomes the path too"),
			Items.Num() == 1 && Items[0]->AsString() == ActorPath);
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Outside);
		TestEqual(TEXT("a name no actor has comes back as given"),
			ActorNamesToPaths(Capture, OwnerProperty, McpRefText(Missing))->AsString(), Missing);
		TestEqual(TEXT("so does the label of an actor outside the caller's prefixes"),
			ActorNamesToPaths(Capture, OwnerProperty, McpRefText(Label))->AsString(), Label);
		TestEqual(TEXT("and its object name"),
			ActorNamesToPaths(Capture, OwnerProperty, McpRefText(ObjectName))->AsString(), ObjectName);
		const TArray<TSharedPtr<FJsonValue>> Items =
			ActorNamesToPaths(Capture, ShowOnly, McpRefList({ Label, Missing }))->AsArray();
		TestTrue(TEXT("a list's elements come back as given"),
			Items.Num() == 2 && Items[0]->AsString() == Label && Items[1]->AsString() == Missing);

		FString Error;
		TestFalse(TEXT("a list element the text import finds outside the caller's prefixes is refused"),
			WriteValue(Capture, TEXT("ShowOnlyActors"), ShowOnly, Capture, McpRefList({ ActorPath }), Error));
		TestTrue(TEXT("the refusal says why"), Error.Contains(TEXT("outside the caller's allowed paths")));
		TestEqual(TEXT("and nothing was written"), McpHeldActors(ShowOnly, Capture).Num(), 0);
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Inside);
		FString Error;
		TestTrue(TEXT("inside the caller's prefixes the same element is written"),
			WriteValue(Capture, TEXT("ShowOnlyActors"), ShowOnly, Capture, McpRefList({ ActorPath }), Error));
		const TArray<UObject*> Held = McpHeldActors(ShowOnly, Capture);
		TestTrue(TEXT("and holds the actor"), Held.Num() == 1 && Held[0] == Target);
	}
	World->EditorDestroyActor(Holder, false);
	World->EditorDestroyActor(Target, false);
	return true;
}

namespace
{
FMcpCapturedResponse McpSetOn(const AActor* Actor, const FString& Property, const TSharedPtr<FJsonValue>& Value)
{
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("action"), TEXT("set_property"));
	Payload->SetStringField(TEXT("objectPath"), Actor->GetPathName());
	Payload->SetStringField(TEXT("propertyName"), Property);
	Payload->SetField(TEXT("value"), Value);
	return McpCaptureResponse(TEXT("prop-part"), [&]
	{
		GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(TEXT("prop-part"), TEXT("inspect"), Payload, nullptr);
	}, false);
}
}

// A soft reference takes an actor by its name as well, also inside a structure: a camera's ActorToTrack was written as None and the write
// said success. A name no actor has, and a text that is no path, are refused, and the reference stays.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPropActorRefsSoftTest, "EngineWire.Property.ActorRefs.Soft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPropActorRefsSoftTest::RunTest(const FString&)
{
	UClass* const CameraClass = LoadObject<UClass>(nullptr, TEXT("/Script/CinematicCamera.CineCameraActor"));
	UWorld* const World = McpHandlerUtils::GetEditorWorld();
	if (!TestNotNull(TEXT("a film camera's class"), CameraClass) || !TestNotNull(TEXT("an editor world"), World)) return false;
	AActor* const Camera = World->SpawnActor<AActor>(CameraClass);
	AActor* const Target = World->SpawnActor<AActor>();
	Target->SetActorLabel(TEXT("McpTracked_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FStructProperty* const Settings = FindFProperty<FStructProperty>(CameraClass, TEXT("LookatTrackingSettings"));
	const FSoftObjectProperty* const Track = Settings ? FindFProperty<FSoftObjectProperty>(Settings->Struct, TEXT("ActorToTrack")) : nullptr;
	if (TestNotNull(TEXT("what it looks at, a soft reference"), Track))
	{
		const auto Tracked = [&]
		{
			return Track->ContainerPtrToValuePtr<FSoftObjectPtr>(Settings->ContainerPtrToValuePtr<void>(Camera))->Get();
		};
		const FMcpCapturedResponse Whole = McpSetOn(Camera, Settings->GetName(), MakeShared<FJsonValueObject>(McpTestFields({{TEXT("ActorToTrack"), Target->GetActorLabel()}})));
		TestTrue(TEXT("a name inside a structure is that actor: ") + Whole.Message, Whole.bSuccess && Tracked() == Target);
		for (const TCHAR* Wrong : {TEXT("McpNobodyHere"), TEXT("Camera")})
		{
			const FMcpCapturedResponse Refused = McpSetOn(Camera, TEXT("LookatTrackingSettings.ActorToTrack"), McpRefText(Wrong));
			TestTrue(TEXT("a name nobody has is refused: ") + Refused.Message, !Refused.bSuccess && Refused.Message.Contains(TEXT("No actor")) && Tracked() == Target);
		}
		TestTrue(TEXT("cleared"), McpSetOn(Camera, TEXT("LookatTrackingSettings.ActorToTrack"), McpRefText(TEXT("None"))).bSuccess && !Tracked());
		TestTrue(TEXT("and set by the name alone"), McpSetOn(Camera, TEXT("LookatTrackingSettings.ActorToTrack"), McpRefText(Target->GetActorLabel())).bSuccess && Tracked() == Target);
	}
	World->EditorDestroyActor(Camera, false);
	World->EditorDestroyActor(Target, false);
	return true;
}

// A value of an actor's part, written through the actor: the part works out what follows from it, as in the details panel, and undo takes
// it back. Only the actor was told and recorded, which covers its root part alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPropPartTest, "EngineWire.Property.PartOfActor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPropPartTest::RunTest(const FString&)
{
	UWorld* const World = McpHandlerUtils::GetEditorWorld();
	if (!TestNotNull(TEXT("an editor world"), World)) return false;
	ACharacter* const Walker = World->SpawnActor<ACharacter>();
	const auto Steepest = [Walker] { return Walker->GetCharacterMovement()->GetWalkableFloorZ(); };
	const float Before = Steepest();
	const FMcpCapturedResponse Set = McpSetOn(Walker, TEXT("CharacterMovement.WalkableFloorAngle"), MakeShared<FJsonValueNumber>(60.0));
	TestTrue(FString::Printf(TEXT("the movement works out the steepest floor (%s; %.3f)"), *Set.Message, Steepest()), Set.bSuccess && FMath::IsNearlyEqual(Steepest(), 0.5f, 0.001f));
	TestTrue(TEXT("one undo"), GEditor->UndoTransaction());
	TestTrue(FString::Printf(TEXT("takes both back (%.3f, was %.3f)"), Steepest(), Before), FMath::IsNearlyEqual(Steepest(), Before, 0.001f));
	World->EditorDestroyActor(Walker, false);
	GEditor->ResetTransaction(FText::FromString(TEXT("property part test")));
	return true;
}
#endif
