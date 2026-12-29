// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Play/Tests/McpPlayTests.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayTestsFromCallTest, "EngineWire.Play.GeneratedTests.FromCall",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a call's statement becomes: expectations kept, noWarnings and unparsable text dropped with why, requirements
// kept only when they still held after the call, the same statement (in any order) naming the same test and what a
// test brings or presses naming another; a result reports what was left out; a level never saved keeps no test.
bool FMcpPlayTestsFromCallTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Level = TEXT("/Game/Maps/Arena");
    const TArray<FString> Expect = {TEXT("Lamp on Table"), TEXT("noWarnings"), TEXT("Lamp on"), TEXT("Door exists")};
    const TArray<FString> Require = {TEXT("Table exists"), TEXT("not Lamp exists"), TEXT("Ghost.location.z > 0")};
    const TArray<FString> Verdicts = {TEXT("ok"), TEXT("failed"), TEXT("unknown")};
    const McpPlayTests::FSpec Spec = McpPlayTests::FromCall(Level, Expect, Require, Verdicts, nullptr);

    TestEqual(TEXT("the level is kept"), Spec.Level, Level);
    TestTrue(TEXT("both parsable expectations are kept, in order"),
             Spec.Expect.Num() == 2 && Spec.Expect[0] == TEXT("Lamp on Table") && Spec.Expect[1] == TEXT("Door exists"));
    TestTrue(TEXT("only the requirement that held after the call is an invariant"),
             Spec.Invariants.Num() == 1 && Spec.Invariants[0] == TEXT("Table exists"));
    TestEqual(TEXT("noWarnings, the unparsable one and the two other requirements are dropped"), Spec.Dropped.Num(), 4);
    for (const McpPlayTests::FDropped& Dropped : Spec.Dropped)
    {
        TestFalse(FString::Printf(TEXT("'%s' says why it was dropped"), *Dropped.Assertion), Dropped.Why.IsEmpty());
    }
    TestTrue(FString::Printf(TEXT("the id %s is PT_ and 12 hex digits"), *Spec.Id), Spec.Id.StartsWith(TEXT("PT_")) && Spec.Id.Len() == 15);

    const McpPlayTests::FSpec Reordered = McpPlayTests::FromCall(
        Level, {TEXT("Door exists"), TEXT("Lamp on Table"), TEXT("editor.unsaved == 0")},
        {TEXT("editor.level == Arena"), TEXT("Table exists")}, {TEXT("ok"), TEXT("ok")}, nullptr);
    TestEqual(TEXT("the same statement in another order, and with words on the editor, names the same test"), Reordered.Id, Spec.Id);
    const McpPlayTests::FSpec OtherLevel = McpPlayTests::FromCall(
        TEXT("/Game/Maps/Lobby"), {TEXT("Door exists"), TEXT("Lamp on Table")}, {TEXT("Table exists")}, {TEXT("ok")}, nullptr);
    TestNotEqual(TEXT("the same statement on another level is another test"), OtherLevel.Id, Spec.Id);
    const McpPlayTests::FSpec Moved = McpPlayTests::FromCall(Level, {TEXT("Door exists")}, {TEXT("Table exists")}, {TEXT("ok")}, nullptr);
    TestNotEqual(TEXT("another statement is another test"), Moved.Id, Spec.Id);

    // The JSON a test is kept as reads back as the same test.
    const TSharedPtr<FJsonObject> Json = McpPlayTests::SpecToJson(Spec);
    TestTrue(TEXT("the kept form names its id"), Json.IsValid() && Json->GetStringField(TEXT("id")) == Spec.Id);

    // What a test brings and presses is part of what it tests: the id says so, the same way however the spec was made.
    McpPlayTests::FSpec Brings = Reordered;
    Brings.Spawns.Add({TEXT("/Game/BP_Door"), FVector::ZeroVector, FRotator::ZeroRotator});
    McpPlayTests::AssignId(Brings);
    TestNotEqual(TEXT("bringing an actor makes another test"), Brings.Id, Reordered.Id);
    McpPlayTests::FSpec BringsOther = Reordered;
    BringsOther.Spawns.Add({TEXT("/Game/BP_Lamp"), FVector::ZeroVector, FRotator::ZeroRotator});
    McpPlayTests::AssignId(BringsOther);
    TestNotEqual(TEXT("bringing another actor makes another test again"), BringsOther.Id, Brings.Id);
    McpPlayTests::FSpec Presses = Reordered;
    Presses.Inputs.AddDefaulted_GetRef().Key = TEXT("W");
    McpPlayTests::AssignId(Presses);
    TestNotEqual(TEXT("pressing makes another test"), Presses.Id, Reordered.Id);
    McpPlayTests::FSpec Plain = Reordered;
    McpPlayTests::AssignId(Plain);
    TestEqual(TEXT("bringing and pressing nothing keeps the statement's id"), Plain.Id, Reordered.Id);

    // A result says which of its spec's assertions were left out of the run.
    McpPlayTests::FResult Result;
    Result.Dropped = Spec.Dropped;
    const TArray<TSharedPtr<FJsonValue>>* DroppedRows = nullptr;
    TestTrue(TEXT("a result lists what was left out"), McpPlayTests::ResultToJson(Result)->TryGetArrayField(TEXT("dropped"), DroppedRows) &&
                                                        DroppedRows->Num() == Spec.Dropped.Num());
    // and the step it ran at: the test's own fps, raised to the physics clock's rate where that is finer
    Result.Fps = McpPlayTests::SteppedFps(Spec);
    TestTrue(TEXT("a result says the step it ran at"), McpPlayTests::ResultToJson(Result)->GetNumberField(TEXT("fps")) == Result.Fps);
    TestTrue(TEXT("never coarser than the test's own"), Result.Fps >= Spec.Fps);

    TestFalse(TEXT("a level never saved keeps no test"), McpPlayTests::WhyNotKeepable(TEXT("/Temp/Untitled_1")).IsEmpty());
    TestTrue(TEXT("a saved level keeps one"), McpPlayTests::WhyNotKeepable(Level).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayTestsUnloadableTest, "EngineWire.Play.GeneratedTests.Unloadable",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A kept test whose file no longer loads (here: a class it spawns is gone) is reported with its level and why, not left
// out of every listing and run; it can still be deleted.
bool FMcpPlayTestsUnloadableTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Id = FString::Printf(TEXT("PT_unloadable_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    const FString Level = TEXT("/Game/Maps/Arena");
    const FString Json = FString::Printf(TEXT("{\"id\":\"%s\",\"level\":\"%s\",\"expect\":[\"Door exists\"],"
                                              "\"spawn\":[{\"class\":\"/Game/MCPNoSuchFolder/BP_Gone_%s\"}]}"), *Id, *Level, *Id);
    FString Error;
    if (!TestTrue(TEXT("the broken test is written"), McpWriteProjectText(McpPlayTests::Folder() / (Id + TEXT(".json")), Json, Error)))
    {
        AddError(Error);
        return false;
    }
    TArray<McpPlayTests::FUnloadable> Unloadable;
    const TArray<McpPlayTests::FSpec> Loaded = McpPlayTests::LoadAll(Unloadable);
    TestFalse(TEXT("it is not among the tests that load"), Loaded.ContainsByPredicate([&Id](const McpPlayTests::FSpec& Spec) { return Spec.Id == Id; }));
    const McpPlayTests::FUnloadable* Found = Unloadable.FindByPredicate([&Id](const McpPlayTests::FUnloadable& Each) { return Each.Id == Id; });
    if (TestNotNull(TEXT("it is reported as not loading"), Found))
    {
        TestEqual(TEXT("with its level, so the run of that level reports it"), Found->Level, Level);
        TestFalse(TEXT("with why"), Found->Error.IsEmpty());
    }
    TestTrue(TEXT("a test that does not load can be deleted"), McpPlayTests::Delete(Id, Error));
    TestFalse(TEXT("and is gone"), FPaths::FileExists(McpPlayTests::Folder() / (Id + TEXT(".json"))));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayTestsStallTest, "EngineWire.Play.GeneratedTests.Stall",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPlayTestsStallTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const double Limit = McpPlayTests::FStallWatch::StallTimeoutSeconds;
    McpPlayTests::FStallWatch Watch;
    Watch.Start(100.0, 0.0);
    TestTrue(TEXT("game time moving on is not stuck"), Watch.Check(0.5, 100.5, 30, 2.0, 60.0).IsEmpty());
    TestTrue(TEXT("game time standing still for less than the limit is not stuck"), Watch.Check(0.5, 100.5 + Limit - 1.0, 31, 2.0, 60.0).IsEmpty());
    TestTrue(TEXT("game time standing still past the limit is stuck"), Watch.Check(0.5, 100.5 + Limit + 1.0, 32, 2.0, 60.0).Contains(TEXT("stopped advancing")));
    TestTrue(TEXT("game time moving on again starts the limit over"), Watch.Check(0.6, 100.5 + Limit + 2.0, 33, 2.0, 60.0).IsEmpty());

    // (2 * End + 2) * Fps frames reach End twice over: 360 at 2 s and 60 fps.
    McpPlayTests::FStallWatch Slow;
    Slow.Start(0.0, 0.0);
    TestTrue(TEXT("the frame budget itself is not stuck"), Slow.Check(1.0, 1.0, 360, 2.0, 60.0).IsEmpty());
    TestTrue(TEXT("a frame past the budget short of End is slowed time"), Slow.Check(1.1, 1.1, 361, 2.0, 60.0).Contains(TEXT("reached only")));
    TestTrue(TEXT("a frame past the budget at End is a sample never taken"), Slow.Check(2.0, 1.2, 361, 2.0, 60.0).Contains(TEXT("were not taken")));

    // Only a frame the game's world stepped in is a Play frame: the editor skips Play's tick while Slate holds
    // responsive mode, and the world's own real clock stands still then (it moves on in a paused game's ticks too).
    McpPlayTests::FStallWatch Held;
    Held.Start(0.0, 5.0);
    TestFalse(TEXT("a frame the editor skipped Play's tick in is not a Play frame"), Held.Stepped(5.0));
    TestTrue(TEXT("a frame the world stepped in is"), Held.Stepped(5.0 + 1.0 / 30.0));
    TestFalse(TEXT("and the skipped frame after it is not"), Held.Stepped(5.0 + 1.0 / 30.0));
    TestTrue(TEXT("a paused game's tick still is"), Held.Stepped(5.0 + 2.0 / 30.0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayTestsAssertionNameTest, "EngineWire.Play.GeneratedTests.AssertionName",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A compiler's fact names an actor by its label: a plain label as it is, any other quoted, so a label with a space, a
// '.', a quote or a backslash, or a keyword's spelling, still reads back as that one actor's label.
bool FMcpPlayTestsAssertionNameTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TestEqual(TEXT("a plain label stays as it is"), McpPlayTests::AssertionName(TEXT("OrbitDirector_2")), FString(TEXT("OrbitDirector_2")));
    TestEqual(TEXT("a label with a space is quoted"), McpPlayTests::AssertionName(TEXT("Fire Director")), FString(TEXT("\"Fire Director\"")));
    for (const TCHAR* Label : {TEXT("Fire Director"), TEXT("Moon.1"), TEXT("Crate \"A\""), TEXT("Back\\slash"), TEXT("not"), TEXT("Logged"), TEXT("NoWarnings"), TEXT("In"), TEXT("within"), TEXT("And"), TEXT("2nd Body"), TEXT("Soil_Director")})
    {
        TSharedPtr<McpPratt::FNode> Root;
        FString Error;
        const FString Fact = FString::Printf(TEXT("at 1: %s.location.z > 0"), *McpPlayTests::AssertionName(Label));
        const bool bParsed = McpPratt::Parse(Fact, Root, Error);
        TestTrue(FString::Printf(TEXT("'%s' parses (%s)"), *Fact, *Error), bParsed);
        const TSharedPtr<McpPratt::FNode> Read = bParsed && Root->Args.Num() > 0 ? Root->Args.Last() : nullptr;
        const TSharedPtr<McpPratt::FNode> Subject = Read.IsValid() && Read->Args.Num() > 0 ? Read->Args[0] : nullptr;
        TestTrue(FString::Printf(TEXT("'%s' names the label %s"), *Fact, Label), Subject.IsValid() && Subject->Path.Num() == 3 && Subject->Path[0] == Label);
    }
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
