#include "Domains/Play/Through/McpPlayThroughProgress.h"

namespace McpPlayThrough
{
namespace ProgressParts
{
constexpr double JumpCm = 400.0;    // farther than this between two frames is no way walked
constexpr double StandingCm = 60.0; // moved less than this across the floor: he stands, jumping or not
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

bool FProgress::See(double Now, ELook Look, const FString& Level, const FVector& Where, bool bAnother)
{
    const double Passed = bSeen ? Now - Clock : 0.0;
    Clock = Now;
    bool bNewGround = !bSeen;
    if (Look != ELook::NoPawn)
    {
        const auto Cell = [this](double Along) { return static_cast<int32>(FMath::FloorToDouble(Along / GroundCm)); };
        bool bBeenThere = false;
        Reached.FindOrAdd(Level).Add(FIntVector(Cell(Where.X), Cell(Where.Y), Cell(Where.Z)), &bBeenThere);
        bNewGround |= !bBeenThere;
        Ground += bBeenThere ? 0 : 1;
        // Back where he was before, and not by his own legs: a death, a pit, a level begun again.
        if (bSeen && bBeenThere && (bAnother || FVector::Dist(Where, Last) > ProgressParts::JumpCm))
        {
            ++PutBack;
            ++Open.PutBack;
        }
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
