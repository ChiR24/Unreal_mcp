// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Property/McpPropActorRefs.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Domains/Property/McpPropTarget.h"
#include "Dom/JsonValue.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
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
#endif
