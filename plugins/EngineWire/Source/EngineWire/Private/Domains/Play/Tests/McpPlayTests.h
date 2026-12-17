// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Templates/Function.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;
namespace McpPratt
{
struct FNode;
}

// Play tests generated from what a call states: when an execute that changes the level carries options.expect and every
// expectation holds in the editor, the expectations (and the requirements that still hold after the call) become a
// functional test of the running game, kept under the project's Tests/EngineWire/PlayTests as <id>.json. Running one
// starts Play on its level, steps the game at a fixed rate, judges each assertion with McpContracts::Judge in the
// running game at every sample from warmupSeconds to holdSeconds (an assertion passes only when it held at every
// sample: what was set in the editor must also be what the game shows, and keep showing, once Blueprints, physics and
// game code have run), fails on any Blueprint runtime error during the run, and ends Play. Each kept test is also an
// Unreal Automation test, EngineWire.Generated.<id>, so the session frontend and -ExecCmds="Automation RunTests
// EngineWire.Generated" run them as any other functional test.
namespace McpPlayTests
{
struct FDropped
{
    FString Assertion;
    FString Why;
};

// An actor a test brings with it: spawned into the Play world only, when Play begins, so a Blueprint can be judged
// running without placing it in the level (nothing in the editor level or on disk changes).
struct FSpawn
{
    FString Class;                 // as given: a Blueprint asset path or an actor class path
    FVector Location = FVector::ZeroVector;
    FRotator Rotation = FRotator::ZeroRotator;
};

// A press a test makes as the player while it runs: a key (W, SpaceBar, LeftMouseButton, Gamepad_LeftX) through the
// player controller, as a real key reaches the game (Blueprint key events, legacy mappings and Enhanced Input mapping
// contexts all see it), or an Enhanced Input action injected every frame it is held (Value, and Y for a 2D axis).
struct FPress
{
    FString Key;
    FString Action;            // an InputAction asset path, in place of Key
    double At = 0.0;           // game seconds from Play's start
    double HoldSeconds = 0.1;  // game seconds it stays down
    double Value = 1.0;        // the axis value of an action (1 for a button)
    double Y = 0.0;
};

struct FSpec
{
    FString Id;
    FString Level;                // the level's package (/Game/Maps/Arena); a test runs only on its own level
    TArray<FString> Expect;       // what the call expected, each held in the editor when it was made
    TArray<FString> Invariants;   // requirements of the call that still held after it
    TArray<FDropped> Dropped;     // assertions left out, with why
    double WarmupSeconds = 0.5;   // game seconds after Play begins before the first sample
    double HoldSeconds = 3.0;     // game seconds the assertions must keep holding
    double SampleSeconds = 0.25;  // game seconds between samples
    double Fps = 20.0;            // the fixed step the game is run at, so samples land on the same game times everywhere
    TSharedPtr<FJsonObject> Origin; // the call it came from: capability, tool, action, createdAt, engine
    TArray<FSpawn> Spawns;         // actors spawned into the Play world as it begins, User Widgets put on the screen
    TArray<FPress> Inputs;         // what the player presses while it runs
};

/** One assertion's result over the run. */
struct FRow
{
    FString Assertion;
    FString Verdict = TEXT("unknown"); // ok (held at every sample), failed, unknown (could not be judged at some sample)
    FString Actual;
    double FailedAtSeconds = -1.0;     // the game time it first failed, from Play's start
    int32 Samples = 0;
    TSharedPtr<FJsonObject> NextCall;
    bool bSettled = false;             // a window's verdict is in: at was judged, eventually held
};

struct FResult
{
    FString Id;
    FString Verdict; // pass, fail, inconclusive, error, not_run
    FString Message;
    TArray<FRow> Rows;
    TArray<FDropped> Dropped; // the spec's assertions left out of the run, with why
    TArray<FString> ScriptErrors;
    double GameSeconds = 0.0;
    int32 Frames = 0; // the Play frames sampled (FStallWatch::Stepped)
    double Fps = 0.0; // the step it ran at: the spec's fps, or the physics clock's when finer (SteppedFps)
};

/** The spec a call makes: requirements whose post-call verdict was ok become invariants, the others are dropped (they
 *  were the call's preconditions, not facts of its result), and noWarnings is dropped (it reads the call's reply, which
 *  the game does not make). Its id is AssignId's. */
FSpec FromCall(const FString& Level, const TArray<FString>& Expect, const TArray<FString>& Require, const TArray<FString>& RequireVerdicts,
               const TSharedPtr<FJsonObject>& Origin);
/** Spec.Id from its level and assertions, and from what it spawns and presses when it does, so the same statement makes
 *  the same test and two that bring different actors or press differently are two tests: called again once a spec's
 *  Spawns and Inputs are set. */
void AssignId(FSpec& Spec);

/** The spawn list of a call or a kept test ({class, location?, rotation?} rows, at most 16): false with OutError when a row
 *  names no class or one that does not load as an actor class. */
bool ReadSpawns(const TArray<TSharedPtr<FJsonValue>>* Rows, TArray<FSpawn>& Out, FString& OutError);
TArray<TSharedPtr<FJsonValue>> SpawnsToJson(const TArray<FSpawn>& Spawns);
/** Spawns each into Play (its BeginPlay runs then); the reason the first one failed, else empty. */
FString SpawnInPlay(UWorld* Play, const TArray<FSpawn>& Spawns);

/** The input schedule of a call or a kept test ({key | action, at, holdSeconds?, value?, y?} rows, at most 64): false with
 *  OutError when a row names neither, a key the engine does not know or an action that does not load. */
bool ReadInputs(const TArray<TSharedPtr<FJsonValue>>* Rows, TArray<FPress>& Out, FString& OutError);
TArray<TSharedPtr<FJsonValue>> InputsToJson(const TArray<FPress>& Inputs);
/** Each press whose time has come goes down, each held action is injected again, each whose hold ran out is let go;
 *  Phase holds each press's progress (0 waiting, 1 down, 2 done). The reason a press reached no player, else empty. */
FString DriveInputs(const TArray<FPress>& Inputs, TArray<uint8>& Phase, double Now);
/** Lets go of every key still down (a run that ended early). */
void ReleaseInputs(const TArray<FPress>& Inputs, TArray<uint8>& Phase);

/** A row of Result for each assertion of Spec (its expect, then its invariants) and its parse in OutRoots, in step: an
 *  assertion that does not parse has a null root and a row whose actual says why. */
void OpenRows(const FSpec& Spec, FResult& Result, TArray<TSharedPtr<McpPratt::FNode>>& OutRoots);
/** One sample of every row at game time Now (McpPlayTestsWindow.cpp): an assertion holds at every sample; a window
 *  (at, during, eventually: McpPratt.h) only over its time, at once at its first sample, eventually at some sample. A
 *  row with no window is judged from Warmup on, once the game has settled. */
void SampleRows(FResult& Result, const TArray<TSharedPtr<McpPratt::FNode>>& Roots, UWorld* World, double Now, double Warmup);
/** Once the run is over: an eventually that never held failed, a row no sample judged is unknown. */
void CloseRows(FResult& Result, const TArray<TSharedPtr<McpPratt::FNode>>& Roots);
/** Whether Roots hold a window, and the earliest and latest times one judges at (an at its own time): a run samples
 *  from the first and holds on until the last. */
bool WindowSpan(const TArray<TSharedPtr<McpPratt::FNode>>& Roots, double& OutFirst, double& OutLast);

/** What a compiler's Play test judges of Class: each actor of it placed in World, by label, and "player" when the
 *  level's game mode (World Settings) gives the player a pawn of it. */
ENGINEWIRE_API TArray<FString> Subjects(UWorld& World, const UClass& Class);
/** An actor label as an assertion names it (McpPratt.h): as it is where it is a plain name, else in quotes (a label
 *  with a space or a '.', and not or inPlay, which would read as the keyword), so a compiler's fact holds any label. */
ENGINEWIRE_API FString AssertionName(const FString& Label);
/** A compiler's own Play test (McpPlayTestsCompiled.cpp): when Payload asks (keepPlayTest true), Expect (what the
 *  compiler's model says holds in the running game, in execute's expect language; inPlay for what only the game shows)
 *  kept as a test of the open level, with Spawns brought into Play only and HoldSeconds (playTestHoldSeconds) of
 *  holding. The reply block {kept, id, path, automationTest, holdSeconds, expect, spawn} or {kept false, why}; null
 *  when not asked, or with OutError when an assertion does not parse or the test could not be written. */
ENGINEWIRE_API TSharedPtr<FJsonObject> KeepCompiled(const TSharedPtr<FJsonObject>& Payload, const FString& Capability, const TArray<FString>& Expect,
                                                    const TArray<FSpawn>& Spawns, double HoldSeconds, FString& OutError,
                                                    const TArray<FPress>& Inputs = {});
/** KeepCompiled into a compiler's Report: its block as playTest, or why it could not be kept as playTestError. */
ENGINEWIRE_API void KeepCompiledInto(FJsonObject& Report, const TSharedPtr<FJsonObject>& Payload, const FString& Capability, const TArray<FString>& Expect,
                                     double HoldSeconds, const TArray<FSpawn>& Spawns = {}, const TArray<FPress>& Inputs = {});
/** Why no test can be kept for Level (one never saved, /Temp/..., is gone with the session, and a test runs only on its
 *  own level), else empty. */
FString WhyNotKeepable(const FString& Level);
/** <project>/Tests/EngineWire/PlayTests. */
FString Folder();

bool Save(const FSpec& Spec, FString& OutPath, FString& OutError);
bool Load(const FString& Id, FSpec& Out, FString& OutError);
bool LoadFile(const FString& Path, FSpec& Out, FString& OutError);
/** A kept test's file that does not load (a class it spawns or an action it presses no longer loads, the JSON broke). */
struct FUnloadable
{
    FString Id;    // its file's name
    FString Level; // its level, when the file named one before it failed
    FString Error;
};
/** Every kept test, by id; those whose file does not load in OutUnloadable, so a run or a listing reports them rather
 *  than passing without them. */
TArray<FSpec> LoadAll(TArray<FUnloadable>& OutUnloadable);
bool Delete(const FString& Id, FString& OutError);

TSharedPtr<FJsonObject> SpecToJson(const FSpec& Spec);
TSharedPtr<FJsonObject> ResultToJson(const FResult& Result);

/** The step a test is run at: Spec.Fps, raised until the physics clock follows the game's. Chaos takes at most
 *  MaxPhysicsDeltaTime a frame (MaxSubsteps x MaxSubstepDeltaTime when substepping), so a longer step runs physics
 *  slower than the game times the test states. */
ENGINEWIRE_API double SteppedFps(const FSpec& Spec);

/** The package of the level open in the editor (/Game/Maps/Arena; /Temp/Untitled_1 for one never saved). */
FString OpenLevel();

/** Whether a sampling test is stuck (McpPlayTestsStall.cpp). Sampling waits on game time and on look frames: a game
 *  that pauses itself or dilates time to a crawl, or a look frame that never comes, would hold a run (and refuse every
 *  later one) forever. Game time standing still for StallTimeoutSeconds of real time, or more Play frames than the
 *  fixed step needs to reach End twice over, is stuck. A Play frame is one the game's world stepped in: the editor skips
 *  Play's tick while Slate holds responsive mode (as it does while assets compile), and such a frame counts only
 *  toward the real time. */
struct FStallWatch
{
    static constexpr double StallTimeoutSeconds = 10.0;
    double LastNow = 0.0;         // the latest game time seen, from Play's start
    double LastAdvanceReal = 0.0; // the real time game time last moved on
    double LastWorldReal = 0.0;   // the game world's own real clock when it last stepped
    /** Sampling begins at real time Real, with the game world's own real clock (UWorld::GetRealTimeSeconds) at
     *  WorldReal. */
    void Start(double Real, double WorldReal);
    /** Whether the game world stepped since the last call, from its own real clock at WorldReal: the clock moves on in
     *  every tick of the world, paused or not, and stands still in a frame the editor skipped Play's tick. */
    bool Stepped(double WorldReal);
    /** Play frames sampled so far, at game time Now and real time Real, of a test that runs to End at Fps: why it is
     *  stuck, empty while it is not. */
    FString Check(double Now, double Real, int32 Frames, double End, double Fps);
};

/** Why Play's game time stands still, read from World as it is now: a sentence that starts with a space, to follow a
 *  stall error. */
FString DescribeStillTime(const UWorld* World);

/** Whether a run is going on (one at a time: two would share one Play session). */
bool IsRunning();

/** Runs each spec in a Play session of its own on the open level, one after another, and calls OnDone on the game
 *  thread with a result for each. A spec of another level is not_run (the open level is never changed, so nothing
 *  unsaved is lost). Refused (OnDone not called, false with OutError) while Play runs or a run is going on. RequestId,
 *  the call running them, is noted with each Play, so a call refused meanwhile is told whose Play it is. */
bool Run(const TArray<FSpec>& Specs, TFunction<void(const TArray<FResult>&)> OnDone, FString& OutError,
         const FString& RequestId = FString());

/** control_editor run_play_tests, list_play_tests and delete_play_test. */
bool HandleRun(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleList(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleDelete(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPlayTests
