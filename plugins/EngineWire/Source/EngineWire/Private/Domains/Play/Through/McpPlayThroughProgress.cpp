#include "Domains/Play/Through/McpPlayThroughProgress.h"

namespace McpPlayThrough
{
namespace ProgressParts
{
constexpr double JumpCm = 400.0;    // farther than this between two looks is no way walked, but by one who is that fast
constexpr double StandingCm = 60.0; // moved less than this across the floor: he stands, jumping or not

/** Whether he was in Here or a cube that touches it: a game sets the player down above a marker, not in his own footsteps. */
bool IsBeside(const TSet<FIntVector>& Been, const FIntVector& Here)
{
    for (int32 Side = 0; Side < 27; ++Side)
    {
        if (Been.Contains(Here + FIntVector(Side % 3 - 1, Side / 3 % 3 - 1, Side / 9 - 1)))
        {
            return true;
        }
    }
    return false;
}
} // namespace ProgressParts

const TCHAR* FStop::Kind() const
{
    if (Paused * 2.0 >= Seconds)
    {
        return TEXT("paused");
    }
    if (Pawnless * 2.0 >= Seconds)
    {
        return TEXT("no_pawn");
    }
    if (PutBack >= 2)
    {
        return TEXT("put_back");
    }
    return !Moved.IsValid || Moved.GetSize().Size2D() < ProgressParts::StandingCm ? TEXT("standing") : TEXT("going_round");
}

TArray<FString> NewTexts(const TArray<FString>& Now, TSet<FString>& Known)
{
    TArray<FString> Out;
    for (const FString& Text : Now)
    {
        FString Words;
        for (const TCHAR Ch : Text)
        {
            if (!FChar::IsDigit(Ch))
            {
                Words.AppendChar(Ch);
            }
        }
        Words.TrimStartAndEndInline();
        bool bKnown = Words.IsEmpty();
        if (!bKnown)
        {
            Known.Add(Words, &bKnown);
        }
        if (!bKnown)
        {
            Out.Add(Text);
        }
    }
    return Out;
}

bool FProgress::See(double Now, ELook Look, const FString& Level, const FVector& Where, bool bAnother, double Speed)
{
    const double Passed = bSeen ? Now - Clock : 0.0;
    Clock = Now;
    bool bNewGround = !bSeen;
    if (Look != ELook::NoPawn)
    {
        const auto Cell = [this](double Along) { return static_cast<int32>(FMath::FloorToDouble(Along / GroundCm)); };
        const FIntVector Here(Cell(Where.X), Cell(Where.Y), Cell(Where.Z));
        TSet<FIntVector>& Been = Reached.FindOrAdd(Level);
        // Back where he was before, and not by his own legs or wheels: a death, a pit, a level begun again.
        const double Reach = FMath::Max(ProgressParts::JumpCm, 2.0 * Speed * Passed);
        if (bSeen && (bAnother || FVector::Dist(Where, Last) > Reach) && ProgressParts::IsBeside(Been, Here))
        {
            ++PutBack;
            ++Open.PutBack;
            Been.Add(Here);
        }
        bool bBeenThere = false;
        Been.Add(Here, &bBeenThere);
        bNewGround |= !bBeenThere;
        Ground += bBeenThere ? 0 : 1;
        Last = Where;
    }
    if (bNewGround)
    {
        if (bStopped)
        {
            Stops.Last().Seconds = Now - Stops.Last().At;
            Stops.Last().bWentOn = true;
        }
        bSeen = true;
        bStopped = false;
        LastNew = Now;
        Open = FStop();
        Open.Level = Level;
        Open.Where = Where;
        Open.At = Now;
        return false;
    }
    Open.Seconds = Now - Open.At;
    Open.Paused += Look == ELook::Paused ? Passed : 0.0;
    Open.Pawnless += Look == ELook::NoPawn ? Passed : 0.0;
    // The last steps inside the newest cube are no moving about.
    if (Look == ELook::Running && Still() >= StuckSeconds * 0.5)
    {
        Open.Moved += Where;
    }
    const bool bMakes = !bStopped && Still() >= StuckSeconds;
    if (bMakes)
    {
        Stops.Add(Open);
        bStopped = true;
    }
    if (bStopped)
    {
        FStop& Stop = Stops.Last();
        Stop = Open;
        Stop.Where = FCString::Strcmp(Stop.Kind(), TEXT("standing")) == 0 ? Last : Open.Where;
    }
    return bMakes;
}
} // namespace McpPlayThrough
