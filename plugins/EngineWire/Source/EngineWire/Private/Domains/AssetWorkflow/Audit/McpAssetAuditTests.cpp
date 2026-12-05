// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Audit/McpAssetAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "McpAsp.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetAuditTest, "EngineWire.AssetWorkflow.Audit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A map M uses A, A and B use each other, C refers to a package that is gone and A soft-refers to another, the texture
// T is used by nothing; in the level, actor Cube1 uses A and Cube2 uses D, which nothing else uses.
const TCHAR* const Facts = TEXT(R"ASP(
asset("/Game/M"). asset("/Game/A"). asset("/Game/B"). asset("/Game/C"). asset("/Game/D"). asset("/Game/T").
exists("/Game/M"). exists("/Game/A"). exists("/Game/B"). exists("/Game/C"). exists("/Game/D"). exists("/Game/T").
script("/Script/Engine"). map("/Game/M"). cls("/Game/T","Texture2D").
dep("/Game/M","/Game/A"). dep("/Game/A","/Game/B"). dep("/Game/B","/Game/A"). dep("/Game/A","/Script/Engine").
dep("/Game/C","/Game/Gone"). soft("/Game/A","/Game/SoftGone").
changed("/Game/B"). uses("Cube1","/Game/A"). uses("Cube2","/Game/D").
)ASP");

TSharedPtr<FJsonObject> Audit(const TArray<FString>& Audits, const FString& Custom)
{
    McpAsp::FRequest Request;
    Request.Program = FString(Facts) + McpAssetAudit::Rules(Audits) + Custom;
    const McpAsp::FResult Solved = McpAsp::Solve(Request);
    return Solved.Models.Num() > 0 ? McpAssetAudit::Findings(Solved.Models[0], 100) : MakeShared<FJsonObject>();
}

TArray<FString> Strings(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
    TArray<FString> Out;
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (Object->TryGetArrayField(Field, Values))
    {
        for (const TSharedPtr<FJsonValue>& Value : *Values) Out.Add(Value->AsString());
    }
    Out.Sort();
    return Out;
}
} // namespace

// Known answers for each audit over hand-written facts: the broken hard and soft references (a native package is never
// broken), the one cycle with both its members, the unused packages (not the map, what it reaches, nor what a level
// actor uses), the blast of a change (the packages that refer to it, through the cycle up to the map, and the level
// actor that uses one), a caller's own rule, and the directives a caller's rules may not use.
bool FMcpAssetAuditTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const TSharedPtr<FJsonObject> All = Audit(McpAssetAudit::AuditNames(), TEXT(""));
    TestEqual(TEXT("two broken references"), (int32)All->GetNumberField(TEXT("brokenCount")), 2);
    const TArray<TSharedPtr<FJsonValue>>& Broken = All->GetArrayField(TEXT("broken"));
    bool bHard = false, bSoft = false;
    for (const TSharedPtr<FJsonValue>& Row : Broken)
    {
        bHard |= Row->AsObject()->GetStringField(TEXT("missing")) == TEXT("/Game/Gone") && !Row->AsObject()->GetBoolField(TEXT("soft"));
        bSoft |= Row->AsObject()->GetStringField(TEXT("missing")) == TEXT("/Game/SoftGone") && Row->AsObject()->GetBoolField(TEXT("soft"));
    }
    TestTrue(TEXT("C's hard reference to a package that is gone"), bHard);
    TestTrue(TEXT("A's soft reference to one"), bSoft);
    const TArray<TSharedPtr<FJsonValue>>& Cycles = All->GetArrayField(TEXT("cycles"));
    TestTrue(TEXT("one cycle, A and B"), Cycles.Num() == 1 && Cycles[0]->AsArray().Num() == 2);
    TestEqual(TEXT("unused: C and T"), Strings(All, TEXT("unused")), TArray<FString>{TEXT("/Game/C"), TEXT("/Game/T")});
    const TArray<TSharedPtr<FJsonValue>>& Blast = All->GetArrayField(TEXT("blast"));
    TestTrue(TEXT("one blast set, for B"), Blast.Num() == 1 && Blast[0]->AsObject()->GetStringField(TEXT("changed")) == TEXT("/Game/B"));
    if (Blast.Num() == 1)
    {
        TestEqual(TEXT("B's dependents: A, B itself through the cycle, and the map"), Strings(Blast[0]->AsObject(), TEXT("assets")),
                  TArray<FString>{TEXT("/Game/A"), TEXT("/Game/B"), TEXT("/Game/M")});
        TestEqual(TEXT("and the actor that uses A"), Strings(Blast[0]->AsObject(), TEXT("actors")), TArray<FString>{TEXT("Cube1")});
    }

    const TSharedPtr<FJsonObject> Mine = Audit({TEXT("unused")}, TEXT("orphan_texture(A) :- unused(A), cls(A,\"Texture2D\"). #show orphan_texture/1."));
    const TArray<TSharedPtr<FJsonValue>>& Custom = Mine->GetArrayField(TEXT("custom"));
    TestTrue(TEXT("a caller's rule over an audit: the unused texture"), Custom.Num() == 1 &&
             Custom[0]->AsObject()->GetStringField(TEXT("name")) == TEXT("orphan_texture") &&
             Custom[0]->AsObject()->GetArrayField(TEXT("args"))[0]->AsString() == TEXT("/Game/T"));
    TestFalse(TEXT("#include is refused"), McpAssetAudit::Guard(TEXT("#include \"/etc/passwd\".")).IsEmpty());
    TestFalse(TEXT("#script is refused"), McpAssetAudit::Guard(TEXT("#script (lua) x #end.")).IsEmpty());
    TestTrue(TEXT("plain rules pass"), McpAssetAudit::Guard(TEXT("big(A) :- asset(A).")).IsEmpty());
    TestEqual(TEXT("a string argument unquoted"), McpAsp::Unquote(TEXT("\"a\\\"b\"")), FString(TEXT("a\"b")));
    return true;
}
#endif
