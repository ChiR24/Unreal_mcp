// Copyright (c) 2025 EngineWire Contributors
#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Misc/AutomationTest.h"
#include "NiagaraDataInterfaceCurveBase.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNiagaraCurveTest, "EngineWire.Niagara.CurveKeys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An input that follows a curve takes the curve's keys by its own name, and lists them. One that follows none is told how it gets one,
// a number for one that does is not read by anybody, and keys that do not fit leave the curve as it was. The keys reach the compiled effect.
bool FMcpNiagaraCurveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!McpRequireIsolatedTest(*this)) return false;
#if MCP_HAS_NIAGARA_INPUT_OVERRIDES
	FMcpDaily Daily(*this);
	const FString Read = Daily.Run(TEXT(R"ew(
(let made (manage_effect.create_effect :kind "niagara_system" :name "NS_DAILY" :path "/Game/DAILY"))
(manage_effect.edit_niagara_system :edit "add_emitter" :systemPath "/Game/DAILY/NS_DAILY" :emitterPath "/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain")
(let keys (list (list 0 0) (list 0.25 1) (list 1 0)))
(let plain (try (manage_effect.edit_niagara_system :edit "set_parameter_value" :systemPath "/Game/DAILY/NS_DAILY" :parameterName "SpawnRate.SpawnRate" :parameterValue keys) "refused"))
(let number (try (manage_effect.edit_niagara_system :edit "set_parameter_value" :systemPath "/Game/DAILY/NS_DAILY" :parameterName "ScaleColor.Scale Alpha" :parameterValue 0.5) "refused"))
(manage_effect.edit_niagara_system :edit "set_parameter_value" :systemPath "/Game/DAILY/NS_DAILY" :parameterName "ScaleColor.Scale Alpha" :parameterValue (list (list 0 0.5) (list 1 0.75)))
(let was (manage_effect.get_niagara_info :systemPath "/Game/DAILY/NS_DAILY" :moduleNames (list "ScaleColor")))
(let before (nth was.niagaraInfo.emitters 0))
(manage_effect.edit_niagara_system :edit "set_dynamic_input" :systemPath "/Game/DAILY/NS_DAILY" :inputName "ScaleColor.Scale Alpha" :replaceExisting true :dynamicInputScriptPath "/Niagara/DynamicInputs/ValueFromCurve/FloatFromCurve.FloatFromCurve")
(manage_effect.edit_niagara_system :edit "set_parameter_value" :systemPath "/Game/DAILY/NS_DAILY" :parameterName "ScaleColor.Scale Alpha" :parameterValue keys)
(let wrong (try (manage_effect.edit_niagara_system :edit "set_parameter_value" :systemPath "/Game/DAILY/NS_DAILY" :parameterName "ScaleColor.Scale Alpha" :parameterValue (list (list 0 0 0))) "refused"))
(let info (manage_effect.get_niagara_info :systemPath "/Game/DAILY/NS_DAILY" :moduleNames (list "ScaleColor")))
(let first (nth info.niagaraInfo.emitters 0))
(return (list plain number wrong (+ "" before.moduleInputs) (+ "" first.moduleInputs)))
)ew"), {TEXT("manage_effect.edit_niagara_system")});
	UNiagaraSystem* const System = Daily.Asset<UNiagaraSystem>(TEXT("NS_"));
	if (Daily.bOff || !TestNotNull(TEXT("an effect"), System))
	{
		return Daily.bOff;
	}
	TestTrue(TEXT("refused where nothing follows a curve, for a number, and where a key does not fit; the template's curve and one just given, as they were set: ") + Read,
		Read.StartsWith(TEXT("refused refused refused ")) && Read.Contains(TEXT("\"curve\":[[0,0.5],[1,0.75]]")) && Read.Contains(TEXT("\"curve\":[[0,0],[0.25,1],[1,0]]")));
	System->WaitForCompilationComplete(true, false);
	bool bCompiled = false;
	for (UNiagaraScript* Script : McpNiagaraAuthoringHandlers::GatherModuleInputScripts(System))
	{
		for (const FNiagaraScriptDataInterfaceInfo& Each : Script ? Script->GetCachedDefaultDataInterfaces() : TArray<FNiagaraScriptDataInterfaceInfo>())
		{
			TArray<UNiagaraDataInterfaceCurveBase::FCurveData> Parts;
			if (UNiagaraDataInterfaceCurveBase* const Curve = Cast<UNiagaraDataInterfaceCurveBase>(Each.DataInterface))
			{
				Curve->GetCurveData(Parts);
			}
			bCompiled |= Parts.Num() == 1 && Parts[0].Curve->GetNumKeys() == 3 && Parts[0].Curve->Eval(0.25f) == 1.0f && Parts[0].Curve->Eval(1.0f) == 0.0f;
		}
	}
	TestTrue(TEXT("which the compiled effect has"), bCompiled);
#else
	AddInfo(TEXT("A module input gets a curve of its own through functions the engine exports from UE 5.3 on."));
#endif
	return true;
}
#endif
