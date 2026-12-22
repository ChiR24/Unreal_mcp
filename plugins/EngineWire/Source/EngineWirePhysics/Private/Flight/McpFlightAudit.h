// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Flight/McpFlight.h"

#include "Dom/JsonObject.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UEngineWireSubsystem;
class UWorld;

// audit_flight's rules over an aircraft (McpFlightAudit.cpp), shared by compile_flight's own proof:
//   trim             steady wings-level flight exists at the speed: below the stall, throttle 0..1, elevator in range
//   flying_qualities every mode meets MIL-F-8785C Level 1 for the flight phase category
//   gust             every sharp-edged vertical gust up to gustCms keeps the angle of attack below the stall for all
//                    time (ProveGust: proved, violated by a flown gust, or unproved)
//   principal_axes   the body's products of inertia about its own axes are small (the model has none)
//   frame_rate       the director applies its forces once a frame: every decaying mode stays decaying at the frame the
//                    game is stepped at (FrameBound); a frame past half that bound is a note (the response overshoots)
// Plain data in and out, so it runs off the game thread (McpPhysicsLatent::Run).
namespace McpFlight
{
struct FAuditOptions
{
    TCHAR Category = TEXT('B');
    double GustCms = 0.0;      // 0: no gust proof
    double ProofSeconds = 60.0; // the gust proof's wall-clock budget
    double ProductRatio = 0.0; // the largest |I_ij| / sqrt(I_ii I_jj) about the body's own axes (from the physics body)
    double FrameSeconds = 0.0; // the frame the game steps the director at; 0: not judged
};

/** The audit's report: verdict ok, problems (a rule fails) or unproved (no failure, but the gust proof found no
 *  certificate), problems[], notes[], trim, modes[], frame, gust and mass. OutTrim gets the trim found. */
TSharedPtr<FJsonObject> AuditAircraft(const FAircraft& Aircraft, double Speed, const FAuditOptions& Options, FTrim& OutTrim);

/** What an audit of a placed director runs on, read on the game thread: the aircraft and the options. */
struct FAuditInput
{
    FAircraft Aircraft;
    double Speed = 0.0;
    FAuditOptions Options;
};
struct FAuditRun
{
    TSharedPtr<FJsonObject> Report;
    FTrim Trimmed;
};

/** The aircraft Director flies (ReadDirector) with the call's category, gustCms, proofSeconds and speedCms; false with
 *  Why when it holds none (McpFlightDirectors.cpp). */
bool ReadAudit(const AActor& Director, const TSharedPtr<FJsonObject>& Payload, TCHAR Category, FAuditInput& Out, FString& Why);

/** A director and the aircraft it flies, as a latent reply finds them again: by weak pointer, else by label in the
 *  same editor world, since a Blueprint compile while the proof runs reinstances placed actors, and still on the build
 *  the proof read, since an undo or another compile meanwhile changes what the game flies (McpFlightDirectors.cpp). */
struct FFlightAgain
{
    FFlightAgain(AActor& InDirector, AActor& InAircraft);
    /** The director, still flying the aircraft (OutAircraft) on the build proved. Null with Why and Code: ACTOR_NOT_FOUND
     *  when either left the level or another one is open, BUILD_MISMATCH when the level's compile was undone or replaced. */
    AActor* Find(AActor*& OutAircraft, FString& Why, FString& Code) const;

    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<AActor> Director, Aircraft;
    FString DirectorLabel, AircraftLabel, Build;
};

/** AuditAircraft on Input off the game thread, then Then on it as the request's latent reply. */
void AuditLatent(UEngineWireSubsystem& Bridge, const FString& RequestId, const TCHAR* Action, const FAuditInput& Input, TFunction<void(UEngineWireSubsystem&, FAuditRun&)> Then);

/** The director audit_flight means: of blueprintPath when given, by actorName when given, else the only flight
 *  director the caller may see. Null with Why and Code: BLUEPRINT_NOT_FOUND, NOT_AN_ACTOR_BLUEPRINT, ACTOR_NOT_FOUND,
 *  AMBIGUOUS_DIRECTOR. */
AActor* AuditedDirector(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FString& Why, FString& Code);
} // namespace McpFlight
