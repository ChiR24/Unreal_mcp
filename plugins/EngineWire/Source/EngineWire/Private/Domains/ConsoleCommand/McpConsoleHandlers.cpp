#include "Core/Compatibility/McpVersionCompatibility.h"  // MUST BE FIRST - Version compatibility macros
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Domains/ConsoleCommand/McpConsolePrivate.h"
#include "Domains/ConsoleCommand/McpConsoleRefusal.h"
#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Core/Requests/McpLogCapture.h"
#include "Domains/Log/McpLogReaders.h"
#include "Dom/JsonObject.h"

#include "CoreGlobals.h"
#include "Editor/UnrealEd/Public/Editor.h"
#include "Engine/Player.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
// FStringOutputDevice moved into its own header after 5.0; on 5.0 it is
// declared in Containers/UnrealString.h.
#if __has_include("Misc/StringOutputDevice.h")
#include "Misc/StringOutputDevice.h"
#else
#include "Containers/UnrealString.h"
#endif

DEFINE_LOG_CATEGORY(LogMcpConsoleHandlers);

// Cap on each captured text in the reply (output, log), after LeanConsoleText.
constexpr int32 kMaxConsoleOutputChars = 4096;

namespace
{
constexpr int32 kMaxConsoleLines = 30;
constexpr int32 kMaxConsoleShape = 3;

// What a command printed, kept lean: `scalability 0` echoed ~6 KB of "Set CVar [[name:value]]" lines, with an
// "Applying CVar settings from Section ..." line between each group of them. Of the lines that open with the same two
// words only the first kMaxConsoleShape are kept, wherever they fall, at most kMaxConsoleLines lines in all, and an
// Error: or Warning: line (the handler marks the engine's) past that limit too; each gap is counted where it was
// cut. Kept lines get read_log's per-line sanitizer before the text is cut to kMaxConsoleOutputChars, so a cut never
// leaves part of an identity the sanitizer would have hidden. A Filter keeps only the lines holding it (case ignored)
// before any of that, and says how many it left out: in a busy level au.DumpActiveSounds printed over 40 lines and
// the sound asked about fell past the first 30.
FString LeanConsoleText(const FString& Text, const FString& Filter)
{
    TArray<FString> Lines;
    Text.ParseIntoArrayLines(Lines, false);
    TArray<FString> Kept;
    TMap<FString, int32> Shapes;
    int32 Shown = 0;
    int32 Skipped = 0;
    int32 Unmatched = 0;
    auto NoteSkipped = [&Kept, &Skipped]()
    {
        if (Skipped > 0)
        {
            Kept.Add(FString::Printf(TEXT("(+%d more lines)"), Skipped));
            Skipped = 0;
        }
    };
    for (const FString& Line : Lines)
    {
        if (!Filter.IsEmpty() && !Line.Contains(Filter))
        {
            ++Unmatched;
            continue;
        }
        TArray<FString> Words;
        Line.ParseIntoArrayWS(Words);
        const int32 Seen = ++Shapes.FindOrAdd(Words.Num() < 2 ? Line : Words[0] + TEXT(" ") + Words[1]);
        const bool bProblem = Line.StartsWith(TEXT("Error: ")) || Line.StartsWith(TEXT("Warning: "));
        if (Seen > kMaxConsoleShape || (Shown >= kMaxConsoleLines && !bProblem))
        {
            ++Skipped;
            continue;
        }
        NoteSkipped();
        Kept.Add(EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(Line));
        ++Shown;
    }
    NoteSkipped();
    if (Unmatched > 0)
    {
        Kept.Add(FString::Printf(TEXT("(%d lines without \"%s\" left out)"), Unmatched, *Filter));
    }
    FString Lean = FString::Join(Kept, TEXT("\n"));
    if (Lean.Len() > kMaxConsoleOutputChars)
    {
        // Never split a UTF-16 surrogate pair (high surrogates: 0xD800-0xDBFF).
        const uint16 Last = static_cast<uint16>(Lean[kMaxConsoleOutputChars - 1]);
        Lean = Lean.Left(Last >= 0xD800 && Last <= 0xDBFF ? kMaxConsoleOutputChars - 1 : kMaxConsoleOutputChars);
    }
    return Lean;
}
} // namespace

namespace ConsoleCommandSecurity
{
    // One canonical console-command policy, generated from the TypeScript typed
    // rule data by scripts/generate-native-headers.ts. The
    // handwritten block lists were removed; this namespace now consumes the
    // generated arrays so both transports share one fail-closed policy.
    #include "Domains/ConsoleCommand/McpConsolePolicy.generated.h"

    // Fail-closed guard: if the policy generator emits empty arrays (broken
    // build, stale header, or hand-edit), every check below silently allows
    // everything. These asserts make that impossible at compile time.
    static_assert(UE_ARRAY_COUNT(McpGeneratedConsoleCommandPolicy::BLOCKED_COMMANDS) > 0,
        "Generated console-command policy must define at least one BLOCKED_COMMAND");
    static_assert(UE_ARRAY_COUNT(McpGeneratedConsoleCommandPolicy::RESTRICTED_COMMANDS) > 0,
        "Generated console-command policy must define at least one RESTRICTED_COMMAND");
    static_assert(UE_ARRAY_COUNT(McpGeneratedConsoleCommandPolicy::FORBIDDEN_TOKENS) > 0,
        "Generated console-command policy must define at least one FORBIDDEN_TOKEN");

    static bool ContainsUnsafeSeparator(const FString& Command)
    {
        for (const TCHAR* const Separator : McpGeneratedConsoleCommandPolicy::UNSAFE_SEPARATORS)
        {
            if (Command.Contains(Separator))
            {
                return true;
            }
        }
        return false;
    }

    // Mirror UE's FParse::Command name matching. The engine accepts a
    // command-name match when the name is a case-insensitive prefix AND the
    // next character is non-alphanumeric (or end of string). The old
    // ParseIntoArrayWS + exact-Equals tokenizer only split on whitespace,
    // so appending a non-whitespace non-alnum char (e.g. "quit.") bypassed
    // the block while UE's exec still matched and ran "quit".
    static bool CommandNameMatches(const FString& LowerCommand, const TCHAR* Name)
    {
        const int32 NameLen = FCString::Strlen(Name);
        if (NameLen == 0 || LowerCommand.Len() < NameLen)
        {
            return false;
        }
        for (int32 i = 0; i < NameLen; ++i)
        {
            const TCHAR CmdCh = LowerCommand[i];
            const TCHAR NameCh = Name[i];
            const TCHAR CmdLower = (CmdCh >= 'A' && CmdCh <= 'Z') ? (CmdCh + ('a' - 'A')) : CmdCh;
            const TCHAR NameLower = (NameCh >= 'A' && NameCh <= 'Z') ? (NameCh + ('a' - 'A')) : NameCh;
            if (CmdLower != NameLower)
            {
                return false;
            }
        }
        if (LowerCommand.Len() > NameLen)
        {
            const TCHAR NextChar = LowerCommand[NameLen];
            const bool bIsAlnum = (NextChar >= '0' && NextChar <= '9') ||
                (NextChar >= 'A' && NextChar <= 'Z') || (NextChar >= 'a' && NextChar <= 'z');
            if (bIsAlnum)
            {
                return false;
            }
        }
        return true;
    }

    static bool IsListedCommandName(const FString& Command, const TCHAR* const* Names, int32 Count)
    {
        for (int32 Index = 0; Index < Count; ++Index)
        {
            if (CommandNameMatches(Command, Names[Index]))
            {
                return true;
            }
        }
        return false;
    }

    bool IsBlockedAlone(const FString& Command)
    {
        FString LowerCommand = Command.TrimStartAndEnd().ToLower();
        if (LowerCommand.IsEmpty())
        {
            return false;
        }

        if (ContainsUnsafeSeparator(LowerCommand))
        {
            return true;
        }

        // Prefix-match against the full lowercased command string instead
        // of splitting on whitespace. CommandNameMatches mirrors UE's
        // FParse::Command so "quit." and "quit=x" are blocked just like "quit".
        if (IsListedCommandName(LowerCommand, McpGeneratedConsoleCommandPolicy::BLOCKED_COMMANDS, UE_ARRAY_COUNT(McpGeneratedConsoleCommandPolicy::BLOCKED_COMMANDS)) ||
            IsListedCommandName(LowerCommand, McpGeneratedConsoleCommandPolicy::RESTRICTED_COMMANDS, UE_ARRAY_COUNT(McpGeneratedConsoleCommandPolicy::RESTRICTED_COMMANDS)) ||
            IsListedCommandName(LowerCommand, McpGeneratedConsoleCommandPolicy::FORBIDDEN_COMMAND_NAMES, UE_ARRAY_COUNT(McpGeneratedConsoleCommandPolicy::FORBIDDEN_COMMAND_NAMES)))
        {
            return true;
        }

        for (const TCHAR* Token : McpGeneratedConsoleCommandPolicy::FORBIDDEN_TOKENS)
        {
            if (LowerCommand.Contains(Token))
            {
                return true;
            }
        }

        return false;
    }
}

bool UEngineWireSubsystem::HandleConsoleCommandAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    if (!IsInGameThread())
    {
        SendAutomationResponse(RequestingSocket, RequestId, false,
            TEXT("Console command execution requires the game thread"),
            nullptr, TEXT("WRONG_THREAD"));
        return true;
    }

    FString LowerAction = Action.ToLower();

    UE_LOG(LogMcpConsoleHandlers, Verbose, TEXT("HandleConsoleCommandAction: %s"), *LowerAction);

    if (LowerAction == TEXT("console_command"))
    {
        if (!Payload.IsValid())
        {
            SendAutomationResponse(RequestingSocket, RequestId, false,
                TEXT("Payload missing for console_command"), nullptr, TEXT("INVALID_PAYLOAD"));
            return true;
        }

        FString Command;
        if (!Payload->TryGetStringField(TEXT("command"), Command) || Command.TrimStartAndEnd().IsEmpty())
        {
            SendAutomationResponse(RequestingSocket, RequestId, false,
                TEXT("'command' parameter is required"), nullptr, TEXT("INVALID_ARGUMENT"));
            return true;
        }

        Command = Command.TrimStartAndEnd();

        FString Why, Code;
        if (McpConsoleRefusal(Command, Why, Code))
        {
            SendAutomationResponse(RequestingSocket, RequestId, false, Why, nullptr, Code); return true;
        }
        UWorld* World = nullptr;
        if (GEditor)
        {
            World = McpHandlerUtils::GetEditorWorld();
        }

        if (!World && GEngine)
        {
            const TArray<const FWorldContext*> Contexts = McpHandlerUtils::GetEngineWorldContexts();
            World = Contexts.Num() > 0 ? Contexts[0]->World() : nullptr;
        }

        if (!World)
        {
            SendAutomationResponse(RequestingSocket, RequestId, false,
                TEXT("No world available for console command execution"), nullptr, TEXT("NO_WORLD"));
            return true;
        }

        // Execute the command through the editor first, then engine fallback,
        // capturing bounded output into an FStringOutputDevice.
        FStringOutputDevice OutputCapture;
        OutputCapture.SetAutoEmitLineTerminator(true); // one captured line per engine Log call
        // Many commands (au.DumpActiveSounds, obj list, the stat dumps) report
        // through UE_LOG, not the device they are handed, so `output` came back
        // empty while the answer sat in the editor log. Mirror the log for the
        // duration of the Exec and return it as `log`: the lines this caller may
        // read, as read_log gives them (FMcpLogCapture).
        TUniquePtr<FMcpLogCapture> LogCapture = MakeUnique<FMcpLogCapture>();

        // The engine toggles these two and answers "not handled", so each door after the first toggled them back.
        const bool bToggledUnsaid = Command.MatchesWildcard(TEXT("stat *NamedEvents"), ESearchCase::IgnoreCase);
        bool bHandled = false;
        // While a game runs, its own commands (slomo, a cheat, an exec on its pawn, HUD or game mode) reach it only
        // through its player, as the in-game console sends them: run against the editor world, slomo came back
        // "not executed". What the game does not take still runs below as before. Blocked commands never get here.
        UWorld* PlayWorld = McpHandlerUtils::GetPlayWorld();
        APlayerController* GamePlayer = PlayWorld ? PlayWorld->GetFirstPlayerController() : nullptr;
        if (GamePlayer && GamePlayer->Player)
        {
            bHandled = GamePlayer->Player->Exec(PlayWorld, *Command, OutputCapture) || bToggledUnsaid;
        }
        if (!bHandled && GEditor)
        {
            bHandled = GEditor->Exec(World, *Command, OutputCapture) || bToggledUnsaid;
        }

        if (!bHandled && GEngine)
        {
            bHandled = GEngine->Exec(World, *Command, OutputCapture);
        }
        // A command that hands its work to another thread (au.DumpActiveSounds runs on the audio thread) logs after
        // Exec returns: the dump's last sound was missing. Wait until the log has been quiet for 60 ms, for at most half
        // a second (the capture takes another thread's line as it is logged, for a caller not held to paths).
        for (int32 Quiet = 0, Waited = 0; Quiet < 3 && Waited < 25; ++Waited)
        {
            const int32 Before = LogCapture->Num();
            FPlatformProcess::Sleep(0.02f);
            Quiet = LogCapture->Num() == Before ? Quiet + 1 : 0;
        }
        TArray<FString> Logged;
        for (const FMcpLogCapture::FLine& Line : LogCapture->TakeShown())
        {
            // An error or warning keeps its severity, as the engine's own log writes it (LeanConsoleText keeps them).
            Logged.Add((Line.Verbosity == ELogVerbosity::Error ? TEXT("Error: ") : Line.Verbosity == ELogVerbosity::Warning ? TEXT("Warning: ") : TEXT("")) + Line.Text);
        }
        LogCapture.Reset(); // off GLog before the reply is built and sent

        // Captured engine text is log text, so it gets read_log's per-line
        // sanitizer: an identity or host path the engine printed during the
        // command came back verbatim in `log` while the message was redacted.
        FString Filter;
        Payload->TryGetStringField(TEXT("filter"), Filter);
        Filter.TrimStartAndEndInline();
        // What the command printed is judged as its log lines are: a variable's value can name another team's content.
        const FString BoundedOutput = LeanConsoleText(McpLogReaders::ActiveShownText(OutputCapture.TrimStartAndEnd()), Filter);
        const FString BoundedLog = LeanConsoleText(FString::Join(Logged, TEXT("\n")).TrimStartAndEnd(), Filter);

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("command"), Command);
        Result->SetBoolField(TEXT("success"), bHandled);
        Result->SetStringField(TEXT("output"), BoundedOutput);
        if (!BoundedLog.IsEmpty())
        {
            Result->SetStringField(TEXT("log"), BoundedLog);
        }

        SendAutomationResponse(RequestingSocket, RequestId, bHandled,
            bHandled ? FString::Printf(TEXT("Command executed: %s"), *Command)
                     : FString::Printf(TEXT("Command not executed: %s"), *Command),
            Result, bHandled ? FString() : TEXT("EXEC_FAILED"));

        return true;
    }

    return false; // Not handled
}
