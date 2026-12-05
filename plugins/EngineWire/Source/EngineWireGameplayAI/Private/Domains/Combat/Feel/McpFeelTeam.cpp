// Copyright (c) 2025 EngineWire Contributors
// compile_combat_feel's teamVariable: the swing strikes only targets whose value of a variable the pawn and its targets
// share differs from the pawn's own. The recipe compares the two with the engine's own NotEqual for the type; the audit
// reads and writes the same variable on its probes, so its model strikes what the compiled graph strikes.
#include "Domains/Combat/Feel/McpFeel.h"

#include "GameFramework/Actor.h"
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

namespace {
const FProperty *Shared(const FSpec &Spec, const AActor &Pawn, const AActor &Target) {
  const FProperty *Mine = Spec.TeamVariable.IsEmpty() ? nullptr : Pawn.GetClass()->FindPropertyByName(*Spec.TeamVariable);
  const FProperty *Theirs = Mine ? Target.GetClass()->FindPropertyByName(*Spec.TeamVariable) : nullptr;
  return Theirs && Theirs->SameType(Mine) ? Mine : nullptr;
}
} // namespace

bool Rivals(const FSpec &Spec, const AActor &Pawn, const AActor &Target) {
  if (Spec.TeamVariable.IsEmpty()) {
    return true;
  }
  // The compiled graph casts each target to the target class and skips one the cast refuses, as it does one without
  // the variable.
  const FProperty *Mine = Shared(Spec, Pawn, Target);
  if (!Mine) {
    return false;
  }
  const FProperty *Theirs = Target.GetClass()->FindPropertyByName(*Spec.TeamVariable);
  return !Mine->Identical(Mine->ContainerPtrToValuePtr<void>(&Pawn), Theirs->ContainerPtrToValuePtr<void>(&Target));
}

void SetTeam(const FSpec &Spec, const AActor &Pawn, AActor &Target, bool bSame) {
  const FProperty *Mine = Shared(Spec, Pawn, Target);
  if (!Mine) {
    return;
  }
  const void *From = Mine->ContainerPtrToValuePtr<void>(&Pawn);
  void *To = Target.GetClass()->FindPropertyByName(*Spec.TeamVariable)->ContainerPtrToValuePtr<void>(&Target);
  Mine->CopySingleValue(To, From);
  if (bSame) {
    return;
  }
  if (const FIntProperty *Int = CastField<FIntProperty>(Mine)) {
    Int->SetPropertyValue(To, Int->GetPropertyValue(From) + 1);
  } else if (const FByteProperty *Byte = CastField<FByteProperty>(Mine)) {
    Byte->SetPropertyValue(To, static_cast<uint8>(Byte->GetPropertyValue(From) + 1));
  } else if (const FBoolProperty *Bool = CastField<FBoolProperty>(Mine)) {
    Bool->SetPropertyValue(To, !Bool->GetPropertyValue(From));
  } else if (const FNameProperty *Name = CastField<FNameProperty>(Mine)) {
    Name->SetPropertyValue(To, FName(Name->GetPropertyValue(From).ToString() + TEXT("Rival")));
  } else if (const FStrProperty *Str = CastField<FStrProperty>(Mine)) {
    Str->SetPropertyValue(To, Str->GetPropertyValue(From) + TEXT("Rival"));
  }
}
} // namespace McpFeel
