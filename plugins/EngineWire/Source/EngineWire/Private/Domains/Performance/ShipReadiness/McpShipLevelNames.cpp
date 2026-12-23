// Copyright (c) 2025 EngineWire Contributors
//
// Where a saved file names a level (McpShipReadiness.h). The file is read as bytes, not loaded: every pin, variable, table
// row and string table entry keeps its text in it whole, so a level's name is found wherever a game may keep one, and a
// project of thousands of Blueprints is read in seconds.

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#include "Misc/PackageName.h"
#include "Serialization/MemoryReader.h"

namespace McpShipReadiness
{
FLevelTexts::FLevelTexts(const TArray<FName>& Levels)
{
    const auto IsName = [](const FString& Text) { return Text.Contains(TEXT("_")) || Text.FindLastCharByPredicate(&FChar::IsDigit) != INDEX_NONE; };
    for (const FName& Level : Levels)
    {
        FString Text = FPackageName::GetShortName(Level);
        (IsName(Text) ? Names : Words).FindOrAdd(Text).Add(Level);
        // The part before its number, which a graph puts the number behind: "L_Stage0" and "L_Stage" for L_Stage05.
        while (Text.Len() > 1 && FChar::IsDigit(Text[Text.Len() - 1]))
        {
            Text.LeftChopInline(1);
            if (IsName(Text))
            {
                Names.FindOrAdd(Text).Add(Level);
            }
        }
    }
}

void FLevelTexts::Find(const TArray<uint8>& File, TSet<FName>& OutLevels) const
{
    TSet<FName> ByWord;
    bool bOpensLevels = false;
    constexpr int32 LengthBytes = sizeof(int32);
    for (int32 At = 0; At + LengthBytes < File.Num(); ++At)
    {
        // A saved text is its length, the closing zero counted (below zero when it is wide), then its characters.
        int32 Length = 0;
        FMemory::Memcpy(&Length, File.GetData() + At, LengthBytes);
        const int32 Bytes = Length > 0 ? Length : Length > -512 ? -2 * Length : 0;
        if (Bytes < 3 || Bytes > 1024 || At + LengthBytes + Bytes > File.Num() || File[At + LengthBytes + Bytes - 1] != 0)
        {
            continue;
        }
        const TArray<uint8> Saved(File.GetData() + At, LengthBytes + Bytes);
        FMemoryReader Reader(Saved);
        FString Text;
        Reader << Text;
        if (Text.Len() != FMath::Abs(Length) - 1 || FCString::Strlen(*Text) != Text.Len())
        {
            continue;
        }
        Text = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Text));
        if (const TArray<FName>* Named = Names.Find(Text))
        {
            OutLevels.Append(*Named);
        }
        if (const TArray<FName>* Named = Words.Find(Text))
        {
            ByWord.Append(*Named);
        }
        bOpensLevels |= Text == TEXT("OpenLevel") || Text == TEXT("LoadStreamLevel");
    }
    if (bOpensLevels)
    {
        OutLevels.Append(ByWord);
    }
}
} // namespace McpShipReadiness
