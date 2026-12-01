// Copyright (c) 2025 EngineWire Contributors
//
// McpAsp.h over clingo's C interface: every call reports failure by its return value and clingo_error_message, so
// no exception crosses into the engine.

#include "McpAsp.h"

#include "HAL/PlatformTime.h"

THIRD_PARTY_INCLUDES_START
#include "clingo.h"
THIRD_PARTY_INCLUDES_END

namespace McpAsp
{
namespace
{
struct FLog
{
    TArray<FString> Errors;
    TArray<FString> Warnings;
};

void OnMessage(clingo_warning_t Code, char const* Message, void* Data)
{
    FLog& Log = *static_cast<FLog*>(Data);
    (Code == clingo_warning_runtime_error ? Log.Errors : Log.Warnings).Add(FString(UTF8_TO_TCHAR(Message)).TrimStartAndEnd());
}

FString Last(const FLog& Log)
{
    const char* Message = clingo_error_message();
    const FString Said = Log.Errors.Num() > 0 ? FString::Join(Log.Errors, TEXT("\n")) : FString();
    return Said.IsEmpty() ? FString(Message ? UTF8_TO_TCHAR(Message) : TEXT("clingo failed")) : Said;
}

FString SymbolText(clingo_symbol_t Symbol)
{
    size_t Size = 0;
    if (!clingo_symbol_to_string_size(Symbol, &Size))
    {
        return FString();
    }
    TArray<char> Buffer;
    Buffer.SetNumZeroed(static_cast<int32>(Size) + 1);
    return clingo_symbol_to_string(Symbol, Buffer.GetData(), Size) ? FString(UTF8_TO_TCHAR(Buffer.GetData())) : FString();
}

FAtom AtomOf(clingo_symbol_t Symbol)
{
    FAtom Atom;
    Atom.Text = SymbolText(Symbol);
    const char* Name = nullptr;
    const clingo_symbol_t* Args = nullptr;
    size_t NumArgs = 0;
    if (clingo_symbol_type(Symbol) == clingo_symbol_type_function && clingo_symbol_name(Symbol, &Name) &&
        clingo_symbol_arguments(Symbol, &Args, &NumArgs))
    {
        Atom.Name = UTF8_TO_TCHAR(Name);
        for (size_t Index = 0; Index < NumArgs; ++Index)
        {
            Atom.Args.Add(SymbolText(Args[Index]));
        }
    }
    else
    {
        Atom.Name = Atom.Text;
    }
    return Atom;
}

bool ReadModel(const clingo_model_t* Model, TArray<FAtom>& Out)
{
    size_t Size = 0;
    if (!clingo_model_symbols_size(Model, clingo_show_type_shown, &Size))
    {
        return false;
    }
    TArray<clingo_symbol_t> Symbols;
    Symbols.SetNumUninitialized(static_cast<int32>(Size));
    if (!clingo_model_symbols(Model, clingo_show_type_shown, Symbols.GetData(), Size))
    {
        return false;
    }
    for (const clingo_symbol_t Symbol : Symbols)
    {
        Out.Add(AtomOf(Symbol));
    }
    return true;
}

// The program literal of a ground atom, 0 when the atom does not occur (it is then false in every answer set).
bool LiteralOf(clingo_control_t* Control, const FString& Atom, clingo_literal_t& Out, FLog& Log)
{
    clingo_symbol_t Symbol;
    if (!clingo_parse_term(TCHAR_TO_UTF8(*Atom), &OnMessage, &Log, 20, &Symbol))
    {
        return false;
    }
    const clingo_symbolic_atoms_t* Atoms = nullptr;
    clingo_symbolic_atom_iterator_t It;
    bool bValid = false;
    if (!clingo_control_symbolic_atoms(Control, &Atoms) || !clingo_symbolic_atoms_find(Atoms, Symbol, &It) ||
        !clingo_symbolic_atoms_is_valid(Atoms, It, &bValid))
    {
        return false;
    }
    Out = 0;
    return !bValid || clingo_symbolic_atoms_literal(Atoms, It, &Out);
}

// Search for the answer sets; the handle is open and the control ground.
void Search(clingo_solve_handle_t* Handle, const FRequest& Request, const TArray<clingo_literal_t>& Assumed,
            const TArray<FString>& Names, FResult& Result, FLog& Log)
{
    const double Deadline = FPlatformTime::Seconds() + FMath::Max(Request.BudgetSeconds, 0.01);
    int32 Counted = 0;
    bool bOptimizing = false;
    bool bLastProven = false;
    for (;;)
    {
        bool bReady = false;
        clingo_solve_handle_wait(Handle, FMath::Max(Deadline - FPlatformTime::Seconds(), 0.0), &bReady);
        if (!bReady)
        {
            clingo_solve_handle_cancel(Handle);
            Result.bTimedOut = true;
            Result.Outcome = Result.Models.Num() > 0 ? EOutcome::Sat : EOutcome::Timeout;
            return;
        }
        const clingo_model_t* Model = nullptr;
        if (!clingo_solve_handle_model(Handle, &Model))
        {
            Result.Error = Last(Log);
            return;
        }
        if (!Model)
        {
            break;
        }
        ReadModel(Model, Result.Models.AddDefaulted_GetRef());
        // Under #minimize or #maximize a model has a cost, and clasp hands over each better one as it finds it: only a
        // model proven optimal counts (one of the optimal models --opt-mode=optN enumerates). Under the default
        // --opt-mode=opt none is proven when handed over, so the search runs on until it is exhausted, which proves
        // the last one optimal.
        size_t Costs = 0;
        bLastProven = false;
        if (clingo_model_cost_size(Model, &Costs) && Costs > 0)
        {
            bOptimizing = true;
            clingo_model_optimality_proven(Model, &bLastProven);
        }
        Counted += (Costs == 0 || bLastProven) ? 1 : 0;
        if ((Request.MaxModels > 0 && Counted >= Request.MaxModels) || !clingo_solve_handle_resume(Handle))
        {
            break;
        }
    }
    clingo_solve_result_bitset_t Bits = 0;
    if (!clingo_solve_handle_get(Handle, &Bits))
    {
        Result.Error = Last(Log);
        return;
    }
    Result.Outcome = (Bits & clingo_solve_result_unsatisfiable) && Result.Models.Num() == 0 ? EOutcome::Unsat : EOutcome::Sat;
    Result.bOptimal = bOptimizing && Result.Models.Num() > 0 && (bLastProven || (Bits & clingo_solve_result_exhausted) != 0);
    const clingo_literal_t* Core = nullptr;
    size_t CoreSize = 0;
    if (Result.Outcome == EOutcome::Unsat && clingo_solve_handle_core(Handle, &Core, &CoreSize))
    {
        for (size_t Index = 0; Index < CoreSize; ++Index)
        {
            const int32 At = Assumed.IndexOfByKey(Core[Index]);
            if (At != INDEX_NONE && At < Names.Num())
            {
                Result.Core.AddUnique(Names[At]);
            }
        }
    }
}
} // namespace

FResult Solve(const FRequest& Request)
{
    FResult Result;
    FLog Log;
    TArray<FString> Args = Request.Options;
    // clasp's own model limit would count every model, the first unoptimised one under #minimize too (it then warns
    // that optimality is not guaranteed), so it is lifted and Search counts the models as MaxModels means them.
    Args.Add(TEXT("--models=0"));
    for (const TPair<FString, FString>& Constant : Request.Constants)
    {
        Args.Add(TEXT("-c"));
        Args.Add(Constant.Key + TEXT("=") + Constant.Value);
    }
    TArray<TArray<ANSICHAR>> Utf8;
    for (const FString& Arg : Args)
    {
        const FTCHARToUTF8 Converted(*Arg);
        TArray<ANSICHAR>& Bytes = Utf8.AddDefaulted_GetRef();
        Bytes.Append(Converted.Get(), Converted.Length());
        Bytes.Add('\0');
    }
    TArray<const char*> Argv;
    for (const TArray<ANSICHAR>& Bytes : Utf8)
    {
        Argv.Add(Bytes.GetData());
    }
    clingo_control_t* Control = nullptr;
    if (!clingo_control_new(Argv.GetData(), Argv.Num(), &OnMessage, &Log, 20, &Control))
    {
        Result.Error = Last(Log);
        return Result;
    }
    const double Began = FPlatformTime::Seconds();
    const clingo_part_t Base = {"base", nullptr, 0};
    TArray<clingo_literal_t> Assumed;
    TArray<FString> Names;
    bool bOk = clingo_control_add(Control, "base", nullptr, 0, TCHAR_TO_UTF8(*Request.Program)) &&
               clingo_control_ground(Control, &Base, 1, nullptr, nullptr);
    for (int32 Index = 0; bOk && Index < Request.Assume.Num() + Request.AssumeNot.Num(); ++Index)
    {
        const bool bHolds = Index < Request.Assume.Num();
        const FString& Atom = bHolds ? Request.Assume[Index] : Request.AssumeNot[Index - Request.Assume.Num()];
        clingo_literal_t Literal = 0;
        bOk = LiteralOf(Control, Atom, Literal, Log);
        if (bOk && Literal == 0 && bHolds)
        {
            // Assumed true but never derivable: unsatisfiable, with that atom alone as the conflict.
            Result.Outcome = EOutcome::Unsat;
            Result.Core.Add(Atom);
            Result.Warnings = Log.Warnings;
            clingo_control_free(Control);
            Result.GroundSeconds = FPlatformTime::Seconds() - Began;
            return Result;
        }
        if (bOk && Literal != 0)
        {
            Assumed.Add(bHolds ? Literal : -Literal);
            Names.Add(Atom);
        }
    }
    Result.GroundSeconds = FPlatformTime::Seconds() - Began;
    clingo_solve_handle_t* Handle = nullptr;
    if (bOk && clingo_control_solve(Control, clingo_solve_mode_async | clingo_solve_mode_yield, Assumed.GetData(), Assumed.Num(),
                                    nullptr, nullptr, &Handle))
    {
        Search(Handle, Request, Assumed, Names, Result, Log);
        clingo_solve_handle_close(Handle);
    }
    else
    {
        Result.Error = Last(Log);
    }
    Result.SolveSeconds = FPlatformTime::Seconds() - Began - Result.GroundSeconds;
    Result.Warnings = Log.Warnings;
    clingo_control_free(Control);
    return Result;
}
} // namespace McpAsp
