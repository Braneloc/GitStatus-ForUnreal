#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace GitStatusBlueprintCommands
{
    bool Execute(const FString& Action, const FString& AssetPath, const FJsonObject& Request, FString& Message);
}
