// Copyright (c) 2025 EngineWire Contributors
//
// A compiler's own Play test (McpPlayTests.h): what a compiler's model says must hold in the running game, kept as a
// test of the open level when its call asks (keepPlayTest). A compiler proves its output in the editor (its audit);
// the kept test is the same output judged later in Play, at every sample, so a later change that breaks it there (a
// Blueprint edited, a variable reset, a timer no longer started) fails as any regression test does, and runs as
// Automation test EngineWire.Generated.<id>.

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Foundation/Solvers/Pratt/McpPrattLex.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"

namespace McpPlayTests
{
TArray<FString> Subjects(UWorld& World, const UClass& Class)
{
    TArray<FString> Out;
    for (TActorIterator<AActor> It(&World, const_cast<UClass*>(&Class)); It; ++It)
    {
        Out.Add(It->GetActorLabel());
    }
    // The pawn the level's game mode gives the player, when it is of the class: judged as "player" in the running game.
    const AWorldSettings* Settings = World.GetWorldSettings();
    const UClass* Mode = Settings && Settings->DefaultGameMode ? Settings->DefaultGameMode.Get() : nullptr;
    const AGameModeBase* Defaults = Mode ? Mode->GetDefaultObject<AGameModeBase>() : nullptr;
    if (Defaults && Defaults->DefaultPawnClass && Defaults->DefaultPawnClass->IsChildOf(&Class))
    {
        Out.Add(TEXT("player"));
    }
    return Out;
}

FString AssertionName(const FString& Label)
{
    // every word the parser reads as a keyword (any case), wherever it may stand, is quoted
    static const TCHAR* const Keywords[] = {TEXT("not"), TEXT("inPlay"), TEXT("noWarnings"), TEXT("logged"), TEXT("and"), TEXT("or"),
                                            TEXT("in"), TEXT("within"), TEXT("at"), TEXT("during"), TEXT("eventually")};
    const bool bKeyword = Algo::AnyOf(Keywords, [&Label](const TCHAR* Word) { return Label.Equals(Word, ESearchCase::IgnoreCase); });
    const bool bPlain = !Label.IsEmpty() && !bKeyword && McpPratt::Detail::IsNameChar(Label[0], true) &&
        Algo::AllOf(Label, [](TCHAR Ch) { return McpPratt::Detail::IsNameChar(Ch, false); });
    // the lexer reads a backslash as taking the next character as it is
    return bPlain ? Label : FString::Printf(TEXT("\"%s\""), *Label.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\"")));
}

TSharedPtr<FJsonObject> KeepCompiled(const TSharedPtr<FJsonObject>& Payload, const FString& Capability, const TArray<FString>& Expect,
                                     const TArray<FSpawn>& Spawns, double HoldSeconds, FString& OutError, const TArray<FPress>& Inputs)
{
    if (!GetJsonBoolField(Payload, TEXT("keepPlayTest"), false))
    {
        return nullptr;
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    if (Expect.Num() == 0)
    {
        Out->SetBoolField(TEXT("kept"), false);
        Out->SetStringField(TEXT("why"), TEXT("the compiled output states nothing to judge in the running game here"));
        return Out;
    }
    for (const FString& Assertion : Expect)
    {
        TSharedPtr<McpPratt::FNode> Root;
        if (!McpPratt::Parse(Assertion, Root, OutError))
        {
            OutError = FString::Printf(TEXT("the compiler stated '%s', which does not parse: %s"), *Assertion, *OutError);
            return nullptr;
        }
    }
    const FString Level = OpenLevel();
    const FString NotKeepable = WhyNotKeepable(Level);
    if (!NotKeepable.IsEmpty())
    {
        Out->SetBoolField(TEXT("kept"), false);
        Out->SetStringField(TEXT("why"), NotKeepable);
        return Out;
    }
    const TSharedPtr<FJsonObject> Origin = MakeShared<FJsonObject>();
    Origin->SetStringField(TEXT("capability"), Capability);
    Origin->SetStringField(TEXT("createdAt"), FDateTime::UtcNow().ToIso8601());
    Origin->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
    FSpec Spec = FromCall(Level, Expect, {}, {}, Origin);
    Spec.Spawns = Spawns;
    Spec.Inputs = Inputs;
    AssignId(Spec); // two compiles stating the same that bring different actors, or press differently, keep two tests
    // A test that presses judges what the press does frame by frame: a sample every game frame.
    Spec.HoldSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), HoldSeconds), 0.5, 60.0);
    FString Path;
    if (!Save(Spec, Path, OutError))
    {
        return nullptr;
    }
    Out->SetBoolField(TEXT("kept"), true);
    Out->SetStringField(TEXT("id"), Spec.Id);
    Out->SetStringField(TEXT("path"), Path);
    Out->SetStringField(TEXT("level"), Level);
    Out->SetStringField(TEXT("automationTest"), TEXT("EngineWire.Generated.") + Spec.Id);
    Out->SetNumberField(TEXT("holdSeconds"), Spec.HoldSeconds);
    Out->SetArrayField(TEXT("expect"), McpHandlerUtils::ToJsonStringArray(Spec.Expect));
    if (Spawns.Num() > 0)
    {
        Out->SetArrayField(TEXT("spawn"), SpawnsToJson(Spawns));
    }
    if (Inputs.Num() > 0)
    {
        Out->SetArrayField(TEXT("input"), InputsToJson(Inputs));
    }
    return Out;
}

void KeepCompiledInto(FJsonObject& Report, const TSharedPtr<FJsonObject>& Payload, const FString& Capability, const TArray<FString>& Expect,
                      double HoldSeconds, const TArray<FSpawn>& Spawns, const TArray<FPress>& Inputs)
{
    FString Why;
    if (const TSharedPtr<FJsonObject> Kept = KeepCompiled(Payload, Capability, Expect, Spawns, HoldSeconds, Why, Inputs))
    {
        Report.SetObjectField(TEXT("playTest"), Kept);
    }
    else if (!Why.IsEmpty())
    {
        Report.SetStringField(TEXT("playTestError"), Why);
    }
}
} // namespace McpPlayTests
