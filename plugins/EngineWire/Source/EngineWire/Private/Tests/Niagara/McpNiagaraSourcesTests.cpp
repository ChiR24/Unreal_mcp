#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Testing/McpIsolatedTest.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNiagaraSourcesTest, "EngineWire.Niagara.ModuleSources",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNiagaraSourcesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
#if MCP_HAS_NIAGARA_STACK_GRAPH_UTILITIES
    using namespace McpNiagaraAuthoringHandlers;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew(
(manage_effect.create_effect :kind "niagara_system" :name "NS_DAILY" :path "/Game/DAILY")
(manage_effect.edit_niagara_system :edit "add_emitter" :systemPath "/Game/DAILY/NS_DAILY" :emitterName "Probe" :emitterPath "/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain")
)ew"));
    if (Daily.bOff) return true;
    // An aborted script must not undo the creation of a saved module, nor leave a call to it in the system.
    Daily.bStops = true;
    const TCHAR* Add = TEXT(R"ew((manage_effect.add_niagara_module :moduleKind "module" :systemPath "/Game/DAILY/NS_DAILY" :emitterName "Probe" :scriptType "Update" :modulePath "/Game/DAILY/NM_DAILY" :save false))ew");
    const TCHAR* Stop = TEXT("\n(control_actor.get_transform :actorName \"DAILY_None\")");
    const FString Make = TEXT(R"ew((manage_effect.create_niagara_hlsl_module :name "NM_DAILY" :path "/Game/DAILY" :hlsl "Map.Particles.Velocity += float3(0, 0, 1) * Map.Engine.DeltaTime;"))ew");
    Daily.Run(*(Make + Stop));
    if (!TestEqual(TEXT("the script stopped after creation"), Daily.ErrorCode, FString(TEXT("ACTOR_NOT_FOUND")))) return false;
    UNiagaraSystem* System = Daily.Asset<UNiagaraSystem>(TEXT("NS_"));
    UNiagaraScript* Module = Daily.Asset<UNiagaraScript>(TEXT("NM_"));
    if (!TestTrue(TEXT("both assets have their source graphs"), HasSystemSources(System) && HasScriptSource(Module))) return false;
    UNiagaraScriptSource* EmitterSource = GetEmitterScriptSource(FindEmitterHandle(System, TEXT("Probe")));
    if (!TestNotNull(TEXT("the target emitter has a graph"), EmitterSource)) return false;
    UNiagaraGraph* Graph = EmitterSource->NodeGraph;
    const int32 Before = Graph->Nodes.Num();
    const bool bWasDirty = System->GetPackage()->IsDirty();
    const TStrongObjectPtr<UNiagaraScriptSourceBase> Source(Module->GetLatestSource());
    Module->SetLatestSource(nullptr);
    Daily.Run(Add);
    Module->SetLatestSource(Source.Get());
    TestEqual(TEXT("no source: refused before compiling even with save false"), Daily.ErrorCode, FString(TEXT("NIAGARA_GRAPH_MISSING")));
    TestEqual(TEXT("no node inserted on refusal"), Graph->Nodes.Num(), Before);
    TestEqual(TEXT("no dirty change on refusal"), System->GetPackage()->IsDirty(), bWasDirty);

    Daily.Run(*(FString(Add) + Stop));
    TestEqual(TEXT("the valid insert ran before the stop"), Daily.ErrorCode, FString(TEXT("ACTOR_NOT_FOUND")));
    TestEqual(TEXT("the insertion was undone"), Graph->Nodes.Num(), Before);
    Daily.bStops = false;
    Daily.Run(Add);
    TestTrue(TEXT("the same module can be inserted again"), Graph->Nodes.Num() > Before && HasSystemSources(System));
    Module->SetLatestSource(nullptr);
    const bool bMissingWasCaught = !HasSystemSources(System);
    Module->SetLatestSource(Source.Get());
    TestTrue(TEXT("a missing source in an existing call also blocks compilation"), bMissingWasCaught && HasSystemSources(System));
#else
    AddInfo(TEXT("Adding a stack module requires UE 5.1 or later."));
#endif
    return true;
}
#endif
