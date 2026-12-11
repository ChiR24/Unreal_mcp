// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for what supports a claim: a reference each object already held is no write of it, however the
// objects' references differ; and the choice that set a claim's exceptions apart stays in its domain whatever other
// choices outrank it.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"
#include "Domains/Debug/WriteContracts/Tests/McpWriteMineRuleHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteKeptReferenceTest, "EngineWire.Debug.WriteContracts.KeptReference",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteKeptReferenceTest::RunTest(const FString& Parameters)
{
    using namespace McpWriteContracts;
    using namespace McpWriteContracts::RuleTests;
    (void)Parameters;
    // Ten calls on ten placed meshes, each with a mesh of its own: kept as it was, or set by the call.
    const auto Meshes = [](bool bMoved) {
        TArray<FStoredSample> Out;
        for (int32 I = 0; I < 10; ++I)
        {
            FStoredSample& Sample = Out.AddDefaulted_GetRef();
            Sample.Run = FString::Printf(TEXT("run%d"), I % 2);
            Sample.Signature = 700 + I;
            Sample.NamedSignature = Sample.Signature;
            Sample.Vars.Add(TEXT("in.name"), RuleStr(FString::Printf(TEXT("Rock%d"), I)));
            Sample.Vars.Add(TEXT("in.scale"), RuleNum(1 + I));
            Sample.Vars.Add(TEXT("@in.name/@exists"), RuleFlag(true));
            FStoredObject& Rock = Sample.Objects.AddDefaulted_GetRef();
            Rock.Key = TEXT("@in.name");
            Rock.Path = FString::Printf(TEXT("/Game/Maps/L.L:PersistentLevel.Rock%d"), I);
            Rock.bHasPre = true;
            Rock.bPreAll = true;
            const FString Mesh = FString::Printf(TEXT("/Game/Meshes/SM_Rock%d.SM_Rock%d"), I, I);
            Rock.Pre.Add(TEXT("StaticMesh"), RuleStr(bMoved ? FString(TEXT("/Game/Meshes/SM_Old.SM_Old")) : Mesh));
            Rock.Set.Add(TEXT("StaticMesh"), RuleStr(Mesh));
        }
        return Out;
    };
    for (const bool bMoved : {false, true})
    {
        const TArray<FStoredSample> Samples = Meshes(bMoved);
        TArray<FContract> Mined;
        MineScope(FString(), RulePointers(Samples), 0.01, Mined);
        TestEqual(bMoved ? TEXT("references the calls set: the write's") : TEXT("references each mesh kept: none of the write's"),
                  RuleHas(Mined, TEXT("nonNull"), TEXT("@in.name/StaticMesh")), bMoved);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteApartDomainTest, "EngineWire.Debug.WriteContracts.ApartDomain",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteApartDomainTest::RunTest(const FString& Parameters)
{
    using namespace McpWriteContracts;
    using namespace McpWriteContracts::RuleTests;
    (void)Parameters;
    // Lights asked for as movable read Movable; the few asked for as static read Static, outside the claim.
    TArray<FStoredSample> Samples;
    for (int32 I = 0; I < 9; ++I)
    {
        const bool bStatic = I % 3 == 2;
        FStoredSample& Sample = Samples.AddDefaulted_GetRef();
        Sample.Vars.Add(TEXT("in.name"), RuleStr(FString::Printf(TEXT("Light%d"), I)));
        Sample.Vars.Add(TEXT("in.mode"), RuleStr(bStatic ? TEXT("static") : TEXT("movable")));
        Sample.Vars.Add(TEXT("out.mobility"), RuleStr(bStatic ? TEXT("Static") : TEXT("Movable")));
        Sample.SentValue = SentOf(Sample.Vars);
        Sample.RepliedValue = RepliedOf(Sample.Vars);
    }
    FFlat Exception = Samples[2].Vars;
    Exception.Add(SentVar, Samples[2].SentValue);
    Exception.Add(RepliedVar, Samples[2].RepliedValue);
    FContract Movable;
    Movable.Kind = TEXT("const");
    Movable.Var = TEXT("out.mobility");
    Movable.Value = RuleStr(TEXT("Movable"));
    Mining::AssignDomain(TArray<FString>(), RulePointers(Samples), Movable);
    TestTrue(TEXT("with no categorical field ranked in, the exception is judged"), Holds(Movable, Exception) == EHolds::No);
    Movable.Apart = TEXT("in.mode");
    Mining::AssignDomain(TArray<FString>(), RulePointers(Samples), Movable);
    TestTrue(TEXT("the choice that set it apart stays in the domain"), Holds(Movable, Exception) == EHolds::NotApplicable);
    FFlat Held = Samples[0].Vars;
    Held.Add(SentVar, Samples[0].SentValue);
    Held.Add(RepliedVar, Samples[0].RepliedValue);
    TestTrue(TEXT("and a call inside it is still judged"), Holds(Movable, Held) == EHolds::Yes);
    return true;
}

#endif
