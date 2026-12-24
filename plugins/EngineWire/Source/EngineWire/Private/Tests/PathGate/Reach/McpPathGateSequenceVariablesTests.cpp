// McpPathGateSequenceVariablesTests.cpp — a Level Sequence's console variable track sets every variable its sections name
// while the sequence plays. Team A (held to its folder) adds none to its own sequence, and gives a section of one the owner
// added there no value: by the sequence's path, by one named variable, by the section itself, in a batch, or inside an
// object the engine's JSON import makes. Nor does it change what a preset in its own folder saves, which a section's
// collection may point at. Its other tracks, the section's other properties and the preset's description stay its to
// change, and the owner adds the track and sets the values as before. Nothing is played or saved.

#include "Foundation/BridgeHelpers/Properties/McpPropConsoleVariables.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Property/McpPropTarget.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"

namespace McpPathGateSequenceVariables
{
TSharedPtr<FJsonValue> Parsed(const FString& Json)
{
	TSharedPtr<FJsonValue> Value;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	FJsonSerializer::Deserialize(Reader, Value);
	return Value;
}

// add_track Type to the sequence at Path as Caller (null: the owner).
FMcpCapturedResponse AddTrack(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const FString& Path, const TCHAR* Type)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const TSharedPtr<FJsonObject> Body = McpTestFields({ { TEXT("path"), Path }, { TEXT("trackType"), Type } });
	return McpCaptureResponse(Id, [&]() { McpSequenceTracks::HandleAddTrack(&Bridge, Id, Body, nullptr); }, false);
}

// inspect set_property on Object as Caller, through the in-process dispatch entry (a script step's); Field is value with
// Property named, or properties. markDirty false: the write stays in memory.
FMcpCapturedResponse Set(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const UObject& Object, const FString& Property,
	const TCHAR* Field, const TSharedPtr<FJsonValue>& Value)
{
	const TSharedPtr<FJsonObject> Body = McpTestFields({ { TEXT("action"), TEXT("set_property") }, { TEXT("objectPath"), Object.GetPathName() } });
	if (!Property.IsEmpty())
	{
		Body->SetStringField(TEXT("propertyName"), Property);
	}
	Body->SetField(Field, Value);
	Body->SetBoolField(TEXT("markDirty"), false);
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	return McpCaptureResponse(Id, [&]() { Bridge.RunHandlerInProcess(Id, TEXT("inspect"), Body, nullptr); }, false);
}
} // namespace McpPathGateSequenceVariables

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSequenceVariablesTest, "EngineWire.PathGate.SequenceConsoleVariables",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateSequenceVariablesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSequenceVariables;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the subsystem is up"), Bridge))
	{
		return false;
	}
	const UClass* SectionClass = FindObject<UClass>(nullptr, TEXT("/Script/MovieSceneTracks.MovieSceneCVarSection"));
	FProperty* Variables = SectionClass ? SectionClass->FindPropertyByName(TEXT("ConsoleVariables")) : nullptr;
	if (!Variables)
	{
		AddInfo(TEXT("This engine has no console variable track: there is nothing to hold."));
		return true;
	}
	FMcpPathGateFixture Fixture;
	ULevelSequence* Sequence = Fixture.Make<ULevelSequence>(Fixture.TeamA, TEXT("LS_PathGateVariables"));
	Sequence->Initialize();
	UMovieScene* Scene = Sequence->GetMovieScene();
	const FString Path = Sequence->GetPathName();

	// The track, by its short name and by its class: refused to Team A, which adds its other tracks.
	for (const TCHAR* Type : {TEXT("CVar"), TEXT("MovieSceneCVarTrack")})
	{
		TestEqual(FString::Printf(TEXT("Team A adding a %s track is refused"), Type), AddTrack(*Bridge, &Fixture.A, Path, Type).ErrorCode,
			FString(TEXT("PATH_NOT_PERMITTED")));
	}
	TestEqual(TEXT("and no track is made"), MCP_GET_MOVIESCENE_TRACKS(Scene).Num(), 0);
	TestTrue(TEXT("positive control: the owner adds one"), AddTrack(*Bridge, nullptr, Path, TEXT("CVar")).bSuccess);
	TestTrue(TEXT("positive control: Team A adds a fade track"), AddTrack(*Bridge, &Fixture.A, Path, TEXT("MovieSceneFadeTrack")).bSuccess);
	UMovieSceneTrack* Track = nullptr;
	if (MCP_GET_MOVIESCENE_TRACKS(Scene).Num() == 2)
	{
		Track = MCP_GET_MOVIESCENE_TRACKS(Scene)[0];
	}
	UMovieSceneSection* Section = Track ? Track->CreateNewSection() : nullptr;
	if (!TestTrue(TEXT("the owner's track makes a console variable section"), Section && Section->IsA(SectionClass)))
	{
		return false;
	}
	Track->AddSection(*Section);

	// A name no variable has: the section is only read back, never played.
	const FString Name = TEXT("McpPathGateSequence") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const TCHAR* const Tracks = UMovieScene::StaticClass()->FindPropertyByName(TEXT("Tracks")) ? TEXT("Tracks") : TEXT("MasterTracks");
	const FString Values = FString::Printf(TEXT("MovieScene.%s[0].Sections[0].ConsoleVariables.ValuesByCVar"), Tracks);
	const auto Map = [&Name](const TCHAR* Value) { return Parsed(FString::Printf(TEXT("{\"%s\": \"%s\"}"), *Name, Value)); };
	const FMcpCapturedResponse ByOwner = Set(*Bridge, nullptr, *Sequence, Values, TEXT("value"), Map(TEXT("Owner")));
	const FString Before = McpPropertyTarget::ValueText(Variables, Section);
	if (!TestTrue(TEXT("positive control: the owner gives the section a variable (") + ByOwner.Message + TEXT(")"),
			ByOwner.bSuccess && Before.Contains(Name) && Before.Contains(TEXT("Owner"))))
	{
		return false;
	}

	const auto Refused = [&](const TCHAR* What, const FMcpCapturedResponse& Reply)
	{
		TestTrue(FString::Printf(TEXT("%s is refused (%s)"), What, *Reply.Message),
			Reply.bCaptured && !Reply.bSuccess && Reply.Message.Contains(TEXT("console variable track")));
		TestEqual(FString::Printf(TEXT("%s leaves the owner's values"), What), McpPropertyTarget::ValueText(Variables, Section), Before);
	};
	const FString Text = FString::Printf(TEXT("(ValuesByCVar=((\"%s\", \"TeamA\")))"), *Name);
	Refused(TEXT("Team A writing the section's variables"), Set(*Bridge, &Fixture.A, *Sequence, Values, TEXT("value"), Map(TEXT("TeamA"))));
	Refused(TEXT("one variable by its name"), Set(*Bridge, &Fixture.A, *Sequence, Values + TEXT("[") + Name + TEXT("]"), TEXT("value"),
		MakeShared<FJsonValueString>(TEXT("TeamA"))));
	Refused(TEXT("the section's own export text"), Set(*Bridge, &Fixture.A, *Section, TEXT("ConsoleVariables"), TEXT("value"), MakeShared<FJsonValueString>(Text)));
	const TSharedPtr<FJsonObject> Batch = McpTestFields({ { TEXT("ConsoleVariables"), Text } });
	Refused(TEXT("a batch"), Set(*Bridge, &Fixture.A, *Section, FString(), TEXT("properties"), MakeShared<FJsonValueObject>(Batch)));
	if (SectionClass->FindPropertyByName(TEXT("ConsoleVariableCollections")))
	{
		Refused(TEXT("a preset collection"), Set(*Bridge, &Fixture.A, *Section, TEXT("ConsoleVariableCollections"), TEXT("value"),
			Parsed(TEXT("[{\"bOnlyIncludeChecked\": true}]"))));
	}

	// A preset of Team A's own folder: a section the owner pointed at it sets what it saves.
	const UClass* PresetClass = FindObject<UClass>(nullptr, TEXT("/Script/ConsoleVariablesEditorRuntime.ConsoleVariablesAsset"));
	FProperty* Saved = PresetClass ? PresetClass->FindPropertyByName(TEXT("SavedCommands")) : nullptr;
	UPackage* PresetPackage = Saved ? McpCreatePackageOrNull(Fixture.TeamA + TEXT("/CVP_PathGateVariables")) : nullptr;
	if (!PresetPackage)
	{
		AddInfo(TEXT("The engine's console variable presets are off here: there is none to hold."));
	}
	else
	{
		Fixture.Packages.Add(PresetPackage);
		UObject* Preset = NewObject<UObject>(PresetPackage, PresetClass, TEXT("CVP_PathGateVariables"), RF_Public | RF_Standalone | RF_Transactional);
		const auto List = [&Name](const TCHAR* Value)
		{
			return Parsed(FString::Printf(TEXT("[{\"CommandName\": \"%s\", \"CommandValueAsString\": \"%s\"}]"), *Name, Value));
		};
		const FMcpCapturedResponse Filled = Set(*Bridge, nullptr, *Preset, TEXT("SavedCommands"), TEXT("value"), List(TEXT("Owner")));
		const FString Kept = McpPropertyTarget::ValueText(Saved, Preset);
		TestTrue(TEXT("positive control: the owner fills a preset (") + Filled.Message + TEXT(")"), Filled.bSuccess && Kept.Contains(TEXT("Owner")));
		const auto RefusedPreset = [&](const TCHAR* What, const FMcpCapturedResponse& Reply)
		{
			TestTrue(FString::Printf(TEXT("%s is refused (%s)"), What, *Reply.Message),
				Reply.bCaptured && !Reply.bSuccess && Reply.Message.Contains(TEXT("console variable track")));
			TestEqual(FString::Printf(TEXT("%s leaves the preset"), What), McpPropertyTarget::ValueText(Saved, Preset), Kept);
		};
		RefusedPreset(TEXT("Team A writing the preset's list"), Set(*Bridge, &Fixture.A, *Preset, TEXT("SavedCommands"), TEXT("value"), List(TEXT("TeamA"))));
		RefusedPreset(TEXT("one entry's value"), Set(*Bridge, &Fixture.A, *Preset, TEXT("SavedCommands[0].CommandValueAsString"), TEXT("value"),
			MakeShared<FJsonValueString>(TEXT("TeamA"))));
		RefusedPreset(TEXT("a whole entry"), Set(*Bridge, &Fixture.A, *Preset, TEXT("SavedCommands[0]"), TEXT("value"),
			Parsed(FString::Printf(TEXT("{\"CommandName\": \"%s\", \"CommandValueAsString\": \"TeamA\"}"), *Name))));
		const FMcpCapturedResponse Described = Set(*Bridge, &Fixture.A, *Preset, TEXT("VariableCollectionDescription"), TEXT("value"),
			MakeShared<FJsonValueString>(TEXT("Team A's notes")));
		TestTrue(TEXT("positive control: Team A writes its description (") + Described.Message + TEXT(")"), Described.bSuccess);
	}

	const FMcpCapturedResponse Row = Set(*Bridge, &Fixture.A, *Section, TEXT("RowIndex"), TEXT("value"), MakeShared<FJsonValueNumber>(3));
	TestTrue(TEXT("positive control: Team A moves the section to another row (") + Row.Message + TEXT(")"), Row.bSuccess && Section->GetRowIndex() == 3);

	// A binding's tracks given as JSON objects are made by the engine's import, which writes their properties itself.
	FProperty* Bindings = UMovieScene::StaticClass()->FindPropertyByName(TEXT("ObjectBindings"));
	if (TestNotNull(TEXT("the movie scene's bindings"), Bindings))
	{
		const auto Binding = [](const FString& Inline) { return Parsed(FString::Printf(TEXT("[{\"Tracks\": [%s]}]"), *Inline)); };
		const FString Holding = FString::Printf(TEXT("\"Sections\": [{\"_ClassName\": \"MovieSceneCVarSection\", ")
			TEXT("\"ConsoleVariables\": {\"ValuesByCVar\": {\"%s\": \"TeamA\"}}}]}"), *Name);
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		FString Error;
		for (const TCHAR* Class : {TEXT("MovieSceneCVarTrack"), TEXT("MovieSceneFadeTrack")})
		{
			const TSharedPtr<FJsonValue> Made = Binding(FString::Printf(TEXT("{\"_ClassName\": \"%s\", "), Class) + Holding);
			TestFalse(FString::Printf(TEXT("a %s made with a console variable section inside is refused"), Class),
				ApplyJsonValueToProperty(Scene, Bindings, Made, Error));
			TestTrue(TEXT("and says why: ") + Error, Error.Contains(TEXT("console variable track")));
			TestEqual(TEXT("and no binding is left"), AsConst(*Scene).GetBindings().Num(), 0);
		}
		TestTrue(TEXT("positive control: a track made with none inside is not (") + Error + TEXT(")"),
			ApplyJsonValueToProperty(Scene, Bindings, Binding(TEXT("{\"_ClassName\": \"MovieSceneFadeTrack\"}")), Error));
		TestEqual(TEXT("and its binding is made"), AsConst(*Scene).GetBindings().Num(), 1);
	}
	return true;
}
#endif
