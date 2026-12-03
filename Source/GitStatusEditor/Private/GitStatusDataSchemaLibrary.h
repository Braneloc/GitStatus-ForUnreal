#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GitStatusDataSchemaLibrary.generated.h"

// Editor-only helpers for locally reviewed scripts. No network or command relay
// access, no automatic saving, and no edits while playing.
UCLASS()
class UGitStatusDataSchemaLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintCallable, Category="GitStatus|Data Schema")
    static TArray<FString> InspectStructure(UObject* Asset);

    UFUNCTION(BlueprintCallable, Category="GitStatus|Data Schema")
    static FString AddStructureField(UObject* Asset, const FString& FieldName,
        const FString& FieldType, UObject* ReferencedType, bool SaveGame);

    UFUNCTION(BlueprintCallable, Category="GitStatus|Data Schema")
    static FString RemoveStructureField(UObject* Asset, const FString& ExpectedName,
        const FString& ExpectedGuid);

    UFUNCTION(BlueprintCallable, Category="GitStatus|Data Schema")
    static TArray<FString> InspectEnumeration(UObject* Asset);

    UFUNCTION(BlueprintCallable, Category="GitStatus|Data Schema")
    static FString AppendEnumerationEntry(UObject* Asset, int32 ExpectedCount,
        const FString& DisplayName);

    UFUNCTION(BlueprintCallable, Category="GitStatus|Data Schema")
    static FString RenameEnumerationEntry(UObject* Asset, int32 Index,
        const FString& ExpectedName, const FString& DisplayName);
};
