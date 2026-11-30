#include "GitStatusEditorCommands.h"
#include "GitStatusBlueprintCommands.h"

#include "Editor.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Engine/Level.h"
#include "Engine/World.h"

namespace GitStatusCommands
{
    // These files are local to an Unreal project, ignored by Git and not network-accessible.
    // Only explicit, fixed editor operations are accepted; arbitrary console commands are not.
    static FString ControlDirectory() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GitStatusControl")); }

    static void GetDirtyPackages(TArray<UPackage*>& Packages)
    {
        UEditorLoadingAndSavingUtils::GetDirtyMapPackages(Packages);
        UEditorLoadingAndSavingUtils::GetDirtyContentPackages(Packages);
    }

    static bool SaveOnePackage(UPackage* Package, FString& Message)
    {
        if (!Package)
        {
            Message = TEXT("The requested package is not loaded in this Unreal Editor.");
            return false;
        }
        if (!Package->IsDirty())
        {
            Message = FString::Printf(TEXT("Already clean: %s"), *Package->GetName());
            return true;
        }
        if (!FPackageName::DoesPackageExist(Package->GetName()))
        {
            Message = TEXT("The package has no existing file. Save it interactively once to choose its location.");
            return false;
        }

        TArray<UPackage*> Packages;
        Packages.Add(Package);
        const bool SaveSuccessful = UEditorLoadingAndSavingUtils::SavePackages(Packages, true);
        if (!SaveSuccessful || Package->IsDirty())
        {
            Message = FString::Printf(TEXT("Save failed or package remains dirty: %s"), *Package->GetName());
            return false;
        }

        Message = FString::Printf(TEXT("Saved %s"), *Package->GetName());
        return true;
    }

    static bool SaveAll(FString& Message)
    {
        TArray<UPackage*> DirtyPackages;
        GetDirtyPackages(DirtyPackages);
        if (DirtyPackages.IsEmpty())
        {
            Message = TEXT("All loaded packages are already clean.");
            return true;
        }

        // Do not let an unattended command trigger a Save As dialog for a new asset/map.
        for (UPackage* Package : DirtyPackages)
        {
            if (Package && !FPackageName::DoesPackageExist(Package->GetName()))
            {
                Message = FString::Printf(
                    TEXT("Cannot save new package %s unattended. Save it interactively first."),
                    *Package->GetName());
                return false;
            }
        }

        if (!UEditorLoadingAndSavingUtils::SaveDirtyPackages(true, true))
        {
            Message = TEXT("Save All returned a failure. Check Unreal Editor output.");
            return false;
        }

        DirtyPackages.Reset();
        GetDirtyPackages(DirtyPackages);
        if (!DirtyPackages.IsEmpty())
        {
            Message = TEXT("Unreal still has unsaved packages after Save All.");
            return false;
        }

        Message = TEXT("Saved all dirty map and content packages.");
        return true;
    }

    static bool ResolveLoadedPackage(const FString& Input, UPackage*& Package, FString& Message)
    {
        FString PackageName;
        if (Input.StartsWith(TEXT("/")))
        {
            PackageName = FPackageName::ObjectPathToPackageName(Input);
        }
        else
        {
            // Accept Content/Maps/Example.umap and absolute .umap/.uasset filenames.
            const FString FilePath = FPaths::IsRelative(Input)
                ? FPaths::Combine(FPaths::ProjectDir(), Input)
                : Input;
            if (!FPackageName::TryConvertFilenameToLongPackageName(FilePath, PackageName))
            {
                Message = TEXT("Use a loaded asset path such as /Game/Maps/Example or Content/Maps/Example.umap.");
                return false;
            }
        }

        if (!FPackageName::IsValidLongPackageName(PackageName))
        {
            Message = TEXT("Invalid Unreal package name.");
            return false;
        }

        Package = FindPackage(nullptr, *PackageName);
        if (!Package)
        {
            Message = FString::Printf(
                TEXT("Package %s is not loaded. Open it in this editor before requesting a save."),
                *PackageName);
            return false;
        }
        return true;
    }

    static bool Execute(const FString& Action, const FString& AssetPath, FString& Message, bool& ExitEditor)
    {
        ExitEditor = false;

        if (Action == TEXT("SaveAll") || Action == TEXT("SaveAndShutdown"))
        {
            if (!SaveAll(Message))
            {
                return false;
            }
            ExitEditor = Action == TEXT("SaveAndShutdown");
            return true;
        }

        if (Action == TEXT("SaveCurrentLevel"))
        {
            UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
            if (!World || !World->GetCurrentLevel())
            {
                Message = TEXT("There is no active editor level to save.");
                return false;
            }
            return SaveOnePackage(World->GetCurrentLevel()->GetOutermost(), Message);
        }

        if (Action == TEXT("SaveFile"))
        {
            if (AssetPath.IsEmpty())
            {
                Message = TEXT("SaveFile needs AssetPath (a loaded Unreal package or asset filename).");
                return false;
            }
            UPackage* Package = nullptr;
            return ResolveLoadedPackage(AssetPath, Package, Message) && SaveOnePackage(Package, Message);
        }

        if (Action == TEXT("Shutdown"))
        {
            TArray<UPackage*> DirtyPackages;
            GetDirtyPackages(DirtyPackages);
            if (!DirtyPackages.IsEmpty())
            {
                Message = TEXT("Shutdown refused: unsaved packages remain. Use SaveAll or SaveAndShutdown.");
                return false;
            }
            Message = TEXT("Clean editor shutdown requested.");
            ExitEditor = true;
            return true;
        }

        Message = TEXT("Unknown action. Allowed: SaveFile, SaveCurrentLevel, SaveAll, Shutdown, SaveAndShutdown.");
        return false;
    }

    void Poll()
    {
        const FString CommandsDirectory = FPaths::Combine(ControlDirectory(), TEXT("Commands"));
        if (!IFileManager::Get().DirectoryExists(*CommandsDirectory))
        {
            return;
        }

        TArray<FString> Files;
        IFileManager::Get().FindFiles(
            Files, *FPaths::Combine(CommandsDirectory, TEXT("*.json")), true, false);
        Files.Sort();

        // One command per scheduler tick. The calling script should wait for its result.
        if (Files.IsEmpty())
        {
            return;
        }

        const FString CommandFile = FPaths::Combine(CommandsDirectory, Files[0]);
        const FString RequestIdentifier = FPaths::GetBaseFilename(Files[0]);
        const FString ResultsDirectory = FPaths::Combine(ControlDirectory(), TEXT("Results"));
        IFileManager::Get().MakeDirectory(*ResultsDirectory, true);

        // Claim before executing: a failed result write must never replay a graph edit.
        const FString ClaimedFile = CommandFile + TEXT(".processing");
        if (!IFileManager::Get().Move(*ClaimedFile, *CommandFile, false, false))
            return;
        FString Content;
        FString Action;
        FString AssetPath;
        FString CreatedUtc;
        FString Message;
        bool ExitEditor = false;
        bool Successful = false;

        if (!FFileHelper::LoadFileToString(Content, *ClaimedFile))
        {
            Message = TEXT("Unable to read command file.");
        }
        else
        {
            TSharedPtr<FJsonObject> Request;
            const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Content);
            if (!FJsonSerializer::Deserialize(Reader, Request) || !Request.IsValid()
                || !Request->TryGetStringField(TEXT("Action"), Action)
                || !Request->TryGetStringField(TEXT("CreatedUtc"), CreatedUtc))
            {
                Message = TEXT("Invalid command JSON: Action and CreatedUtc are required.");
            }
            else
            {
                Request->TryGetStringField(TEXT("AssetPath"), AssetPath);

                FDateTime IssuedAt;
                if (!FDateTime::ParseIso8601(*CreatedUtc, IssuedAt))
                {
                    Message = TEXT("Invalid CreatedUtc timestamp.");
                }
                else
                {
                    const double AgeSeconds = (FDateTime::UtcNow() - IssuedAt).GetTotalSeconds();
                    if (AgeSeconds < -5.0 || AgeSeconds > 60.0)
                    {
                        Message = TEXT("Stale or future-dated command refused.");
                    }
                    else
                    {
                        Successful = Action.StartsWith(TEXT("Blueprint"))
                            ? GitStatusBlueprintCommands::Execute(Action, AssetPath, *Request, Message)
                            : Execute(Action, AssetPath, Message, ExitEditor);
                    }
                }
            }
        }

        const TSharedRef<FJsonObject> Response = MakeShared<FJsonObject>();
        Response->SetStringField(TEXT("RequestIdentifier"), RequestIdentifier);
        Response->SetStringField(TEXT("Action"), Action);
        Response->SetBoolField(TEXT("Success"), Successful);
        Response->SetStringField(TEXT("Message"), Message);
        FString ResultText;
        const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ResultText);
        FJsonSerializer::Serialize(Response, Writer);

        const FString ResultFile = FPaths::Combine(ResultsDirectory, RequestIdentifier + TEXT(".json"));
        if (!FFileHelper::SaveStringToFile(
                ResultText, *ResultFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            // Do not replay a mutation. Retain the claimed file for diagnosis.
            UE_LOG(LogTemp, Error, TEXT("GitStatus could not write command result: %s"), *ResultFile);
            return;
        }

        IFileManager::Get().Delete(*ClaimedFile, false, true);
        UE_LOG(LogTemp, Log, TEXT("GitStatus command %s: %s"), *Action, *Message);
        if (Successful && ExitEditor)
        {
            FPlatformMisc::RequestExit(false, TEXT("GitStatus local editor command"));
        }
    }
}
