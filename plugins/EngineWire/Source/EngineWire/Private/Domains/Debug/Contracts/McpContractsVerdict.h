// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The pieces an assertion's verdict is built from, shared by the judges (McpContractsJudge.cpp and
// McpContractsCompare.cpp).

#include "CoreMinimal.h"
#include "Domains/Debug/Contracts/McpContracts.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

class UWidget;

namespace McpContracts
{
inline FVerdict Decide(bool bOk, const FString& Actual, const TSharedPtr<FJsonObject>& NextCall = nullptr)
{
    FVerdict Out;
    Out.Verdict = bOk ? TEXT("ok") : TEXT("failed");
    Out.Actual = Actual;
    Out.NextCall = bOk ? nullptr : NextCall;
    return Out;
}

inline FVerdict Unknown(const FString& Why)
{
    FVerdict Out;
    Out.Verdict = TEXT("unknown");
    Out.Actual = Why;
    return Out;
}

inline FString Text(const McpPratt::FNode& Leaf)
{
    return Leaf.bNumber ? FString::Printf(TEXT("%g"), Leaf.Number) : FString::Join(Leaf.Path, TEXT("."));
}

// The actor the first segment of a leaf names; OutMissing says so when there is none. While the game runs, "player"
// (when no actor is named so) is the first player's pawn, whatever the game named it: Play tests relate to the player.
inline AActor* NamedActor(const McpPratt::FNode& Leaf, FVerdict& OutMissing)
{
    AActor* Actor = Leaf.Path.Num() > 0 ? McpHandlerUtils::FindActorByName(Leaf.Path[0]) : nullptr;
    const bool bPlayer = !Actor && Leaf.Path.Num() > 0 && Leaf.Path[0].Equals(TEXT("player"), ESearchCase::IgnoreCase);
    if (bPlayer)
    {
        UWorld* Play = McpHandlerUtils::GetPlayOrEditorWorld();
        APlayerController* Controller = Play && Play->IsGameWorld() ? Play->GetFirstPlayerController() : nullptr;
        Actor = Controller ? Controller->GetPawn() : nullptr;
    }
    if (!Actor)
    {
        const FString Name = Leaf.Path.Num() > 0 ? Leaf.Path[0] : FString();
        // In Play a level's actor can be absent from the game: World Partition streams one in only near the player.
        UWorld* Play = McpHandlerUtils::GetPlayOrEditorWorld();
        const bool bUnstreamed = !bPlayer && Play && Play->IsGameWorld() && FindActorByNameInWorldForMcp(McpHandlerUtils::GetEditorWorld(), Name, true);
        OutMissing = bPlayer       ? Unknown(TEXT("the player is a pawn of the running game only (inPlay)"))
                     : bUnstreamed ? Decide(false, FString::Printf(TEXT("'%s' is in the level but not in the running game: it streams in only near the player, "
                                                                        "so a Player Start within its streaming range, or the actor not spatially loaded, puts it in play"), *Name))
                                   : Decide(false, FString::Printf(TEXT("no actor is named '%s'"), *Name));
    }
    return Actor;
}

/** In the running game, the User Widget Path[0] names (its class, with or without _C, or its object name; the one on the
 *  screen when there are several) or, when Path[1] names a widget in its tree, that widget; OutConsumed the segments
 *  that named it (McpContractsWidget.cpp). */
UObject* FindPlayWidget(UWorld* Play, const TArray<FString>& Path, int32& OutConsumed, FString& OutWhy);
/** Whether the game draws Widget: it and every panel and User Widget above it visible, the outermost on the screen. */
bool WidgetShown(UWidget& Widget, FString& OutWhy);

/** What a path's first segments name: an actor, the player's pawn, or (in the running game) a widget;
 *  OutConsumed how many segments named it. OutMissing says why when nothing is. */
UObject* NamedObject(const McpPratt::FNode& Leaf, int32& OutConsumed, FVerdict& OutMissing);

/** A value a term reads (McpContractsTerm.cpp): a number, or a text; Short is what the text may be called too. */
struct FValue
{
    bool bNumber = false;
    double Number = 0.0;
    FString Text;
    FString Short;
};
/** editor.<Name>: the open level, the project, whether Play runs, how much is unsaved (McpContractsEditor.cpp). */
bool ReadEditor(const FString& Name, FValue& Out, TArray<FString>& Shown, FVerdict& OutVerdict);
/** The value of a term: numbers, the Play clock t, reads of an actor's or widget's properties and transform, + - * /
 *  and abs floor ceil round min max; a bare name is its own text (Gold == Hoard). Shown gathers what each read found;
 *  false with OutVerdict when a part cannot be read. bSubject: a bare name is a read, never text. */
bool EvalTerm(const McpPratt::FNode& Node, bool bSubject, FValue& Out, TArray<FString>& Shown, FVerdict& OutVerdict);
/** A number against a number by a comparison's operator (== and != within 1e-4). */
bool CompareNumbers(const FString& Op, double Left, double Right);

/** logged "text", bare or under a comparison: how many times it was logged (McpContractsLogged.cpp). */
FVerdict JudgeLogged(const McpPratt::FNode& Node, UWorld* World);

/** A comparison (in == != < <= > >=) of what an actor's transform or reflected property reads. */
FVerdict JudgeComparison(const McpPratt::FNode& Node);
} // namespace McpContracts
