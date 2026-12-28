// Copyright (c) 2025 EngineWire Contributors
//
// (include "opening.txt") in a script (McpScript.h): the statements of that file stand in its place before anything is checked, so
// they are held to all that lines sent with the call are. Of what real scripts held 27 % had been sent before, word for word:
// the steps that begin every test of a game. What a name is bound to before it, the file reads; what the file binds is there after it,
// but for one whose value a name takes ((let made (include "make.txt"))): that one keeps its names to itself.

#include "Domains/Scripts/McpScript.h"

#include "Domains/Scripts/Values/McpScriptForms.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpScript
{
namespace ScriptFileParts
{
constexpr int32 LinesPerFile = 1000000; // a form's line tells its file too: that many times the file's place in Names, from 1
constexpr int32 MaxNames = 1000;
constexpr int32 MaxDepth = 4;           // files that include files
constexpr int32 MaxChars = 1000000;     // of all files of one script, one named twice counted twice

// Of every file a script has taken since the editor began: a run that waits still names its own while another is checked.
TArray<FString>& Names()
{
    static TArray<FString> Taken;
    return Taken;
}

void OfFile(McpGraphCode::FSExpr& Form, int32 File)
{
    Form.Line = File * LinesPerFile + Form.Line % LinesPerFile;
    for (McpGraphCode::FSExpr& Item : Form.Items)
    {
        OfFile(Item, File);
    }
}

// Whether Form binds what a file gives, (let d (include "read.txt")), or returns it as a statement of a script or a file.
bool TakesFile(const McpGraphCode::FSExpr& Form, bool bSteps)
{
    return ((HeadIs(Form, TEXT("let")) && Form.Items.Num() == 3) || (bSteps && HeadIs(Form, TEXT("return")) && Form.Items.Num() == 2)) && HeadIs(Form.Items.Last(), TEXT("include"));
}

// bSteps: Forms are the statements of a script or of a file, not the inside of one.
bool Splice(TArray<McpGraphCode::FSExpr>& Forms, int32 Depth, int32& Chars, FString& OutError, FString& OutCode, bool bSteps)
{
    using McpGraphCode::FSExpr;
    for (int32 At = 0; At < Forms.Num(); ++At)
    {
        if (TakesFile(Forms[At], bSteps))
        {
            TArray<FSExpr> Steps = {Forms[At].Items.Pop()};
            if (!Splice(Steps, Depth, Chars, OutError, OutCode, true))
            {
                return false;
            }
            if (Steps.Num() == 0 || !HeadIs(Steps.Last(), TEXT("return")) || Steps.Last().Items.Num() != 2)
            {
                OutCode = TEXT("SCRIPT_INVALID");
                OutError = FString::Printf(TEXT("Line %s: that file gives no value: end it with (return ...), or include it as a statement."), *LineOf(Forms[At].Line));
                return false;
            }
            const FSExpr Given = Steps.Pop().Items[1];
            if (HeadIs(Forms[At], TEXT("let")))
            {
                // Its statements stand in a block of the let's own, (let d step ... value): of two files that each bind an a, the second
                // wrote over the first one's value.
                Forms[At].Tag = FileBlock;
                Forms[At].Items.Append(Steps);
                Forms[At].Items.Add(Given);
                continue;
            }
            Forms[At].Items.Add(Given); // the return: they stand before it, and nothing comes after
            Forms.Insert(Steps, At);
            At += Steps.Num();
            continue;
        }
        if (!HeadIs(Forms[At], TEXT("include")))
        {
            if (!Splice(Forms[At].Items, Depth, Chars, OutError, OutCode, false))
            {
                return false;
            }
            continue;
        }
        const auto Fail = [&](const TCHAR* Code, const FString& Why)
        {
            OutCode = Code;
            OutError = FString::Printf(TEXT("Line %s: %s"), *LineOf(Forms[At].Line), *Why);
            return false;
        };
        const TArray<FSExpr>& Items = Forms[At].Items;
        if (Items.Num() != 2 || Items[1].Type != FSExpr::EType::String || Items[1].Text.TrimStartAndEnd().IsEmpty())
        {
            return Fail(TEXT("SCRIPT_INVALID"), TEXT("(include \"opening.txt\") names one file, as text: under Saved/Imports, or by its path in the project."));
        }
        if (!McpCapabilityPrincipal::ActiveRequestHoldsScope(EMcpCapabilityScope::Read))
        {
            return Fail(TEXT("SCOPE_NOT_GRANTED"), TEXT("(include ...) needs the Read scope."));
        }
        // As read_output_file: those folders lie under none of the paths such a caller is held to.
        if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
        {
            return Fail(TEXT("PATH_NOT_PERMITTED"), TEXT("(include ...) reads the project's Saved folder, which lies under none of the caller's allowed paths."));
        }
        if (Depth >= MaxDepth)
        {
            return Fail(TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("%s is included %d files deep: does one include itself?"), *Items[1].Text, Depth + 1));
        }
        FString Path = Items[1].Text.TrimStartAndEnd(), Full, Root, Code, Why, Text;
        Path = Path.Contains(TEXT("/")) || Path.Contains(TEXT("\\")) ? Path : TEXT("Saved/Imports/") + Path;
        if (!McpSystemControlHandlers::ResolveOutputFile(Path, Full, Root, Code, Why, /*bToRead=*/true))
        {
            return Fail(*Code, Why);
        }
        // Allow four UTF-8 bytes per remaining character plus a BOM, then check the actual decoded length.
        TArray<uint8> Bytes;
        int64 Size = 0;
        const bool bRead = McpSystemControlHandlers::ReadOutputBytes(Full, 4LL * (MaxChars - Chars) + 4, Bytes, Size);
        if (bRead && Bytes.Num()) FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
        if (!bRead || Text.Len() > MaxChars - Chars)
        {
            return Fail(TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("%s could not be read, or the files of this script hold more than %d characters."), *Path, MaxChars));
        }
        Chars += Text.Len();
        const FString Name = FPaths::GetCleanFilename(Path);
        TArray<FSExpr> Read;
        if (!McpGraphCode::ParseScript(Text, Read, Why))
        {
            return Fail(TEXT("SCRIPT_PARSE_ERROR"), FString::Printf(TEXT("%s: %s"), *Name, *Why));
        }
        const int32 File = Names().Num() < MaxNames || Names().Contains(Name) ? Names().AddUnique(Name) + 1 : 0;
        for (FSExpr& Form : Read)
        {
            OfFile(Form, File);
        }
        if (!Splice(Read, Depth + 1, Chars, OutError, OutCode, bSteps))
        {
            return false;
        }
        Forms.RemoveAt(At);
        Forms.Insert(Read, At);
        At += Read.Num() - 1;
    }
    return true;
}
} // namespace ScriptFileParts

FString LineOf(int32 Line)
{
    using namespace ScriptFileParts;
    const int32 File = Line / LinesPerFile;
    return Names().IsValidIndex(File - 1) ? FString::Printf(TEXT("%d of %s"), Line % LinesPerFile, *Names()[File - 1]) : FString::FromInt(Line % LinesPerFile);
}

bool SpliceFiles(TArray<McpGraphCode::FSExpr>& Forms, FString& OutError, FString& OutCode)
{
    int32 Chars = 0;
    return ScriptFileParts::Splice(Forms, 0, Chars, OutError, OutCode, true);
}
} // namespace McpScript
