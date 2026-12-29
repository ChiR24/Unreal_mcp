// Copyright (c) 2025 EngineWire Contributors
//
// Play tests (McpPlayTests.h): what a call's statement becomes. The assertions a running game can judge are kept, each
// one it cannot is reported with why, and the id names the level, the assertions and what the test brings to the game.

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Domains/Debug/Contracts/McpContracts.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Misc/SecureHash.h"

namespace McpPlayTests
{
namespace
{
bool Mentions(const TSharedPtr<McpPratt::FNode>& Node, const TCHAR* Op)
{
    return Node.IsValid() && (Node->Op == Op || Node->Args.ContainsByPredicate([Op](const TSharedPtr<McpPratt::FNode>& Arg) { return Mentions(Arg, Op); }));
}

FString HashId(const FString& Level, TArray<FString> Expect, TArray<FString> Invariants)
{
    Expect.Sort();
    Invariants.Sort();
    const FString Key = Level + TEXT("\n") + FString::Join(Expect, TEXT("\n")) + TEXT("\n--\n") + FString::Join(Invariants, TEXT("\n"));
    const FTCHARToUTF8 Utf8(*Key);
    uint8 Hash[20];
    FSHA1::HashBuffer(Utf8.Get(), Utf8.Length(), Hash);
    return TEXT("PT_") + BytesToHex(Hash, 6).ToLower();
}
} // namespace

FSpec FromCall(const FString& Level, const TArray<FString>& Expect, const TArray<FString>& Require, const TArray<FString>& RequireVerdicts,
               const TSharedPtr<FJsonObject>& Origin)
{
    FSpec Spec;
    Spec.Level = Level;
    Spec.Origin = Origin;
    for (const FString& Text : Expect)
    {
        TSharedPtr<McpPratt::FNode> Root;
        FString Why;
        if (!McpPratt::Parse(Text, Root, Why))
        {
            Spec.Dropped.Add({Text, Why});
        }
        else if (Mentions(Root, TEXT("noWarnings")))
        {
            Spec.Dropped.Add({Text, TEXT("noWarnings reads the call's own reply, which the running game does not make")});
        }
        else if (McpContracts::ReadsEditor(*Root))
        {
            Spec.Dropped.Add({Text, TEXT("it reads the editor, not the running game")});
        }
        else
        {
            Spec.Expect.AddUnique(Text);
        }
    }
    for (int32 Index = 0; Index < Require.Num(); ++Index)
    {
        const FString Verdict = RequireVerdicts.IsValidIndex(Index) ? RequireVerdicts[Index] : FString();
        TSharedPtr<McpPratt::FNode> Root;
        FString Why;
        if (McpPratt::Parse(Require[Index], Root, Why) && McpContracts::ReadsEditor(*Root))
        {
            continue; // where the call was to run, no fact of the game
        }
        if (Verdict == TEXT("ok"))
        {
            Spec.Invariants.AddUnique(Require[Index]);
        }
        else
        {
            Spec.Dropped.Add({Require[Index], Verdict == TEXT("failed")
                ? TEXT("the call itself changed it (a precondition of the call, not a fact of its result)")
                : TEXT("it could not be judged after the call")});
        }
    }
    AssignId(Spec);
    return Spec;
}

void AssignId(FSpec& Spec)
{
    Spec.Id = HashId(Spec.Level, Spec.Expect, Spec.Invariants);
    if (Spec.Spawns.Num() + Spec.Inputs.Num() > 0)
    {
        FString Brought;
        for (const FSpawn& Each : Spec.Spawns)
        {
            Brought += Each.Class + TEXT(";");
        }
        for (const FPress& Each : Spec.Inputs)
        {
            Brought += FString::Printf(TEXT("%s@%g+%g=%g,%g;"), *(Each.Key + Each.Action), Each.At, Each.HoldSeconds, Each.Value, Each.Y);
        }
        Spec.Id += TEXT("-") + FMD5::HashAnsiString(*Brought).Left(6);
    }
}

FString WhyNotKeepable(const FString& Level)
{
    return Level.StartsWith(TEXT("/Temp/"))
        ? FString::Printf(TEXT("the open level %s was never saved, so no later run can open it: save it under a /Game path (manage_level save, "
                               "saveMode as) and make the test again"), *Level)
        : FString();
}
} // namespace McpPlayTests
