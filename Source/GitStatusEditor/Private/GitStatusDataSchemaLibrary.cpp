#include "GitStatusDataSchemaLibrary.h"

#include "Editor.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/DataTable.h"
#include "Engine/UserDefinedEnum.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Kismet2/StructureEditorUtils.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"
#if __has_include("StructUtils/UserDefinedStruct.h")
#include "StructUtils/UserDefinedStruct.h"
#else
#include "Engine/UserDefinedStruct.h"
#endif

namespace
{
    bool CanEdit(const UObject* Asset)
    {
        return IsInGameThread() && GEditor && !GEditor->PlayWorld && IsValid(Asset) &&
            Asset->IsAsset() && Asset->GetOutermost()->GetName().StartsWith(TEXT("/Game/"));
    }

    bool ValidName(const FString& Name)
    {
        if (Name.IsEmpty() || Name.Len() > 80 || !FChar::IsAlpha(Name[0]))
            return false;
        for (TCHAR Character : Name)
            if (!FChar::IsAlnum(Character))
                return false;
        return true;
    }

    bool ResolveType(const FString& Name, UObject* ReferencedType, FEdGraphPinType& Type)
    {
        if (Name == TEXT("Integer64")) Type.PinCategory = UEdGraphSchema_K2::PC_Int64;
        else if (Name == TEXT("String")) Type.PinCategory = UEdGraphSchema_K2::PC_String;
        else if (Name == TEXT("Text")) Type.PinCategory = UEdGraphSchema_K2::PC_Text;
        else if (Name == TEXT("Name")) Type.PinCategory = UEdGraphSchema_K2::PC_Name;
        else if (Name == TEXT("Boolean")) Type.PinCategory = UEdGraphSchema_K2::PC_Boolean;
        else if (Name == TEXT("Float"))
        {
            Type.PinCategory = UEdGraphSchema_K2::PC_Real;
            Type.PinSubCategory = UEdGraphSchema_K2::PC_Float;
        }
        else if (Name == TEXT("Vector") || Name == TEXT("LinearColour") || Name == TEXT("DataTableRowHandle"))
        {
            Type.PinCategory = UEdGraphSchema_K2::PC_Struct;
            if (Name == TEXT("Vector")) Type.PinSubCategoryObject = TBaseStructure<FVector>::Get();
            else if (Name == TEXT("LinearColour")) Type.PinSubCategoryObject = TBaseStructure<FLinearColor>::Get();
            else Type.PinSubCategoryObject = FDataTableRowHandle::StaticStruct();
        }
        else if (Name == TEXT("ActorClass") || Name == TEXT("CharacterClass"))
        {
            Type.PinCategory = UEdGraphSchema_K2::PC_Class;
            Type.PinSubCategoryObject = Name == TEXT("ActorClass") ? AActor::StaticClass() : ACharacter::StaticClass();
        }
        else if (Name == TEXT("Enumeration"))
        {
            UUserDefinedEnum* Enumeration = Cast<UUserDefinedEnum>(ReferencedType);
            if (!CanEdit(Enumeration)) return false;
            Type.PinCategory = UEdGraphSchema_K2::PC_Byte;
            Type.PinSubCategoryObject = Enumeration;
            return true;
        }
        else return false;
        return ReferencedType == nullptr;
    }

    bool Matches(const FStructVariableDescription& Member, const FEdGraphPinType& Type)
    {
        FStructVariableDescription Copy = Member;
        return Copy.ToPinType() == Type;
    }

    int32 EntryCount(const UUserDefinedEnum* Enumeration)
    {
        // User-defined enums include the generated MAX sentinel as the final entry.
        return FMath::Max(0, Enumeration->NumEnums() - 1);
    }

    bool HasEntry(const UUserDefinedEnum* Enumeration, const FString& Name)
    {
        for (int32 Index = 0; Index < EntryCount(Enumeration); ++Index)
            if (Enumeration->GetDisplayNameTextByIndex(Index).ToString().Equals(Name, ESearchCase::IgnoreCase))
                return true;
        return false;
    }
}

TArray<FString> UGitStatusDataSchemaLibrary::InspectStructure(UObject* Asset)
{
    TArray<FString> Result;
    UUserDefinedStruct* Structure = Cast<UUserDefinedStruct>(Asset);
    if (!CanEdit(Structure)) return Result;
    for (const FStructVariableDescription& Member : FStructureEditorUtils::GetVarDesc(Structure))
    {
        FStructVariableDescription Copy = Member;
        const FEdGraphPinType Type = Copy.ToPinType();
        Result.Add(FString::Printf(TEXT("%s|%s|%s|%s|%s|%s"),
            *Member.VarGuid.ToString(), *Member.FriendlyName, *Type.PinCategory.ToString(),
            *Type.PinSubCategory.ToString(), *GetPathNameSafe(Type.PinSubCategoryObject.Get()),
            Member.bEnableSaveGame ? TEXT("SaveGame") : TEXT("TransientToSaveGame")));
    }
    return Result;
}

FString UGitStatusDataSchemaLibrary::AddStructureField(UObject* Asset, const FString& FieldName,
    const FString& FieldType, UObject* ReferencedType, bool SaveGame)
{
    UUserDefinedStruct* Structure = Cast<UUserDefinedStruct>(Asset);
    FEdGraphPinType Type;
    if (!CanEdit(Structure) || !ValidName(FieldName) || !ResolveType(FieldType, ReferencedType, Type))
        return TEXT("Rejected: invalid asset, field name or field type, or Play is active.");

    TSet<FGuid> ExistingGuids;
    for (const FStructVariableDescription& Member : FStructureEditorUtils::GetVarDesc(Structure))
    {
        ExistingGuids.Add(Member.VarGuid);
        if (Member.FriendlyName.Equals(FieldName, ESearchCase::IgnoreCase))
            return Matches(Member, Type) && bool(Member.bEnableSaveGame) == SaveGame
                ? TEXT("AlreadyPresent") : TEXT("Rejected: existing field has a different type or save flag.");
    }

    const FScopedTransaction Transaction(FText::FromString(TEXT("Add data structure field")));
    Structure->Modify();
    if (!FStructureEditorUtils::AddVariable(Structure, Type))
        return TEXT("Failed: editor rejected the field.");
    FGuid AddedGuid;
    int32 AddedCount = 0;
    for (const FStructVariableDescription& Member : FStructureEditorUtils::GetVarDesc(Structure))
        if (!ExistingGuids.Contains(Member.VarGuid))
        {
            AddedGuid = Member.VarGuid;
            ++AddedCount;
        }
    if (AddedCount != 1 || !FStructureEditorUtils::RenameVariable(Structure, AddedGuid, FieldName))
        return TEXT("Failed: field was added but could not be identified or renamed. Inspect and undo before saving.");
    for (const FStructVariableDescription& Member : FStructureEditorUtils::GetVarDesc(Structure))
        if (Member.VarGuid == AddedGuid && bool(Member.bEnableSaveGame) != SaveGame)
        {
            FStructureEditorUtils::ChangeSaveGameEnabled(Structure, AddedGuid, SaveGame);
            break;
        }
    for (const FStructVariableDescription& Member : FStructureEditorUtils::GetVarDesc(Structure))
        if (Member.VarGuid == AddedGuid && Member.FriendlyName == FieldName &&
            Matches(Member, Type) && bool(Member.bEnableSaveGame) == SaveGame)
            return TEXT("Added");
    return TEXT("Failed: post-edit verification. Inspect and undo before saving.");
}

FString UGitStatusDataSchemaLibrary::RemoveStructureField(UObject* Asset, const FString& ExpectedName,
    const FString& ExpectedGuid)
{
    UUserDefinedStruct* Structure = Cast<UUserDefinedStruct>(Asset);
    FGuid Guid;
    if (!CanEdit(Structure) || !FGuid::Parse(ExpectedGuid, Guid))
        return TEXT("Rejected: invalid asset or field identifier.");
    bool Found = false;
    for (const FStructVariableDescription& Member : FStructureEditorUtils::GetVarDesc(Structure))
        if (Member.VarGuid == Guid && Member.FriendlyName == ExpectedName)
            Found = true;
    if (!Found || FStructureEditorUtils::GetVarDesc(Structure).Num() <= 1)
        return TEXT("Rejected: field mismatch or last remaining field.");
    const FScopedTransaction Transaction(FText::FromString(TEXT("Remove explicitly identified data structure field")));
    Structure->Modify();
    if (!FStructureEditorUtils::RemoveVariable(Structure, Guid))
        return TEXT("Failed: editor rejected removal.");
    for (const FStructVariableDescription& Member : FStructureEditorUtils::GetVarDesc(Structure))
        if (Member.VarGuid == Guid) return TEXT("Failed: removal could not be verified.");
    return TEXT("Removed");
}

TArray<FString> UGitStatusDataSchemaLibrary::InspectEnumeration(UObject* Asset)
{
    TArray<FString> Result;
    UUserDefinedEnum* Enumeration = Cast<UUserDefinedEnum>(Asset);
    if (!CanEdit(Enumeration)) return Result;
    for (int32 Index = 0; Index < EntryCount(Enumeration); ++Index)
        Result.Add(Enumeration->GetDisplayNameTextByIndex(Index).ToString());
    return Result;
}

FString UGitStatusDataSchemaLibrary::AppendEnumerationEntry(UObject* Asset, int32 ExpectedCount,
    const FString& DisplayName)
{
    UUserDefinedEnum* Enumeration = Cast<UUserDefinedEnum>(Asset);
    if (!CanEdit(Enumeration) || !ValidName(DisplayName) || ExpectedCount != EntryCount(Enumeration) ||
        ExpectedCount >= 254 || HasEntry(Enumeration, DisplayName))
        return TEXT("Rejected: invalid asset, name, duplicate or stale entry count.");
    const FScopedTransaction Transaction(FText::FromString(TEXT("Append enumeration entry")));
    Enumeration->Modify();
    FEnumEditorUtils::AddNewEnumeratorForUserDefinedEnum(Enumeration);
    if (EntryCount(Enumeration) != ExpectedCount + 1 ||
        !FEnumEditorUtils::SetEnumeratorDisplayName(Enumeration, ExpectedCount, FText::FromString(DisplayName)) ||
        Enumeration->GetDisplayNameTextByIndex(ExpectedCount).ToString() != DisplayName)
        return TEXT("Failed: entry not verified. Inspect and undo before saving.");
    return TEXT("Added");
}

FString UGitStatusDataSchemaLibrary::RenameEnumerationEntry(UObject* Asset, int32 Index,
    const FString& ExpectedName, const FString& DisplayName)
{
    UUserDefinedEnum* Enumeration = Cast<UUserDefinedEnum>(Asset);
    if (!CanEdit(Enumeration) || !ValidName(DisplayName) || Index < 0 || Index >= EntryCount(Enumeration) ||
        Enumeration->GetDisplayNameTextByIndex(Index).ToString() != ExpectedName)
        return TEXT("Rejected: invalid asset, name or stale entry.");
    if (ExpectedName == DisplayName) return TEXT("AlreadyPresent");
    if (HasEntry(Enumeration, DisplayName)) return TEXT("Rejected: duplicate entry.");
    const FScopedTransaction Transaction(FText::FromString(TEXT("Rename enumeration entry")));
    Enumeration->Modify();
    if (!FEnumEditorUtils::SetEnumeratorDisplayName(Enumeration, Index, FText::FromString(DisplayName)) ||
        Enumeration->GetDisplayNameTextByIndex(Index).ToString() != DisplayName)
        return TEXT("Failed: rename not verified. Inspect and undo before saving.");
    return TEXT("Renamed");
}
