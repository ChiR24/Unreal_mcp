// McpMetaSoundInputTests.cpp: a graph input whose default does not fit its type is refused before it is made, and one that
// fits is read back. A batch made the input with the type's own default and answered success. A value set on an input a wire
// feeds says that it is not what plays.
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND_V2
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundInputTest, "EngineWire.AudioAuthoring.MetaSoundInput",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundInputTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpAudioAuthoring;
	const FString Name = TEXT("MS_InputTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Package = CreatePackage(*(TEXT("/Temp/") + Name));
	UMetaSoundSource* Sound = NewObject<UMetaSoundSource>(Package, *Name, RF_Public | RF_Transient);
	ON_SCOPE_EXIT { Sound->MarkAsGarbage(); Package->MarkAsGarbage(); };
	const TScriptInterface<IMetaSoundDocumentInterface> Document(Sound);
	FMetaSoundFrontendDocumentBuilder(Document).InitDocument();

	// The reply of a batch of this one step, and the MetaSound's inputs as get_metasound_graph lists them.
	const auto Run = [Sound](const FString& Steps)
	{
		TSharedPtr<FJsonObject> Params;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(
			TEXT(R"({"assetPath": "%s", "save": false, "operations": [%s]})"), *Sound->GetPathName(), *Steps)), Params);
		return HandleMetaSoundBatchAction(TEXT("build_metasound"), Params, MakeShared<FJsonObject>());
	};
	const auto Add = [&Run](const TCHAR* Input) { return Run(FString::Printf(TEXT(R"({"edit": "add_input", %s})"), Input)); };
	const auto Inputs = [Sound]
	{
		const TSharedRef<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetStringField(TEXT("assetPath"), Sound->GetPathName());
		return HandleMetaSoundGraphReadAction(TEXT("get_metasound_graph"), Params, MakeShared<FJsonObject>())->GetArrayField(TEXT("graphInputs"));
	};

	const int32 Before = Inputs().Num();
	const TSharedPtr<FJsonObject> Misfit = Add(TEXT(R"("inputName": "Length", "inputType": "Time", "defaultValue": [1, 2])"));
	TestTrue(TEXT("a list for a single Time is refused, by the input's name"), !Misfit->GetBoolField(TEXT("success")) && Misfit->GetStringField(TEXT("error")).Contains(TEXT("'Length'")));
	const TSharedPtr<FJsonObject> Unknown = Add(TEXT(R"("inputName": "Odd", "inputType": "Flot", "defaultValue": 1)"));
	TestTrue(TEXT("a type there is none of is refused, by its name"), !Unknown->GetBoolField(TEXT("success")) && Unknown->GetStringField(TEXT("error")).Contains(TEXT("'Flot'")));
	TestEqual(TEXT("neither made an input"), Inputs().Num(), Before);

	TestTrue(TEXT("a default that fits is taken"), Add(TEXT(R"("inputName": "Length", "inputType": "Time", "defaultValue": 1.25)"))->GetBoolField(TEXT("success")));
	const TArray<TSharedPtr<FJsonValue>> After = Inputs();
	FString Default;
	const bool bRead = After.Num() == Before + 1 && After.Last()->AsObject()->TryGetStringField(TEXT("defaultValue"), Default);
	TestTrue(FString::Printf(TEXT("and read back (%s)"), *Default), bRead && FCString::Atof(*Default) == 1.25f);

	const TSharedPtr<FJsonObject> Wired = Run(TEXT(R"({"edit": "add_node", "id": "pitch", "nodeType": "multiply"}, {"edit": "add_node", "id": "osc", "nodeType": "sine"},
		{"edit": "set_default", "nodeId": "$osc", "inputName": "Frequency", "defaultValue": 220},
		{"edit": "connect", "from": "$pitch.Out", "to": "$osc.Frequency"},
		{"edit": "set_default", "nodeId": "$osc", "inputName": "Frequency", "defaultValue": 440})"));
	const TArray<TSharedPtr<FJsonValue>>* Warnings = nullptr;
	const FString Why = Wired->HasTypedField<EJson::String>(TEXT("error")) ? Wired->GetStringField(TEXT("error")) : FString();
	TestTrue(FString::Printf(TEXT("a wired input still takes a value %s"), *Why), Wired->GetBoolField(TEXT("success")));
	TestTrue(TEXT("and only the step after the wire says that it is not what plays"), Wired->TryGetArrayField(TEXT("warnings"), Warnings)
		&& Warnings->Num() == 1 && (*Warnings)[0]->AsString().StartsWith(TEXT("operations[4]")));
	return true;
}
#endif
