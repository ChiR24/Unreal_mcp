#pragma once

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Misc/ScopeExit.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "JsonObjectConverter.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Reflection/McpPropertyReflectionPrivate.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/SoftObjectPtr.h"
#include "Foundation/BridgeHelpers/Properties/McpPropImportText.h"

/**
 * The component whose StaticMesh this property is, or null for any other property. That mesh goes through
 * SetStaticMesh: a raw write leaves KnownStaticMesh stale and the engine ensures on the next GetStaticMesh, and it
 * skips the render state an empty component needs and the physics, navigation, streaming and bounds updates. The
 * component class must own the property itself, so its container is the component: a struct member or a function
 * parameter named StaticMesh lives in another buffer (GetOwnerClass would walk up from a function to its class).
 */
static inline UStaticMeshComponent *McpStaticMeshOwner(const FProperty *Property, void *Container) {
  const UClass *Owner = Property ? Cast<UClass>(Property->GetOwnerUField()) : nullptr;
  return Owner && Owner->IsChildOf(UStaticMeshComponent::StaticClass()) &&
                 Property->GetFName() == FName(TEXT("StaticMesh"))
             ? static_cast<UStaticMeshComponent *>(Container)
             : nullptr;
}

/**
 * The skeletal mesh component whose mesh this property is (SkeletalMesh on the skinned base in 5.0, SkeletalMeshAsset
 * from 5.1), or null. That mesh goes through SetSkeletalMesh: a raw write kept the bone buffers of the mesh before, so
 * a placed character drew the new mesh from stale bone transforms (only its head showed, at its feet).
 */
static inline USkeletalMeshComponent *McpSkeletalMeshOwner(const FProperty *Property, void *Container) {
  const UClass *Owner = Property ? Cast<UClass>(Property->GetOwnerUField()) : nullptr;
  const FObjectPropertyBase *Object = CastField<FObjectPropertyBase>(Property);
  return Owner && Object && Object->PropertyClass && Owner->IsChildOf(USkinnedMeshComponent::StaticClass()) &&
                 Object->PropertyClass->IsChildOf(USkeletalMesh::StaticClass())
             ? Cast<USkeletalMeshComponent>(static_cast<UObject *>(Container))
             : nullptr;
}

/**
 * The skinned component whose LeaderPoseComponent (a weak reference) this property is, or null. The leader goes through
 * SetLeaderPoseComponent, which registers the component as its leader's follower and sizes its bone buffers to the
 * leader's: a raw write left the leader not driving it.
 */
static inline USkinnedMeshComponent *McpLeaderPoseOwner(const FProperty *Property, void *Container) {
  const UClass *Owner = Property ? Cast<UClass>(Property->GetOwnerUField()) : nullptr;
  return Owner && Owner->IsChildOf(USkinnedMeshComponent::StaticClass()) && Property->GetFName() == FName(TEXT("LeaderPoseComponent"))
             ? static_cast<USkinnedMeshComponent *>(Container)
             : nullptr;
}

// What a soft reference keeps of a text: the path of an object, with its name where only the package was given (nobody who asks for the
// object found it by that) and with the _C of a Blueprint's class for a class. Null where the text is no path at all.
static inline FSoftObjectPath McpSoftPath(const FString &Text, bool bClass) {
  const FSoftObjectPath Path(Text);
  const FString Package = Path.GetLongPackageName();
  if (Path.IsNull() || Path.IsSubobject() || Package.StartsWith(TEXT("/Script/"))) {
    return Path;
  }
  const FString Name = Path.GetAssetName().IsEmpty() ? FPackageName::GetShortName(Package) : Path.GetAssetName();
  return FSoftObjectPath(Package + TEXT(".") + Name + (bClass && !Name.EndsWith(TEXT("_C")) ? TEXT("_C") : TEXT("")));
}

static inline bool ApplyJsonObjectValueToProperty(void *TargetContainer, FProperty *Property,
                                                  const TSharedPtr<FJsonValue> &ValueField,
                                                  FString &OutError) {
  // null, "" and "None" (how get_property reads an empty reference back) clear a reference.
  const bool bClearReference =
      ValueField->Type == EJson::Null ||
      (ValueField->Type == EJson::String &&
       (ValueField->AsString().IsEmpty() ||
        ValueField->AsString().Equals(TEXT("None"), ESearchCase::IgnoreCase)));

  // Object reference (a class reference is one too), held strongly, weakly (a skinned mesh's LeaderPoseComponent) or
  // lazily; a soft reference is the branch below.
  FObjectPropertyBase *OP = CastField<FObjectPropertyBase>(Property);
  // An actor goes by its name, which the caller's side has made a path (McpPropertyTarget::ActorNamesToPaths): one left is nobody's.
  const bool bNobody = OP && OP->PropertyClass && OP->PropertyClass->IsChildOf(AActor::StaticClass()) &&
                       ValueField->Type == EJson::String && !ValueField->AsString().Contains(TEXT("/"));
  const FString Nobody = bNobody ? FString::Printf(TEXT("No actor of the level is named '%s'"), *ValueField->AsString()) : FString();
  if (OP && !Property->IsA<FSoftObjectProperty>()) {
    UStaticMeshComponent *MeshOwner = McpStaticMeshOwner(OP, TargetContainer);
    USkeletalMeshComponent *SkeletalOwner = McpSkeletalMeshOwner(OP, TargetContainer);
    USkinnedMeshComponent *FollowerOwner = McpLeaderPoseOwner(OP, TargetContainer);
    const auto Assign = [OP, TargetContainer, MeshOwner, SkeletalOwner, FollowerOwner, &OutError](UObject *Value) {
      if (SkeletalOwner) {
        SkeletalOwner->SetSkeletalMesh(Cast<USkeletalMesh>(Value), true);
        return true;
      }
      if (FollowerOwner) {
        if (Value == FollowerOwner) {
          OutError = TEXT("A skinned mesh component cannot be its own leader");
          return false;
        }
        MCP_SET_LEADER_POSE_COMPONENT(FollowerOwner, Cast<USkinnedMeshComponent>(Value));
        return true;
      }
      if (!MeshOwner) {
        OP->SetObjectPropertyValue_InContainer(TargetContainer, Value);
        return true;
      }
      MeshOwner->SetStaticMesh(Cast<UStaticMesh>(Value));
      const UStaticMesh *Now = MeshOwner->GetStaticMesh();
      if (Now == Value) {
        return true;
      }
      OutError = TEXT("The component kept its mesh: a static component's mesh cannot change once play has begun");
      return false;
    };
    if (bClearReference) {
      return Assign(nullptr);
    }
    if (ValueField->Type == EJson::String) {
      const FString Path = ValueField->AsString();
      UObject *Res = LoadObject<UObject>(nullptr, *Path);
      // Fall back to StaticLoadObject for a short or package path.
      if (!Res && !Path.Contains(TEXT("."))) {
        Res = StaticLoadObject(UObject::StaticClass(), nullptr, *Path);
      }
      if (!Res) {
        OutError = bNobody ? Nobody : FString::Printf(TEXT("Failed to load object at path: %s"), *Path);
        return false;
      }
      // A path decoded from a JSON-encoded array value never met the gate's scan: a path-restricted caller
      // references only what lies inside its prefixes, as the paths it sends plainly are held to.
      if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Res)) {
        OutError = FString::Printf(TEXT("%s is outside the caller's allowed paths"), *Path);
        return false;
      }
      // Stored as-is, an object of the wrong class crashes whatever reads it later.
      const FClassProperty *CP = CastField<FClassProperty>(Property);
      const UClass *Wanted = CP ? CP->MetaClass : OP->PropertyClass;
      const UClass *AsClass = Cast<UClass>(Res);
      if (CP ? !(AsClass && AsClass->IsChildOf(Wanted)) : !Res->IsA(Wanted)) {
        OutError = FString::Printf(
            TEXT("%s is a %s, but %s holds %s%s%s."), *Path,
            *Res->GetClass()->GetName(), *Property->GetName(),
            CP ? TEXT("a class derived from ") : TEXT("a "), *GetNameSafe(Wanted),
            CP && !AsClass ? TEXT(" (a Blueprint's class path ends in _C)") : TEXT(""));
        return false;
      }
      return Assign(Res);
    }
    OutError = TEXT("Object property requires a path string, or null / \"None\" to clear it");
    return false;
  }

  // Soft references; a soft class property is a soft object property, so this takes both.
  if (FSoftObjectProperty *SOP = CastField<FSoftObjectProperty>(Property)) {
    FSoftObjectPtr *SoftPtr = SOP->ContainerPtrToValuePtr<FSoftObjectPtr>(TargetContainer);
    if (bClearReference) {
      *SoftPtr = FSoftObjectPtr();
      return true;
    }
    if (ValueField->Type == EJson::String) {
      const FSoftObjectPath Path = McpSoftPath(ValueField->AsString(), Property->IsA<FSoftClassProperty>());
      if (Path.IsNull()) { // the engine keeps None then
        OutError = bNobody ? Nobody : FString::Printf(TEXT("'%s' is not a path, which a soft reference takes (/Game/Folder/Asset)"), *ValueField->AsString());
        return false;
      }
      *SoftPtr = Path;
      return true;
    }
    OutError = TEXT("Soft reference property requires a path string, or null / \"None\" to clear it");
    return false;
  }

  // Structs (Vector/Rotator)
  if (FStructProperty *SP = CastField<FStructProperty>(Property)) {
    const FString TypeName = SP->Struct ? SP->Struct->GetName() : FString();
    // Three numbers and no others, in full: through a float a place 100 km out moved by 4 cm, and a fourth number was cut
    // off without a word.
    const bool bTurn = TypeName.Equals(TEXT("Rotator"), ESearchCase::IgnoreCase);
    if (ValueField->Type == EJson::Array && (bTurn || TypeName.Equals(TEXT("Vector"), ESearchCase::IgnoreCase))) {
      const TArray<TSharedPtr<FJsonValue>> &Arr = ValueField->AsArray();
      double N[3] = {0.0, 0.0, 0.0};
      bool bThree = Arr.Num() == 3;
      for (int32 Index = 0; Index < 3 && bThree; ++Index) {
        bThree = Arr[Index].IsValid() && Arr[Index]->TryGetNumber(N[Index]);
      }
      if (!bThree) {
        OutError = bTurn ? TEXT("A rotator takes exactly three numbers, [pitch, yaw, roll], or {pitch, yaw, roll}.")
                         : TEXT("A vector takes exactly three numbers, [x, y, z], or {x, y, z}.");
        return false;
      }
      if (bTurn) {
        *SP->ContainerPtrToValuePtr<FRotator>(TargetContainer) = FRotator(N[0], N[1], N[2]);
      } else {
        *SP->ContainerPtrToValuePtr<FVector>(TargetContainer) = FVector(N[0], N[1], N[2]);
      }
      return true;
    }

    // Try import from string for other structs. Prefer JSON conversion via
    // FJsonObjectConverter when the incoming text is valid JSON. Older
    // engine versions that provide ImportText on UScriptStruct are
    // supported via a guarded fallback for legacy builds.
		if (ValueField->Type == EJson::String) {
			const FString Txt = ValueField->AsString();
			if (SP->Struct) {
				// First attempt: parse the string as JSON and convert to struct
				// using the robust JsonObjectConverter which avoids relying on
				// engine-private textual import semantics.
				TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Txt);
				TSharedPtr<FJsonObject> ParsedObj;
				if (FJsonSerializer::Deserialize(Reader, ParsedObj) &&
					ParsedObj.IsValid()) {
					if (FJsonObjectConverter::JsonObjectToUStruct(
						ParsedObj.ToSharedRef(), SP->Struct,
						SP->ContainerPtrToValuePtr<void>(TargetContainer), 0, 0)) {
						return true;
					}
				}

				// The string was not JSON. Fall back to UE's own textual import,
				// which accepts the export-text form `get_property` emits. The
				// engine-revision differences that previously kept this out are
				// handled in Core/Compatibility (MCP_PROPERTY_IMPORT_TEXT), as for
				// McpPropertyReflectionUtilities and the widget/AI handlers.
				if (ImportExportTextIntoValue(
						SP->ContainerPtrToValuePtr<void>(TargetContainer), SP, Txt)) {
					return true;
				}
			}
		}

		if (const TSharedPtr<FJsonObject> Object = McpPropertyReflection::Private::StructFields(ValueField, SP->Struct)) {
			// 0-1 channels into an FColor, as the reflection importer reads them
			// (SCS templates took {R: 1, G: 0.82, B: 0.2} as a near-black 1,0,0).
			if (SP->Struct == TBaseStructure<FColor>::Get() &&
				McpPropertyReflection::Private::TryImportNormalizedColor(
					Object, *SP->ContainerPtrToValuePtr<FColor>(TargetContainer))) {
				return true;
			}
			if (FJsonObjectConverter::JsonObjectToUStruct(
				McpPropertyReflection::Private::StructJsonForEngine(Object, SP->Struct), SP->Struct,
				SP->ContainerPtrToValuePtr<void>(TargetContainer), 0, 0)) {
				return true;
			}
		}

		if (SP->Struct && (ValueField->Type == EJson::Array || ValueField->Type == EJson::String)) {
			const int32 Listed = ImportStructAsItsOnlyList(SP, SP->ContainerPtrToValuePtr<void>(TargetContainer), ValueField, OutError);
			if (Listed != 0) {
				return Listed > 0;
			}
		}

		// The example names THIS struct's own fields: a fixed {Left, Top} sent a small model after margin fields for a
		// GameplayAttributeData. Up to three of them, numbers as 0, booleans as false, anything else as text.
		TArray<FString> JsonFields, TextFields;
		for (TFieldIterator<FProperty> It(SP->Struct); SP->Struct && It && JsonFields.Num() < 3; ++It)
		{
			const FString Sample = It->IsA<FNumericProperty>() ? TEXT("0") : It->IsA<FBoolProperty>() ? TEXT("false") : TEXT("\"...\"");
			JsonFields.Add(FString::Printf(TEXT("\"%s\": %s"), *It->GetName(), *Sample));
			TextFields.Add(FString::Printf(TEXT("%s=%s"), *It->GetName(), *Sample.Replace(TEXT("\""), TEXT(""))));
		}
		OutError = FString::Printf(
				TEXT("Could not convert value to struct property of type '%s'. Accepted forms: a JSON object of its fields "
						 "({%s}), the form get_property returns, UE export text ((%s)) or, for Vector/Rotator, a "
						 "3-element JSON array ([0, 0, 90]), for a colour [r, g, b] or [r, g, b, a]; a struct that holds one list (a gameplay tag container) takes "
						 "a JSON list of its values ([\"Ability.Fire\"])."),
				TypeName.IsEmpty() ? TEXT("<unknown>") : *TypeName, *FString::Join(JsonFields, TEXT(", ")),
				*FString::Join(TextFields, TEXT(",")));
    return false;
  }
  return false;
}
