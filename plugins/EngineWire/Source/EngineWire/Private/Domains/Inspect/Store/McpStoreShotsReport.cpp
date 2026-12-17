// Copyright (c) 2025 EngineWire Contributors
// compile_store_shots' likeness of views and its report: the subjects covered, the solver, the manifest, and the new set
// put in place of the earlier one (McpStoreShotsViews.h).
#include "Domains/Inspect/Store/McpStoreShotsViews.h"

#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpStoreShots::Views
{
TArray<TArray<double>> Likeness(const TArray<FSubject>& Subjects, const TArray<FCandidate>& Views)
{
    // Likeness of views: direction and place.
    TArray<TArray<double>> Similarity;
    FBox Scene(ForceInit);
    for (const FSubject& Subject : Subjects)
    {
        Scene += Subject.Box;
    }
    const double PlaceScale = FMath::Max(1.0, SimilarPlace * Scene.GetExtent().Size() * 3.0);
    const double TurnScale = FMath::DegreesToRadians(SimilarTurn);
    Similarity.SetNum(Views.Num());
    for (int32 V = 0; V < Views.Num(); ++V)
    {
        Similarity[V].SetNumUninitialized(Views.Num());
        const FVector Dir = Views[V].Rotation.Vector();
        for (int32 U = 0; U < Views.Num(); ++U)
        {
            const double Turn = FMath::Acos(FMath::Clamp(FVector::DotProduct(Dir, Views[U].Rotation.Vector()), -1.0, 1.0)) / TurnScale;
            const double Place = FVector::Dist(Views[V].Location, Views[U].Location) / PlaceScale;
            Similarity[V][U] = FMath::Exp(-0.5 * (Turn * Turn + Place * Place));
        }
    }
    return Similarity;
}

TArray<TSharedPtr<FJsonValue>> CoveredRows(const TArray<FSubject>& Subjects, const FSelection& Selection)
{
    TArray<TSharedPtr<FJsonValue>> Covered;
    for (int32 I = 0; I < Subjects.Num(); ++I)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("subject"), Subjects[I].Label);
        Row->SetNumberField(TEXT("weight"), Subjects[I].Weight);
        Row->SetNumberField(TEXT("covered"), Rounded(Selection.Covered.IsValidIndex(I) ? Selection.Covered[I] : 0.0));
        Covered.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Covered;
}

TSharedPtr<FJsonObject> SolverReport(const FSelection& Selection, const FProblem& Problem, int32 Candidates, int32 Rejected)
{
    TSharedPtr<FJsonObject> Solver = MakeShared<FJsonObject>();
    Solver->SetStringField(TEXT("method"), TEXT("lazy greedy over a monotone submodular objective (probabilistic coverage + facility location + modular grade)"));
    Solver->SetNumberField(TEXT("value"), Rounded(Selection.Value));
    Solver->SetNumberField(TEXT("bound"), Rounded(Selection.Bound));
    Solver->SetNumberField(TEXT("certifiedRatio"), Rounded(Selection.Certified));
    Solver->SetNumberField(TEXT("guarantee"), Rounded(1.0 - FMath::Exp(-1.0)));
    Solver->SetNumberField(TEXT("candidates"), Candidates);
    Solver->SetNumberField(TEXT("rejected"), Rejected);
    Solver->SetNumberField(TEXT("evaluations"), Selection.Evaluations);
    Solver->SetNumberField(TEXT("graded"), Selection.Graded);
    Solver->SetNumberField(TEXT("diversity"), Problem.Diversity);
    Solver->SetNumberField(TEXT("quality"), Problem.Quality);
    return Solver;
}

bool IsShotOf(const FString& File, const FString& Name)
{
    const FString Base = FPaths::GetBaseFilename(File);
    if (!Base.StartsWith(Name + TEXT("_"), McpFileNameCase) || Base.Len() == Name.Len() + 1)
    {
        return false;
    }
    for (int32 I = Name.Len() + 1; I < Base.Len(); ++I)
    {
        if (!FChar::IsDigit(Base[I]))
        {
            return false;
        }
    }
    return true;
}

// The manifest: every shot's pose, so the set can be drawn again after the level changes. False when it could not be
// written (OutError says why), as the project writer refuses a link on the way; OutPath is where it was written either way.
bool WriteManifest(const FString& Folder, const FString& Name, const FString& Level, const FIntPoint& Size, const TArray<TSharedPtr<FJsonValue>>& Shots,
                   FString& OutPath, FString& OutError)
{
    TSharedPtr<FJsonObject> Manifest = MakeShared<FJsonObject>();
    Manifest->SetStringField(TEXT("name"), Name);
    Manifest->SetStringField(TEXT("level"), Level);
    Manifest->SetNumberField(TEXT("width"), Size.X);
    Manifest->SetNumberField(TEXT("height"), Size.Y);
    Manifest->SetArrayField(TEXT("shots"), Shots);
    FString Text;
    const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
    FJsonSerializer::Serialize(Manifest.ToSharedRef(), Writer);
    OutPath = Folder / (Name + TEXT(".json"));
    return McpWriteProjectText(OutPath, Text, OutError);
}

FString StagingFolder(const FString& Folder, const FString& Name)
{
    return Folder / (Name + TEXT(".mcpnew"));
}

void Unstage(const FString& Staging, const TArray<FString>& Staged)
{
    for (const FString& File : Staged)
    {
        FString Why; // a link put on the way since the write would carry the delete out of the staging folder
        if (!File.IsEmpty() && McpValidateProjectSnapshotFilePath(File, Why))
        {
            IFileManager::Get().Delete(*File, false, true, true);
        }
    }
    FString Why;
    if (McpValidateProjectSnapshotFilePath(Staging, Why))
    {
        IFileManager::Get().DeleteDirectory(*Staging, false, false); // only when nothing else is left in it
    }
}

bool PutInPlace(const FString& Folder, const FString& Name, const TArray<FString>& Earlier, const TArray<FString>& Staged, FString& OutError)
{
    // Checked again just before anything moves: a link put on the way since the folder was resolved would carry the
    // moves and deletes below out of the project.
    if (!McpValidateProjectSnapshotFilePath(Folder, OutError))
    {
        Unstage(StagingFolder(Folder, Name), Staged); // each file and the folder checked again before it goes
        return false;
    }
    IFileManager& Disk = IFileManager::Get();
    TArray<FString> Old = Earlier, Kept, Placed, NotBack;
    if (Disk.FileExists(*(Folder / (Name + TEXT(".json")))))
    {
        Old.Add(Folder / (Name + TEXT(".json")));
    }
    bool bMoved = true;
    for (int32 I = 0; bMoved && I < Old.Num(); ++I) // each earlier file kept beside itself until the new set is in
    {
        bMoved = Disk.Move(*(Old[I] + TEXT(".mcpold")), *Old[I], true, true);
        if (bMoved)
        {
            Kept.Add(Old[I]);
        }
    }
    for (int32 I = 0; bMoved && I < Staged.Num(); ++I)
    {
        const FString Target = Folder / FPaths::GetCleanFilename(Staged[I]);
        bMoved = Disk.Move(*Target, *Staged[I], true, true);
        if (bMoved)
        {
            Placed.Add(Target);
        }
    }
    for (int32 I = 0; !bMoved && I < Placed.Num(); ++I) // a failed move leaves none of the new set in the folder
    {
        Disk.Delete(*Placed[I], false, true, true);
    }
    for (const FString& File : Kept)
    {
        if (bMoved)
        {
            Disk.Delete(*(File + TEXT(".mcpold")), false, true, true);
        }
        else if (!Disk.Move(*File, *(File + TEXT(".mcpold")), true, true))
        {
            NotBack.Add(File + TEXT(".mcpold"));
        }
    }
    Unstage(StagingFolder(Folder, Name), Staged);
    if (!bMoved)
    {
        OutError = FString::Printf(TEXT("the new shots could not be moved into %s, so the earlier set is kept%s"), *Folder,
                                   NotBack.Num() > 0 ? *FString::Printf(TEXT(" (as %s: rename them back)"), *FString::Join(NotBack, TEXT(", "))) : TEXT(""));
    }
    return bMoved;
}
} // namespace McpStoreShots::Views
