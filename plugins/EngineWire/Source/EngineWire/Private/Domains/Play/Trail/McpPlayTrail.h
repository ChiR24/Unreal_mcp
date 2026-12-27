// McpPlayTrail.h: where the user was in the Plays they played themselves, and control_editor get_last_play, which tells it: the
// levels, the places the game put them back from (a death, a pit), where they stood still, and what the camera saw last. "I died
// at the second gap" had to be looked up in the log, for a game that writes its deaths there. Kept in the editor's memory, a few
// Plays long. No key, button or pointer is noted.
#pragma once

#include "Domains/Play/Through/McpPlayThroughProgress.h"
#include "Dom/JsonObject.h"
#include "Misc/DateTime.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpPlayTrail
{
/** Times are real seconds since the Play began. */
struct FVisit
{
    FString Level; // its package
    double At = 0.0;
    int32 PutBack = 0;
};

struct FPutBack
{
    FString Level;
    FVector From, To;
    TOptional<FVector> LeftGround; // where they last stood on something, since the put-back before
    double At = 0.0;
};

/** The put-backs from about the same place. */
struct FPlace
{
    FPutBack First;
    TArray<double> At;
};

/** One Play. */
struct FTrail
{
    FDateTime Began = FDateTime::UtcNow();
    double Seconds = 0.0;
    bool bTheirs = false; // the user played it
    bool bByCall = false; // though a call started it
    TArray<FVisit> Visits; // a level begun again after a death is still the same visit
    TArray<FPutBack> Backs;
    TArray<McpPlayThrough::FStop> Stops;
    TArray<FString> Against; // beside Stops: what they stood against
    TArray<TPair<double, FVector>> Path;
    TOptional<FVector> Where, LeftGround; // in the last of Visits
    FVector Eye = FVector::ZeroVector;
    FRotator Facing = FRotator::ZeroRotator;
    float Fov = 90.0f;

    /** One look at the game, at Now. bAnother and Speed as FProgress::See takes them. True when the player has just come to a stop. */
    bool See(double Now, McpPlayThrough::ELook Look, const FString& Level, const FVector& Place, bool bAnother, bool bOnGround, double Speed = 0.0);

    /** Backs by place, the one with the most first. */
    TArray<FPlace> Places() const;

    McpPlayThrough::FProgress Progress; // in the last of Visits
private:
    double NextPath = 0.0, PathEvery = 1.0;
};

/** While on, every Play is followed, a look a frame. */
void Watch(bool bOn);

/** The remembered Plays of the user that the active request's caller may be told of, the newest first. */
TArray<const FTrail*> Known();

/** Whether Trail's Play still runs. */
bool Runs(const FTrail& Trail);

/** Trail in one row, as the Number-th back from the last: how a reply about something else names it. */
TSharedRef<FJsonObject> Brief(const FTrail& Trail, int32 Number);

/** get_last_play's answer about Trail into Data; what there is to say of it. */
FString Tell(const FTrail& Trail, FJsonObject& Data);

/** control_editor get_last_play. */
bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPlayTrail
