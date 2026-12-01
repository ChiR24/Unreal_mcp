// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for relations between two objects a call names (McpWriteMineRelations.cpp, Carries): a mesh converted
// from an actor holds the actor's material, whichever material that was, and a mesh that comes out with the engine's
// grid material instead breaks it. A path shape that restates only the asset its object lives in is not kept.

#include "Domains/Debug/WriteContracts/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
using namespace McpWriteContracts;

FStoredObject& Bound(FStoredSample& Sample, const TCHAR* Key, const FString& Path)
{
    FStoredObject& Object = Sample.Objects.AddDefaulted_GetRef();
    Object.Key = Key;
    Object.Path = Path;
    Object.PathValue = MakeShared<FJsonValueString>(Path);
    Sample.Vars.Add(FString(Key) + TEXT("/@exists"), MakeShared<FJsonValueBoolean>(true));
    return Object;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteCarryTest, "EngineWire.Debug.WriteContracts.Carry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteCarryTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TArray<FStoredSample> Samples;
    for (int32 I = 0; I < 8; ++I)
    {
        FStoredSample& Sample = Samples.AddDefaulted_GetRef();
        const FString Material = FString::Printf(TEXT("/Game/M/M_%d.M_%d"), I % 4, I % 4);
        Sample.Vars.Add(TEXT("in.actorName"), MakeShared<FJsonValueString>(FString::Printf(TEXT("Crate%d"), I)));
        Sample.Vars.Add(TEXT("in.outputPath"), MakeShared<FJsonValueString>(FString::Printf(TEXT("/Game/G/SM_%d"), I)));
        Sample.Signature = 900 + I;
        Bound(Sample, TEXT("@in.actorName"), FString::Printf(TEXT("/Game/Map.Map:PersistentLevel.Crate%d"), I))
            .Set.Add(TEXT("Mesh.OverrideMaterials[0]"), MakeShared<FJsonValueString>(Material));
        FStoredObject& Mesh = Bound(Sample, TEXT("@in.outputPath"), FString::Printf(TEXT("/Game/G/SM_%d.SM_%d"), I, I));
        Mesh.Set.Add(TEXT("StaticMaterials[0].MaterialInterface"), MakeShared<FJsonValueString>(Material));
        Mesh.Set.Add(TEXT("Owner"), MakeShared<FJsonValueString>(FString::Printf(TEXT("/Game/G/SM_%d.SM_%d:Fixture.Card1"), I, I)));
    }
    TArray<const FStoredSample*> Pointers;
    for (const FStoredSample& Sample : Samples) Pointers.Add(&Sample);
    TArray<FContract> Mined;
    MineScope(FString(), Pointers, 0.01, Mined);
    const FContract* Carry = Mined.FindByPredicate([](const FContract& C) {
        return C.Kind == TEXT("equal") && C.Var == TEXT("@in.outputPath/StaticMaterials[0].MaterialInterface"); });
    TestTrue(TEXT("the mesh holds the actor's material"), Carry && Carry->Other == TEXT("@in.actorName/Mesh.OverrideMaterials[0]"));
    TestFalse(TEXT("a fixed neighbour name inside the asset is no shape"), Mined.ContainsByPredicate([](const FContract& C) {
        return C.Kind == TEXT("shape") && C.Var == TEXT("@in.outputPath/Owner"); }));
    TestFalse(TEXT("across two packages the mesh's material is no alias of the actor's"),
              Mining::Aliases(Pointers).Contains(TEXT("@in.outputPath/StaticMaterials[0].MaterialInterface")));
    if (Carry)
    {
        FFlat Call;
        Call.Add(TEXT("@in.outputPath/@exists"), MakeShared<FJsonValueBoolean>(true));
        Call.Add(TEXT("@in.actorName/@exists"), MakeShared<FJsonValueBoolean>(true));
        Call.Add(TEXT("@in.actorName/Mesh.OverrideMaterials[0]"), MakeShared<FJsonValueString>(TEXT("/Game/M/M_9.M_9")));
        Call.Add(TEXT("@in.outputPath/StaticMaterials[0].MaterialInterface"),
                 MakeShared<FJsonValueString>(TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial")));
        TestTrue(TEXT("a mesh that lost the material breaks it"), Holds(*Carry, Call) == EHolds::No);
    }
    return true;
}
#endif
