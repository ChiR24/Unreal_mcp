// What lets run_script ask for consent only when destructive names a step: the gate, which asks by the payload, and the
// handler, which reads the list, never disagree on whether one was sent; and a script that lists nothing gets past the
// check with no capability that asks for consent, by itself or through a parameter, under any name it answers to. A list
// no step needs is said to be one, so that the next run asks nobody.

#include "Domains/Scripts/McpScript.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptConsentTest, "EngineWire.Scripts.Consent",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpScriptConsentTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScript;
    const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
    if (!TestTrue(TEXT("capability store is ready"), Store.IsReady()))
    {
        return false;
    }

    // Every shape a payload can send the list in, and whether the gate asks for it.
    struct FShape
    {
        const TCHAR* Json;
        bool bAsks;
    };
    const FShape Shapes[] = {
        {TEXT(R"({})"), false},
        {TEXT(R"({"destructive":null})"), false},
        {TEXT(R"({"destructive":false})"), false},
        {TEXT(R"({"destructive":[]})"), false},
        {TEXT(R"({"destructive":{}})"), false},
        {TEXT(R"({"destructive":["control_actor.delete"]})"), true},
        {TEXT(R"({"destructive":[null,"control_actor.delete"]})"), true},
        {TEXT(R"({"destructive":["no.such_capability"]})"), true},
        {TEXT(R"({"destructive":[""]})"), true},
        {TEXT(R"({"destructive":"control_actor.delete"})"), true},
        {TEXT(R"({"destructive":true})"), true},
    };
    for (const FShape& Shape : Shapes)
    {
        FMcpPrequeueRequest Request;
        Request.CapabilityId = TEXT("system_control.run_script");
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Shape.Json)), Request.Payload);
        const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(Request);
        TestEqual(FString::Printf(TEXT("%s asks"), Shape.Json), Demand.ConsentMode, FString(Shape.bAsks ? TEXT("elevated") : TEXT("none")));
        TestTrue(FString::Printf(TEXT("%s still needs the destructive scope"), Shape.Json), Demand.RequiredScope == EMcpCapabilityScope::Destructive);
        TSet<FString> Allowed;
        FString Error;
        ReadAllowed(Request.Payload, Allowed, Error);
        TestTrue(FString::Printf(TEXT("%s lists nothing the gate did not ask for"), Shape.Json), Shape.bAsks || Allowed.Num() == 0);
    }

    // One call of Name, with Param sent when there is one, in a script that lists nothing: what the check says of it.
    const auto CodeOf = [](const FString& Name, const FString& Param)
    {
        TArray<McpGraphCode::FSExpr> Forms;
        FString Error;
        FString Code = TEXT("PARSE");
        const FString Text = Param.IsEmpty() ? FString::Printf(TEXT("(%s)"), *Name) : FString::Printf(TEXT("(%s :%s true)"), *Name, *Param);
        return McpGraphCode::ParseSExpr(Text, Forms, Error) && Check(Forms, TSet<FString>(), Error, Code) ? FString(TEXT("ok")) : Code;
    };
    int32 Asking = 0;
    for (const FMcpCapabilityRecord& Record : Store.GetRecords())
    {
        if (!Record.Policy.IsValid())
        {
            continue;
        }
        TArray<FString> Params; // empty: it asks whatever it is sent
        FString Own;
        const TSharedPtr<FJsonObject>* RaisedBy = nullptr;
        if (Record.Policy->TryGetStringField(TEXT("consent"), Own) && Own != TEXT("none"))
        {
            Params.Add(FString());
        }
        else if (Record.Policy->TryGetObjectField(TEXT("consentRaisedBy"), RaisedBy) && RaisedBy)
        {
            for (const auto& Pair : (*RaisedBy)->Values)
            {
                Params.Add(FString(*Pair.Key)); // keyed by FString before 5.8, a shared string from 5.8
            }
        }
        TArray<FString> Names = Record.Aliases;
        Names.Add(Record.Id);
        for (const FMcpLegacyPair& Pair : Record.LegacyPairs)
        {
            Names.Add(Pair.Tool + TEXT(".") + Pair.Action);
        }
        for (const FString& Param : Params)
        {
            ++Asking;
            TestTrue(FString::Printf(TEXT("%s is refused by its id"), *Record.Id),
                     CodeOf(Record.Id, Param) == TEXT("CONSENT_NOT_LISTED") || CodeOf(Record.Id, Param) == TEXT("SCRIPT_STEP_REFUSED"));
            for (const FString& Name : Names)
            {
                // An alias two capabilities share names none, so a script cannot call by it at all.
                const FString Code = CodeOf(Name, Param);
                if (Code != TEXT("CONSENT_NOT_LISTED") && Code != TEXT("SCRIPT_STEP_REFUSED") && Code != TEXT("UNKNOWN_CAPABILITY"))
                {
                    AddError(FString::Printf(TEXT("%s, called as %s%s, gets past a script that lists nothing: %s"), *Record.Id, *Name,
                                             Param.IsEmpty() ? TEXT("") : *(TEXT(" with ") + Param), *Code));
                }
            }
        }
    }
    TestTrue(FString::Printf(TEXT("the catalogue holds capabilities that ask (%d)"), Asking), Asking > 50);
    TestEqual(TEXT("control: one that asks for nothing passes"), CodeOf(TEXT("control_actor.list"), FString()), FString(TEXT("ok")));

    UEngineWireSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    const FString Id = TEXT("script-consent-test");
    FMcpCapabilityPrincipal Owner;
    Owner.Identity = TEXT("test:script-consent");
    Owner.Scopes = {EMcpCapabilityScope::Admin};
    Owner.bAuthenticated = true;
    McpPrequeueGate::RememberRequestPrincipal(Id, Owner);
    ON_SCOPE_EXIT { McpPrequeueGate::ForgetRequestPrincipal(Id); };
    const auto Run = [&](const TCHAR* Script, const TCHAR* Listed)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("subAction"), TEXT("run_script"));
        Payload->SetStringField(TEXT("script"), Script);
        Payload->SetArrayField(TEXT("destructive"), {MakeShared<FJsonValueString>(Listed)});
        const auto Handle = [&] { Subsystem->RunHandlerInProcess(Id, TEXT("system_control"), Payload, nullptr); };
        return McpCaptureResponse(Id, [&] { Subsystem->IsProcessingAutomationRequest() ? Handle() : Subsystem->RunLatentReply(Id, TEXT("system_control run_script"), Handle); }, false);
    };
    const FMcpCapturedResponse Needless = Run(TEXT("(control_actor.list :limit 1)"), TEXT("asset.nanite_rebuild_mesh"));
    if (Needless.ErrorCode == TEXT("SCRIPT_UNAVAILABLE"))
    {
        AddWarning(TEXT("The hint is not run: a script needs the native MCP gateway, which is off in this editor (bEnableNativeMCP)."));
        return true;
    }
    const auto Hinted = [](const FMcpCapturedResponse& Reply) { return Reply.Result.IsValid() && Reply.Result->HasField(TEXT("hint")); };
    TestTrue(FString::Printf(TEXT("a list no step needs is said to be one (%s)"), *Needless.Message), Needless.bSuccess && Hinted(Needless));
    const FMcpCapturedResponse Branch = Run(TEXT("(if false (control_actor.delete :actorName \"McpNoSuchActor\"))"), TEXT("control_actor.delete"));
    TestTrue(FString::Printf(TEXT("one that a branch not taken needs is not (%s)"), *Branch.Message), Branch.bSuccess && !Hinted(Branch));
    return true;
}
#endif
