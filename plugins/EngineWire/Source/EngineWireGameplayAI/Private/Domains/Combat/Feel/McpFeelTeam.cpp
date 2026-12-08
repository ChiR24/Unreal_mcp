// Copyright (c) 2025 EngineWire Contributors
// compile_combat_feel's teamVariable: a target of the class that declares the pawn's team variable is struck only when
// its value differs from the pawn's own; any other target has no side and is struck. The recipe casts to that class and
// compares with the engine's own NotEqual for the type; the audit reads and writes the same variable on its probes, so
// its model strikes what the compiled graph strikes.
#include "Domains/Combat/Feel/McpFeel.h"

#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace McpFeel {
const FProperty *TeamProperty(const UClass &Class, const FString &Name, FString &OutWhy) {
  const FProperty *P = Class.FindPropertyByName(*Name);
  if (!P || !P->HasAnyPropertyFlags(CPF_BlueprintVisible)) {
    OutWhy = FString::Printf(TEXT("%s has no Blueprint variable named %s"), *Class.GetName(), *Name);
    return nullptr;
  }
  const FByteProperty *Byte = CastField<FByteProperty>(P);
  if (P->IsA<FIntProperty>() || P->IsA<FBoolProperty>() || P->IsA<FNameProperty>() || P->IsA<FStrProperty>() || (Byte && !Byte->Enum)) {
    return P;
  }
  OutWhy = FString::Printf(TEXT("%s.%s is a %s: a team variable is an Integer, Byte, Boolean, Name or String"), *Class.GetName(), *Name, *P->GetCPPType());
  return nullptr;
}

TPair<FString, FString> TeamDiffers(const FProperty &Team) {
  if (Team.IsA<FStrProperty>()) {
    return {TEXT("NotEqual_StrStr"), TEXT("/Script/Engine.KismetStringLibrary")};
  }
  const TCHAR *Fn = Team.IsA<FBoolProperty>() ? TEXT("NotEqual_BoolBool") : Team.IsA<FNameProperty>() ? TEXT("NotEqual_NameName")
                    : Team.IsA<FByteProperty>() ? TEXT("NotEqual_ByteByte") : TEXT("NotEqual_IntInt");
  return {Fn, TEXT("/Script/Engine.KismetMathLibrary")};
}

UClass *TeamClassOf(const FSpec &Spec, const AActor &Pawn) {
  const FProperty *Team = Spec.TeamVariable.IsEmpty() ? nullptr : Pawn.GetClass()->FindPropertyByName(*Spec.TeamVariable);
  return Team ? Team->GetOwnerClass() : nullptr;
}

UClass *PlaceableOf(UClass *Want, UClass &Pawn) {
  const auto Placeable = [](const UClass &C) {
    return !C.HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) && !FKismetEditorUtilities::IsClassABlueprintSkeleton(&C);
  };
  if (!Want || !Want->HasAnyClassFlags(CLASS_Abstract)) {
    return Want;
  }
  if (Pawn.IsChildOf(Want) && Placeable(Pawn)) {
    return &Pawn;
  }
  TArray<UClass *> Under;
  GetDerivedClasses(Want, Under, true);
  Under.RemoveAll([&Placeable](const UClass *C) { return !Placeable(*C); });
  Under.Sort([](const UClass &A, const UClass &B) { return A.GetPathName() < B.GetPathName(); });
  return Under.Num() > 0 ? Under[0] : nullptr;
}

namespace {
// The team variable when Target is of the team class.
const FProperty *Shared(const FSpec &Spec, const AActor &Pawn, const AActor &Target) {
  UClass *Side = TeamClassOf(Spec, Pawn);
  return Side && Target.IsA(Side) ? Side->FindPropertyByName(*Spec.TeamVariable) : nullptr;
}
} // namespace

bool Rivals(const FSpec &Spec, const AActor &Pawn, const AActor &Target) {
  const FProperty *Team = Shared(Spec, Pawn, Target);
  return !Team || !Team->Identical(Team->ContainerPtrToValuePtr<void>(&Pawn), Team->ContainerPtrToValuePtr<void>(&Target));
}

void SetTeam(const FSpec &Spec, const AActor &Pawn, AActor &Target, bool bSame) {
  const FProperty *Mine = Shared(Spec, Pawn, Target);
  if (!Mine) {
    return;
  }
  const void *From = Mine->ContainerPtrToValuePtr<void>(&Pawn);
  void *To = Mine->ContainerPtrToValuePtr<void>(&Target);
  Mine->CopySingleValue(To, From);
  if (bSame) {
    return;
  }
  // Any other value of the type: the next integer or byte (wrapping at the top), and for a name None or a short one,
  // since a name of more than 1023 characters stops the editor.
  if (const FIntProperty *Int = CastField<FIntProperty>(Mine)) {
    const int32 Value = Int->GetPropertyValue(From);
    Int->SetPropertyValue(To, Value == MAX_int32 ? MIN_int32 : Value + 1);
  } else if (const FByteProperty *Byte = CastField<FByteProperty>(Mine)) {
    Byte->SetPropertyValue(To, static_cast<uint8>(Byte->GetPropertyValue(From) + 1));
  } else if (const FBoolProperty *Bool = CastField<FBoolProperty>(Mine)) {
    Bool->SetPropertyValue(To, !Bool->GetPropertyValue(From));
  } else if (const FNameProperty *Name = CastField<FNameProperty>(Mine)) {
    Name->SetPropertyValue(To, Name->GetPropertyValue(From).IsNone() ? FName(TEXT("Rival")) : FName(NAME_None));
  } else if (const FStrProperty *Str = CastField<FStrProperty>(Mine)) {
    Str->SetPropertyValue(To, Str->GetPropertyValue(From) + TEXT("Rival"));
  }
}
} // namespace McpFeel
