// Copyright (c) 2025 EngineWire Contributors
//
// process_asset process=mesh_materials, the structure of a static mesh's slots: addSlots appends new material slots,
// and lodSections says which slot each section of a LOD draws, as the Static Mesh Editor's LOD section material
// dropdown does (the mesh's section info map). A coarse LOD that draws a cheaper material than its first, or a LOD
// whose parts share one material, is made this way. Every entry is checked before anything changes; the valid ones
// are applied in one rebuild of the mesh, and a refused one is named and fails the call.

#include "Domains/AssetWorkflow/Materials/McpAssetMeshMatSlots.h"
#include "Domains/AssetWorkflow/Materials/McpAssetMeshMats.h"

#include "StaticMeshCompiler.h"

namespace McpMeshMaterials
{
namespace
{
struct FSectionSet
{
	int32 Lod = 0;
	int32 Section = 0;
	int32 Slot = 0;
};

void Refuse(const TCHAR* List, int32 Position, const FString& Code, const FString& Reason, TArray<TSharedPtr<FJsonValue>>& Refused, TArray<FString>& Lines)
{
	TSharedPtr<FJsonObject> Entry = McpHandlerUtils::CreateResultObject();
	Entry->SetStringField(TEXT("list"), List);
	Entry->SetNumberField(TEXT("index"), Position);
	Entry->SetStringField(TEXT("code"), Code);
	Entry->SetStringField(TEXT("reason"), Reason);
	Refused.Add(MakeShared<FJsonValueObject>(Entry));
	Lines.Add(FString::Printf(TEXT("%s entry %d: %s"), List, Position, *Reason));
}

bool WholeNumber(const TSharedPtr<FJsonObject>& Entry, const TCHAR* Key, int32& Out)
{
	double Number = 0.0;
	if (!Entry->TryGetNumberField(Key, Number) || Number != FMath::FloorToDouble(Number) || Number < 0.0)
	{
		return false;
	}
	Out = int32(Number);
	return true;
}
} // namespace

bool ApplySlotStructure(FMeshSlots& Slots, const TSharedPtr<FJsonObject>& Payload, TArray<TSharedPtr<FJsonValue>>& Refused, TArray<FString>& Lines)
{
	const TArray<TSharedPtr<FJsonValue>>* AddSlots = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* LodSections = nullptr;
	Payload->TryGetArrayField(TEXT("addSlots"), AddSlots);
	Payload->TryGetArrayField(TEXT("lodSections"), LodSections);
	if ((!AddSlots || AddSlots->IsEmpty()) && (!LodSections || LodSections->IsEmpty()))
	{
		return false;
	}
	UStaticMesh* Mesh = Slots.Static;
	if (!Mesh)
	{
		Refuse(AddSlots && !AddSlots->IsEmpty() ? TEXT("addSlots") : TEXT("lodSections"), 0, TEXT("STATIC_MESH_ONLY"),
			TEXT("addSlots and lodSections change a static mesh's slots and LOD sections; a skeletal mesh's LOD material map is not set here"), Refused, Lines);
		return false;
	}
	// New slots first, so lodSections can name them.
	TArray<FStaticMaterial> Added;
	TSet<FString> Names;
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		Names.Add(Slots.Name(Index).ToString().ToLower());
	}
	for (int32 Position = 0; AddSlots && Position < AddSlots->Num(); ++Position)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		FString Name, MaterialText, Reason, Code;
		if (!(*AddSlots)[Position]->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("slotName"), Name) || Name.TrimStartAndEnd().IsEmpty())
		{
			Refuse(TEXT("addSlots"), Position, TEXT("INVALID_ENTRY"), TEXT("an entry must be {slotName, materialPath}"), Refused, Lines);
			continue;
		}
		Name = Name.TrimStartAndEnd();
		if (Names.Contains(Name.ToLower()))
		{
			Refuse(TEXT("addSlots"), Position, TEXT("SLOT_EXISTS"), FString::Printf(TEXT("the mesh already has a slot named '%s' (slots: %s)"), *Name, *Slots.Describe()), Refused, Lines);
			continue;
		}
		(*Entry)->TryGetStringField(TEXT("materialPath"), MaterialText);
		UMaterialInterface* Material = LoadMaterial(MaterialText, Reason, Code);
		if (!Material)
		{
			Refuse(TEXT("addSlots"), Position, Code, Reason, Refused, Lines);
			continue;
		}
		Names.Add(Name.ToLower());
		Added.Add(FStaticMaterial(Material, FName(*Name), FName(*Name)));
	}
	// Then each section's slot, checked against the slots the mesh will have.
	const int32 SlotCount = Slots.Num() + Added.Num();
	auto SlotOf = [&](const TSharedPtr<FJsonValue>& Value, int32& Out, FString& Reason, FString& Code) {
		if (Value.IsValid() && Value->Type == EJson::String)
		{
			const FString Text = Value->AsString().TrimStartAndEnd();
			for (int32 New = 0; New < Added.Num(); ++New)
			{
				if (Added[New].MaterialSlotName.ToString().Equals(Text, ESearchCase::IgnoreCase))
				{
					Out = Slots.Num() + New;
					return true;
				}
			}
		}
		if (Value.IsValid() && Value->Type == EJson::Number && Value->AsNumber() >= Slots.Num() && Value->AsNumber() < SlotCount && Value->AsNumber() == FMath::FloorToDouble(Value->AsNumber()))
		{
			Out = int32(Value->AsNumber());
			return true;
		}
		return ResolveSlot(Slots, Value, Out, Reason, Code);
	};
	TArray<FSectionSet> Sets;
	for (int32 Position = 0; LodSections && Position < LodSections->Num(); ++Position)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		int32 Lod = 0, Slot = 0, Section = INDEX_NONE;
		FString Reason, Code;
		if (!(*LodSections)[Position]->TryGetObject(Entry) || !WholeNumber(*Entry, TEXT("lod"), Lod))
		{
			Refuse(TEXT("lodSections"), Position, TEXT("INVALID_ENTRY"), TEXT("an entry must be {lod, section (optional: every section), slot}"), Refused, Lines);
			continue;
		}
		if (Lod >= Mesh->GetNumLODs())
		{
			Refuse(TEXT("lodSections"), Position, TEXT("INVALID_LOD_INDEX"), FString::Printf(TEXT("LOD %d: the mesh has %d LOD(s)"), Lod, Mesh->GetNumLODs()), Refused, Lines);
			continue;
		}
		const int32 Sections = Mesh->GetNumSections(Lod);
		if ((*Entry)->HasField(TEXT("section")) && (!WholeNumber(*Entry, TEXT("section"), Section) || Section >= Sections))
		{
			Refuse(TEXT("lodSections"), Position, TEXT("INVALID_SECTION_INDEX"), FString::Printf(TEXT("LOD %d has %d section(s)"), Lod, Sections), Refused, Lines);
			continue;
		}
		if (!SlotOf((*Entry)->TryGetField(TEXT("slot")), Slot, Reason, Code))
		{
			Refuse(TEXT("lodSections"), Position, Code, Reason, Refused, Lines);
			continue;
		}
		for (int32 At = Section == INDEX_NONE ? 0 : Section; At < (Section == INDEX_NONE ? Sections : Section + 1); ++At)
		{
			Sets.Add({Lod, At, Slot});
		}
	}
	bool bChanged = Added.Num() > 0;
	for (const FSectionSet& Set : Sets)
	{
		bChanged = bChanged || Mesh->GetSectionInfoMap().Get(Set.Lod, Set.Section).MaterialIndex != Set.Slot;
	}
	if (!bChanged)
	{
		return false;
	}
	// One edit, as the Static Mesh Editor makes it, and one rebuild.
	Mesh->Modify();
	Mesh->PreEditChange(nullptr);
	for (const FStaticMaterial& Slot : Added)
	{
		Mesh->GetStaticMaterials().Add(Slot);
	}
	for (const FSectionSet& Set : Sets)
	{
		FMeshSectionInfo Info = Mesh->GetSectionInfoMap().Get(Set.Lod, Set.Section);
		Info.MaterialIndex = Set.Slot;
		Mesh->GetSectionInfoMap().Set(Set.Lod, Set.Section, Info);
	}
	Mesh->PostEditChange();
	TArray<UStaticMesh*> Building;
	Building.Add(Mesh);
	FStaticMeshCompilingManager::Get().FinishCompilation(Building);
	Mesh->MarkPackageDirty();
	return true;
}

TArray<TSharedPtr<FJsonValue>> LodSectionTable(const UStaticMesh& Mesh)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (int32 Lod = 0; Lod < Mesh.GetNumLODs(); ++Lod)
	{
		TArray<TSharedPtr<FJsonValue>> Sections;
		for (int32 Section = 0; Section < Mesh.GetNumSections(Lod); ++Section)
		{
			Sections.Add(MakeShared<FJsonValueNumber>(Mesh.GetSectionInfoMap().Get(Lod, Section).MaterialIndex));
		}
		TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
		Row->SetNumberField(TEXT("lod"), Lod);
		Row->SetArrayField(TEXT("sectionSlots"), Sections);
		Out.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Out;
}
} // namespace McpMeshMaterials
