// Copyright (c) 2025 EngineWire Contributors

#include "Domains/MetaHuman/Audit/McpMetaHumanAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaHumanAuditTest, "EngineWire.MetaHuman.Audit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
int32 Count(const TArray<McpMetaHumanAudit::FIssue>& Issues, const TCHAR* Kind)
{
    return Issues.FilterByPredicate([Kind](const McpMetaHumanAudit::FIssue& Issue) { return Issue.Kind == Kind; }).Num();
}

McpMetaHumanAudit::FMesh Mesh(const TCHAR* Component, std::initializer_list<McpMetaHumanAudit::FLod> Lods)
{
    McpMetaHumanAudit::FMesh Out;
    Out.Component = Component;
    Out.Mesh = FString(Component) + TEXT("_Mesh");
    Out.Lods = Lods;
    return Out;
}
} // namespace

bool FMcpMetaHumanAuditTest::RunTest(const FString&)
{
    using namespace McpMetaHumanAudit;
    // A sound character: falling screen sizes and triangles, a face with DNA and its post-process graph, the
    // parts kept together by LOD Sync, the groom bound to the face it rides.
    FCharacter Sound;
    Sound.Meshes.Add(Mesh(TEXT("Body"), {{1.0, 50000, 8, 0}, {0.5, 20000, 4, 0}}));
    FMesh Face = Mesh(TEXT("Face"), {{1.0, 80000, 8, 0}, {0.5, 30000, 4, 0}, {0.25, 8000, 2, 0}});
    Face.bFace = Face.bDna = Face.bPostProcess = true;
    Sound.Meshes.Add(Face);
    Sound.bLodSync = true;
    Sound.Grooms.Add({TEXT("Hair"), TEXT("Groom_Hair"), true, TEXT("Groom_Hair"), TEXT("Face_Mesh"), TEXT("Face_Mesh")});
    TestEqual(TEXT("sound character"), Audit(Sound).Num(), 0);

    // Everything wrong once.
    FCharacter Broken;
    Broken.Meshes.Add(Mesh(TEXT("Body"), {{1.0, 50000, 12, 0}, {1.0, 60000, 4, 37}}));
    FMesh BareFace = Mesh(TEXT("Face"), {{1.0, 80000, 8, 0}});
    BareFace.bFace = true;
    Broken.Meshes.Add(BareFace);
    Broken.Grooms.Add({TEXT("Empty"), TEXT(""), false, TEXT(""), TEXT(""), TEXT("Face_Mesh")});
    Broken.Grooms.Add({TEXT("Loose"), TEXT("Groom_Beard"), false, TEXT(""), TEXT(""), TEXT("Face_Mesh")});
    Broken.Grooms.Add({TEXT("Swapped"), TEXT("Groom_Brows"), true, TEXT("Groom_Lashes"), TEXT("Body_Mesh"), TEXT("Face_Mesh")});
    Broken.Grooms.Add({TEXT("Free"), TEXT("Groom_Prop"), false, TEXT(""), TEXT(""), TEXT("")});
    const TArray<FIssue> Issues = Audit(Broken);
    TestEqual(TEXT("face without DNA"), Count(Issues, TEXT("face_without_dna")), 1);
    TestEqual(TEXT("face without post process"), Count(Issues, TEXT("face_without_post_process")), 1);
    TestEqual(TEXT("screen size not falling"), Count(Issues, TEXT("lod_screen_size_order")), 1);
    TestEqual(TEXT("triangles grow"), Count(Issues, TEXT("lod_triangles_grow")), 1);
    TestEqual(TEXT("unweighted"), Count(Issues, TEXT("unweighted_vertices")), 1);
    TestEqual(TEXT("many influences"), Count(Issues, TEXT("many_influences")), 1);
    TestEqual(TEXT("not synced"), Count(Issues, TEXT("lods_not_synced")), 1);
    TestEqual(TEXT("no groom"), Count(Issues, TEXT("groom_no_asset")), 1);
    TestEqual(TEXT("unbound"), Count(Issues, TEXT("groom_unbound")), 1);
    TestEqual(TEXT("wrong groom"), Count(Issues, TEXT("groom_binding_wrong_groom")), 1);
    TestEqual(TEXT("wrong mesh"), Count(Issues, TEXT("groom_binding_wrong_mesh")), 1);
    TestEqual(TEXT("eleven issues, a free groom is fine"), Issues.Num(), 11);
    const FIssue* Influences = Issues.FindByPredicate([](const FIssue& I) { return I.Kind == TEXT("many_influences"); });
    TestTrue(TEXT("influences are a note"), Influences && !Influences->bDefect);
    return true;
}
#endif
