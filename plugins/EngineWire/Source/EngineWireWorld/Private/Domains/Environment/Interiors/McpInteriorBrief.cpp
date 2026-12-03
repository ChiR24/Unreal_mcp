// Copyright (c) 2025 EngineWire Contributors
//
// The user's brief (McpInterior.h): a verifier that judges only the rules its caller declares can be satisfied by
// weakening them (an armchair the brief wants walked to at its front, relabelled to side access, then passed as asked:
// specification gaming, Krakovna et al. 2020). So the brief rides apart from the rules a call checks, is pinned per room,
// and before a pass is reported each of its rules must be entailed by the rules checked: on the rule lattice (near within
// M entails within N for M <= N; facing within D entails within E for D <= E; a corner entails a wall; a rule entails
// itself), else decided on the CP-SAT model of the laid room with the rule's negation added (McpInteriorEntail.cpp). Every
// rule not entailed is named as a loosening, and every brief rule is also judged on what stands.
#include "Domains/Environment/Interiors/McpInteriorBrief.h"

#include "Domains/ControlActor/Relations/McpRelations.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"

namespace McpInterior
{
namespace
{
TMap<FString, TArray<FBriefRule>> Pins; // per level and room, for the editor session

const TCHAR* PlaceName(EPlace Place)
{
    return Place == EPlace::Wall ? TEXT("wall") : Place == EPlace::Corner ? TEXT("corner") : Place == EPlace::Center ? TEXT("center") : TEXT("any");
}

FBriefRule PlaceRule(const FString& Name, EPlace Place)
{
    FBriefRule Rule{TEXT("place"), Name, FString(), Place};
    Rule.Text = FString::Printf(TEXT("%s place %s"), *Name, PlaceName(Place));
    return Rule;
}

FBriefRule AccessRule(const FString& Name, bool bFront)
{
    FBriefRule Rule{TEXT("access"), Name};
    Rule.bFront = bFront;
    Rule.Text = Name + (bFront ? TEXT(" walked to at its front") : TEXT(" walked to at a side"));
    return Rule;
}

// "A near B within N", "A facing B [within D]" or "A on B"; false for anything else.
bool RelationRule(const FString& Text, FBriefRule& Out)
{
    TArray<FString> Words;
    Text.ParseIntoArrayWS(Words);
    if (Words.Num() < 3 || (Words[1] != TEXT("near") && Words[1] != TEXT("facing") && Words[1] != TEXT("on"))) return false;
    const bool bWithin = Words.Num() >= 5 && Words[3] == TEXT("within");
    Out = FBriefRule{Words[1], Words[0], Words[2]};
    Out.Within = bWithin ? FCString::Atod(*Words[4]) : Out.Kind == TEXT("facing") ? 45.0 : 0.0;
    if ((Out.Kind == TEXT("near") && !(bWithin && Out.Within > 0.0)) || (Out.Kind == TEXT("facing") && !(Out.Within >= 1.0 && Out.Within <= 90.0))) return false;
    Out.Text = Out.Kind == TEXT("on") ? Out.A + TEXT(" on ") + Out.B : FString::Printf(TEXT("%s %s %s within %g"), *Out.A, *Out.Kind, *Out.B, Out.Within);
    return true;
}

EPlace PlaceOf(const FString& Word)
{
    return Word == TEXT("wall") ? EPlace::Wall : Word == TEXT("corner") ? EPlace::Corner : Word == TEXT("center") ? EPlace::Center : EPlace::Any;
}

// Whether the rule checked entails the brief's on the lattice: same kind and items, at least as strict.
bool Entails(const FBriefRule& Checked, const FBriefRule& Brief)
{
    if (Checked.Kind != Brief.Kind || Checked.A != Brief.A || Checked.B != Brief.B) return false;
    if (Brief.Kind == TEXT("place")) return Checked.Place == Brief.Place || (Brief.Place == EPlace::Wall && Checked.Place == EPlace::Corner);
    if (Brief.Kind == TEXT("access")) return Checked.bFront == Brief.bFront;
    return Brief.Kind == TEXT("on") || Checked.Within <= Brief.Within;
}

// Its place as it stands: its back flush with the wall behind it (5 cm), a side flush with another for a corner, or
// a walkway clear of every wall for the centre.
bool PlaceHolds(const FRoom& Room, const FPiece& Piece, EPlace Place, FString& Why)
{
    const McpBoxSat::FFootprint& F = Piece.Foot;
    const double C = FMath::Cos(F.Yaw), S = FMath::Sin(F.Yaw);
    const FVector2D Ext(F.Half.X * FMath::Abs(C) + F.Half.Y * FMath::Abs(S), F.Half.X * FMath::Abs(S) + F.Half.Y * FMath::Abs(C));
    const FVector2D Lo = F.Center - Ext - Room.Min, Hi = Room.Max - (F.Center + Ext);
    if (Place == EPlace::Center)
    {
        const double Least = FMath::Min(FMath::Min(Lo.X, Lo.Y), FMath::Min(Hi.X, Hi.Y));
        Why = FString::Printf(TEXT("%.0f cm from the nearest wall (the centre keeps %.0f)"), Least, Room.WalkwayCm);
        return Least >= Room.WalkwayCm - 1.0;
    }
    const bool bAlongX = FMath::Abs(C) > 0.99, bAlongY = FMath::Abs(S) > 0.99;
    const double Back = bAlongX ? (C > 0.0 ? Lo.X : Hi.X) : bAlongY ? (S > 0.0 ? Lo.Y : Hi.Y) : MAX_dbl;
    const double Side = bAlongX ? FMath::Min(Lo.Y, Hi.Y) : bAlongY ? FMath::Min(Lo.X, Hi.X) : MAX_dbl;
    Why = Back == MAX_dbl ? FString(TEXT("it stands off square to the walls"))
                          : FString::Printf(TEXT("its back %.0f cm off the wall behind it, its nearer side %.0f cm off a wall"), Back, Side);
    return Back <= 5.0 && (Place != EPlace::Corner || Side <= 5.0);
}
} // namespace

bool ReadBrief(const TSharedPtr<FJsonObject>& Payload, TArray<FBriefRule>& Out, FString& Why)
{
    const TSharedPtr<FJsonObject>* Brief = nullptr;
    if (!Payload->TryGetObjectField(TEXT("brief"), Brief) || !Brief) return true;
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    for (int32 Index = 0; (*Brief)->TryGetArrayField(TEXT("items"), Items) && Items && Index < Items->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Items)[Index].IsValid() ? (*Items)[Index]->AsObject() : nullptr;
        const FString Name = Entry ? GetJsonStringField(Entry, TEXT("name"), TEXT("")) : FString();
        if (Name.IsEmpty())
        {
            Why = FString::Printf(TEXT("brief.items[%d] needs a name."), Index);
            return false;
        }
        const EPlace Place = PlaceOf(GetJsonStringField(Entry, TEXT("place"), TEXT("any")));
        if (Place != EPlace::Any) Out.Add(PlaceRule(Name, Place));
        const TSharedPtr<FJsonValue> Access = Entry->TryGetField(TEXT("access"));
        if (Access.IsValid()) Out.Add(AccessRule(Name, Access->Type == EJson::Boolean ? Access->AsBool() : Access->AsString() != TEXT("side")));
        const FString On = GetJsonStringField(Entry, TEXT("on"), TEXT(""));
        FBriefRule Rule;
        if (!On.IsEmpty() && RelationRule(Name + TEXT(" on ") + On, Rule)) Out.Add(Rule);
    }
    for (const FString& Text : McpGetStringListField(*Brief, TEXT("relations"), TEXT("")))
    {
        FBriefRule Rule;
        if (!RelationRule(Text, Rule))
        {
            Why = FString::Printf(TEXT("brief.relations '%s' is no rule: write A near B within 80, A facing B (within 1-90 degrees) or A on B."), *Text);
            return false;
        }
        Out.Add(Rule);
    }
    return true;
}

TArray<FBriefRule> RulesOf(const TSharedPtr<FJsonObject>& Payload, const TArray<AActor*>* Audited, const TSet<AActor*>* Front)
{
    TArray<FBriefRule> Out;
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    for (int32 Index = 0; !Audited && Payload->TryGetArrayField(TEXT("items"), Items) && Items && Index < Items->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Items)[Index].IsValid() ? (*Items)[Index]->AsObject() : nullptr;
        const FString Name = Entry ? GetJsonStringField(Entry, TEXT("name"), TEXT("")) : FString();
        const FString On = Entry ? GetJsonStringField(Entry, TEXT("on"), TEXT("")) : FString();
        if (Name.IsEmpty()) continue;
        FBriefRule Rule;
        if (!On.IsEmpty() && RelationRule(Name + TEXT(" on ") + On, Rule)) Out.Add(Rule);
        if (!On.IsEmpty()) continue;
        const EPlace Place = PlaceOf(GetJsonStringField(Entry, TEXT("place"), TEXT("any")));
        if (Place != EPlace::Any) Out.Add(PlaceRule(Name, Place));
        // A floor piece is walked to at its front unless asked side (compile_interior's default).
        const TSharedPtr<FJsonValue> Access = Entry->TryGetField(TEXT("access"));
        Out.Add(AccessRule(Name, !Access.IsValid() || (Access->Type == EJson::Boolean ? Access->AsBool() : Access->AsString() != TEXT("side"))));
    }
    // audit_interior: each piece judged walked to at its front when named in frontAccess, else at a side.
    for (AActor* Actor : Audited ? *Audited : TArray<AActor*>()) Out.Add(AccessRule(Actor->GetActorLabel(), Front && Front->Contains(Actor)));
    for (const FString& Text : McpGetStringListField(Payload, TEXT("relations"), TEXT("")))
    {
        FBriefRule Rule;
        if (RelationRule(Text, Rule)) Out.Add(Rule);
    }
    return Out;
}

TArray<FBriefRule> PinBrief(UWorld* World, const FRoom& Room, const TSharedPtr<FJsonObject>& Payload, const TArray<FBriefRule>& Given)
{
    const FString Floor = GetJsonStringField(Payload, TEXT("roomActor"), TEXT(""));
    const FString Key = (World ? World->GetOutermost()->GetName() : FString()) + TEXT("|") +
                        (Floor.IsEmpty() ? FString::Printf(TEXT("%.0f,%.0f,%.0f,%.0f"), Room.Min.X, Room.Min.Y, Room.Max.X, Room.Max.Y) : Floor);
    if (GetJsonBoolField(Payload, TEXT("briefReset"), false)) Pins.Remove(Key);
    TArray<FBriefRule>& Pinned = Pins.FindOrAdd(Key);
    for (const FBriefRule& Rule : Given)
    {
        if (!Pinned.ContainsByPredicate([&](const FBriefRule& Had) { return Had.Text == Rule.Text; })) Pinned.Add(Rule);
    }
    return Pinned;
}

TArray<FBriefCheck> Entail(const TArray<FBriefRule>& Brief, const TArray<FBriefRule>& Checked, const FLayoutSpec* Spec, const TArray<FAsked>* Asked, double Seconds)
{
    TArray<FBriefCheck> Out;
    const double Ends = FPlatformTime::Seconds() + Seconds; // the model's proofs together
    const auto FloorOf = [Asked](const FString& Name) {
        const FAsked* Found = Asked ? Asked->FindByPredicate([&](const FAsked& One) { return One.Name == Name; }) : nullptr;
        return Found ? Found->Floor : INDEX_NONE;
    };
    for (const FBriefRule& Rule : Brief)
    {
        FBriefCheck& Check = Out.AddDefaulted_GetRef();
        Check.Rule = Rule;
        Check.Decided = TEXT("lattice");
        const FBriefRule* Same = Checked.FindByPredicate([&](const FBriefRule& One) { return Entails(One, Rule); });
        const FBriefRule* Kin = Checked.FindByPredicate([&](const FBriefRule& One) { return One.Kind == Rule.Kind && One.A == Rule.A && One.B == Rule.B; });
        Check.bEntailed = Same != nullptr;
        Check.AsChecked = Same ? Same->Text : Kin ? Kin->Text : FString(TEXT("dropped"));
        if (Check.bEntailed || !Spec) continue;
        // Not on the lattice: on the model of the laid room, does any layout hold every rule checked and break it?
        FLayoutSpec Trial = *Spec;
        const int32 A = FloorOf(Rule.A), B = FloorOf(Rule.B);
        if (Rule.Kind == TEXT("place") && A != INDEX_NONE)
        {
            Trial.Break.Item = A;
            Trial.Break.Place = Rule.Place;
        }
        else if ((Rule.Kind == TEXT("near") || Rule.Kind == TEXT("facing")) && A != INDEX_NONE && B != INDEX_NONE && A != B)
        {
            Trial.Break.Relation = {A, B, Rule.Kind, Rule.Within, Rule.Kind == TEXT("facing") ? Rule.Within : 45.0, Rule.Text};
        }
        else continue; // access and on lie outside the layout model: the lattice decides
        const double Left = Ends - FPlatformTime::Seconds();
        const EOutcome Found = Left > 0.5 ? Breaks(Trial, FMath::Min(5.0, Left)) : EOutcome::Timeout;
        Check.bEntailed = Found == EOutcome::Impossible;
        Check.Decided = Found == EOutcome::Impossible || Found == EOutcome::Layout ? TEXT("model") : TEXT("undecided");
    }
    return Out;
}

void JudgeBrief(UWorld* World, const FRoom& Room, const TArray<AActor*>& Actors, const TArray<AActor*>& Obstacles, TArray<FBriefCheck>& Checks, FVerdict& Verdict)
{
    Verdict.Tally.Add(TEXT("brief"), FIntPoint(0, 0));
    const auto Find = [&Actors](const FString& Name) {
        AActor* const* Found = Actors.FindByPredicate([&](const AActor* One) { return One->GetActorLabel() == Name || One->GetName() == Name; });
        return Found ? *Found : nullptr;
    };
    // Reach as the brief asks it: at the front of each piece it wants walked to at its front, at a side for the rest.
    TSet<AActor*> Front;
    for (const FBriefCheck& Check : Checks)
    {
        if (Check.Rule.Kind == TEXT("access") && Check.Rule.bFront && Find(Check.Rule.A)) Front.Add(Find(Check.Rule.A));
    }
    const FNavCheck Nav = Checks.ContainsByPredicate([](const FBriefCheck& C) { return C.Rule.Kind == TEXT("access"); }) ? NavReach(Room, Actors, Obstacles, Front) : FNavCheck();
    for (FBriefCheck& Check : Checks)
    {
        const FBriefRule& Rule = Check.Rule;
        AActor* A = Find(Rule.A);
        AActor* B = Rule.B.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Rule.B, true);
        FString Actual = TEXT("no such piece stands in the room");
        bool bHolds = false;
        if (A && Rule.Kind == TEXT("place")) bHolds = PlaceHolds(Room, PieceOf(*A), Rule.Place, Actual);
        else if (A && Rule.Kind == TEXT("access"))
        {
            const int32 Index = Actors.IndexOfByKey(A);
            bHolds = Nav.Why.IsEmpty() && Nav.Reached.IsValidIndex(Index) && Nav.Reached[Index];
            Actual = !Nav.Why.IsEmpty() ? Nav.Why : bHolds ? FString(TEXT("reached on the nav mesh")) : Nav.Reasons.IsValidIndex(Index) ? Nav.Reasons[Index] : FString();
        }
        else if (A && B && Rule.Kind == TEXT("facing"))
        {
            // Its line ahead meets the other, and the other's centre lies within the brief's degrees of its front.
            const FPiece From = PieceOf(*A), To = PieceOf(*B);
            double Off = 0.0;
            const bool bLine = McpBoxSat::Faces(From.Foot, To.Foot, -1.0, Off); // no grace: the line ahead alone
            const double Angle = FMath::RadiansToDegrees(Off);
            bHolds = bLine && Angle <= Rule.Within + 0.5;
            Actual = FString::Printf(TEXT("its line ahead %s it, the other's centre %.0f degrees off its front"), bLine ? TEXT("meets") : TEXT("misses"), Angle);
        }
        else if (A && B)
        {
            TSharedPtr<FJsonObject> Next;
            bHolds = McpRelations::JudgePair(World, A, Rule.Kind, B, Rule.Kind == TEXT("near") ? Rule.Within : -1.0, Actual, Next);
        }
        Check.Holds = bHolds ? 1 : 0;
        Verdict.Note(TEXT("brief"), bHolds, Rule.Text + TEXT(": ") + Actual);
    }
}

FString BriefReply(FJsonObject& Result, const TArray<FBriefCheck>& Checks)
{
    if (Checks.Num() == 0) return FString();
    TArray<TSharedPtr<FJsonValue>> Loose;
    TArray<FString> Said;
    for (const FBriefCheck& Check : Checks)
    {
        if (Check.bEntailed) continue;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("rule"), Check.Rule.Text);
        Row->SetStringField(TEXT("asChecked"), Check.AsChecked);
        Row->SetStringField(TEXT("decided"), Check.Decided);
        if (Check.Holds >= 0) Row->SetBoolField(TEXT("holds"), Check.Holds == 1);
        Loose.Add(MakeShared<FJsonValueObject>(Row));
        Said.Add(FString::Printf(TEXT("%s (checked as %s%s)"), *Check.Rule.Text, *Check.AsChecked, Check.Holds < 0 ? TEXT("") : Check.Holds ? TEXT("; holds as laid") : TEXT("; broken as laid")));
    }
    const TSharedPtr<FJsonObject> Brief = MakeShared<FJsonObject>();
    Brief->SetNumberField(TEXT("rules"), Checks.Num());
    Brief->SetNumberField(TEXT("entailed"), Checks.Num() - Loose.Num());
    Brief->SetArrayField(TEXT("loosened"), Loose);
    Result.SetObjectField(TEXT("brief"), Brief);
    return Said.Num() == 0 ? FString()
                           : FString::Printf(TEXT(" The rules checked loosen %d of the brief's: %s."), Said.Num(), *FString::Join(Said, TEXT("; ")));
}
} // namespace McpInterior
