#include "GitStatusBlueprintCommands.h"

#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "FileHelpers.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_CallArrayFunction.h"
#include "Components/BoxComponent.h"
#include "Engine/CollisionProfile.h"
#include "K2Node_Timeline.h"
#include "Curves/CurveFloat.h"
#include "Engine/TimelineTemplate.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "K2Node_MakeStruct.h"
#include "K2Node_BreakStruct.h"
#include "K2Node_SetFieldsInStruct.h"
#include "K2Node_DynamicCast.h"
#if __has_include("StructUtils/UserDefinedStruct.h")
#include "StructUtils/UserDefinedStruct.h"
#else
#include "Engine/UserDefinedStruct.h"
#endif
#include "Components/ChildActorComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "UObject/UnrealType.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_SpawnActorFromClass.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace GitStatusBlueprintCommands
{
    using JsonArray = TArray<TSharedPtr<FJsonValue>>;

    FString Field(const FJsonObject& Request, const TCHAR* Name)
    {
        FString Value;
        Request.TryGetStringField(Name, Value);
        return Value;
    }

    FString Serialise(const TSharedRef<FJsonObject>& Object)
    {
        FString Text;
        const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
        FJsonSerializer::Serialize(Object, Writer);
        return Text;
    }

    UBlueprint* LoadBlueprint(const FString& Path)
    {
        const FString Package = FPackageName::ObjectPathToPackageName(Path);
        if (!Path.StartsWith(TEXT("/Game/")) || Path.Contains(TEXT(":")) ||
            !FPackageName::IsValidLongPackageName(Package) || !FPackageName::DoesPackageExist(Package))
        {
            return nullptr;
        }
        const FString ObjectPath = Path.Contains(TEXT(".")) ? Path :
            Package + TEXT(".") + FPackageName::GetShortName(Package);
        return LoadObject<UBlueprint>(nullptr, *ObjectPath);
    }

    UEdGraph* FindGraph(UBlueprint* Blueprint, const FString& Name)
    {
        TArray<UEdGraph*> Graphs;
        Blueprint->GetAllGraphs(Graphs);
        UEdGraph* Match = nullptr;
        for (UEdGraph* Graph : Graphs)
        {
            if (Graph && (Graph->GetName() == Name || Graph->GetPathName() == Name))
            {
                if (Match)
                    return nullptr;
                Match = Graph;
            }
        }
        return Match;
    }

    UEdGraphNode* FindNode(UEdGraph* Graph, const FString& Identifier)
    {
        FGuid Guid;
        if (!FGuid::Parse(Identifier, Guid))
            return nullptr;
        for (UEdGraphNode* Node : Graph->Nodes)
            if (Node && Node->NodeGuid == Guid)
                return Node;
        return nullptr;
    }

    UEdGraphPin* FindPin(UEdGraphNode* Node, const FString& Identifier)
    {
        FGuid Guid;
        if (!Node || !FGuid::Parse(Identifier, Guid))
            return nullptr;
        for (UEdGraphPin* Pin : Node->Pins)
            if (Pin && Pin->PinId == Guid)
                return Pin;
        return nullptr;
    }

    TSharedRef<FJsonObject> DescribeNode(const UEdGraphNode* Node)
    {
        auto Object = MakeShared<FJsonObject>();
        Object->SetStringField(TEXT("Node"), Node->NodeGuid.ToString());
        Object->SetStringField(TEXT("Name"), Node->GetName());
        Object->SetStringField(TEXT("Class"), Node->GetClass()->GetName());
        Object->SetStringField(TEXT("Title"), Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString());
        Object->SetNumberField(TEXT("X"), Node->NodePosX);
        Object->SetNumberField(TEXT("Y"), Node->NodePosY);
        if (const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node))
            Object->SetStringField(TEXT("Function"), Call->FunctionReference.GetMemberName().ToString());
        JsonArray Pins;
        for (const UEdGraphPin* Pin : Node->Pins)
        {
            if (!Pin)
                continue;
            auto Entry = MakeShared<FJsonObject>();
            Entry->SetStringField(TEXT("Pin"), Pin->PinId.ToString());
            Entry->SetStringField(TEXT("Name"), Pin->PinName.ToString());
            Entry->SetStringField(TEXT("Direction"), Pin->Direction == EGPD_Output ? TEXT("Output") : TEXT("Input"));
            Entry->SetStringField(TEXT("Type"), Pin->PinType.PinCategory.ToString());
            Entry->SetStringField(TEXT("SubCategory"), Pin->PinType.PinSubCategory.ToString());
            Entry->SetStringField(TEXT("TypeObject"), GetPathNameSafe(Pin->PinType.PinSubCategoryObject.Get()));
            Entry->SetNumberField(TEXT("Container"), static_cast<int32>(Pin->PinType.ContainerType));
            Entry->SetBoolField(TEXT("Reference"), Pin->PinType.bIsReference);
            Entry->SetBoolField(TEXT("Hidden"), Pin->bHidden);
            if (Pin->ParentPin)
                Entry->SetStringField(TEXT("ParentPin"), Pin->ParentPin->PinId.ToString());
            Entry->SetStringField(TEXT("Default"), Pin->DefaultValue);
            Entry->SetStringField(TEXT("Object"), GetPathNameSafe(Pin->DefaultObject));
            Entry->SetBoolField(TEXT("Orphaned"), Pin->bOrphanedPin);
            JsonArray Links;
            for (const UEdGraphPin* Other : Pin->LinkedTo)
            {
                if (!Other || !Other->GetOwningNode())
                    continue;
                auto Link = MakeShared<FJsonObject>();
                Link->SetStringField(TEXT("Node"), Other->GetOwningNode()->NodeGuid.ToString());
                Link->SetStringField(TEXT("Pin"), Other->PinId.ToString());
                Links.Add(MakeShared<FJsonValueObject>(Link));
            }
            Entry->SetArrayField(TEXT("Links"), Links);
            Pins.Add(MakeShared<FJsonValueObject>(Entry));
        }
        Object->SetArrayField(TEXT("Pins"), Pins);
        return Object;
    }

    bool IsIdentifier(const FString& Name)
    {
        if (Name.IsEmpty() || Name.Len() > 64 || !FChar::IsAlpha(Name[0]))
            return false;
        for (TCHAR Character : Name)
            if (!FChar::IsAlnum(Character))
                return false;
        return true;
    }

    bool HasMember(UBlueprint* Blueprint, const FName Name)
    {
        return Blueprint->SkeletonGeneratedClass &&
            (FindFProperty<FProperty>(Blueprint->SkeletonGeneratedClass, Name) ||
             Blueprint->SkeletonGeneratedClass->FindFunctionByName(Name));
    }

    FString ComponentRevision(USimpleConstructionScript* Script)
    {
        FString State;
        for (USCS_Node* Node : Script->GetAllNodes())
        {
            if (!Node || !Node->ComponentTemplate)
                continue;
            State += Node->GetVariableName().ToString() + TEXT("|") +
                Node->ComponentTemplate->GetClass()->GetPathName() + TEXT("|") +
                Node->AttachToName.ToString() + TEXT("|");
            if (const USceneComponent* Scene = Cast<USceneComponent>(Node->ComponentTemplate))
                State += Scene->GetRelativeTransform().ToString() +
                    FString::Printf(TEXT("|%d|%d%d%d"), static_cast<int32>(Scene->Mobility),
                        Scene->IsUsingAbsoluteLocation(), Scene->IsUsingAbsoluteRotation(), Scene->IsUsingAbsoluteScale());
            if (const UChildActorComponent* Child = Cast<UChildActorComponent>(Node->ComponentTemplate))
                State += GetPathNameSafe(Child->GetChildActorClass());
            for (USCS_Node* Child : Node->GetChildNodes())
                if (Child)
                    State += TEXT("|") + Child->GetVariableName().ToString();
            State += TEXT("\n");
        }
        return FMD5::HashAnsiString(*State);
    }

    bool DescribeComponents(UBlueprint* Blueprint, const FJsonObject& Request, FString& Message)
    {
        USimpleConstructionScript* Script = Blueprint->SimpleConstructionScript;
        if (!Script)
        {
            Message = TEXT("Blueprint has no local construction script.");
            return false;
        }
        const auto& Nodes = Script->GetAllNodes();
        double RequestedOffset = 0;
        Request.TryGetNumberField(TEXT("Offset"), RequestedOffset);
        const int32 Offset = static_cast<int32>(FMath::Clamp(RequestedOffset, 0.0, static_cast<double>(Nodes.Num())));
        auto Result = MakeShared<FJsonObject>();
        JsonArray Entries;
        int32 Index = Offset;
        for (; Index < Nodes.Num() && Entries.Num() < 12; ++Index)
        {
            USCS_Node* Node = Nodes[Index];
            if (!Node || !Node->ComponentTemplate)
                continue;
            auto Entry = MakeShared<FJsonObject>();
            Entry->SetStringField(TEXT("Name"), Node->GetVariableName().ToString());
            Entry->SetStringField(TEXT("Class"), Node->ComponentTemplate->GetClass()->GetPathName());
            for (USCS_Node* Candidate : Nodes)
                if (Candidate && Candidate->GetChildNodes().Contains(Node))
                {
                    Entry->SetStringField(TEXT("Parent"), Candidate->GetVariableName().ToString());
                    break;
                }
            if (const USceneComponent* Scene = Cast<USceneComponent>(Node->ComponentTemplate))
            {
                Entry->SetStringField(TEXT("Location"), Scene->GetRelativeLocation().ToString());
                Entry->SetStringField(TEXT("Rotation"), Scene->GetRelativeRotation().ToString());
                Entry->SetStringField(TEXT("Scale"), Scene->GetRelativeScale3D().ToString());
                Entry->SetNumberField(TEXT("Mobility"), static_cast<int32>(Scene->Mobility));
            }
            if (const UChildActorComponent* Child = Cast<UChildActorComponent>(Node->ComponentTemplate))
                Entry->SetStringField(TEXT("ChildClass"), GetPathNameSafe(Child->GetChildActorClass()));
            Entries.Add(MakeShared<FJsonValueObject>(Entry));
        }
        Result->SetStringField(TEXT("Asset"), Blueprint->GetPathName());
        Result->SetArrayField(TEXT("Components"), Entries);
        Result->SetStringField(TEXT("Revision"), ComponentRevision(Script));
        Result->SetNumberField(TEXT("Total"), Nodes.Num());
        Result->SetNumberField(TEXT("NextOffset"), Index < Nodes.Num() ? Index : -1);
        Message = Serialise(Result);
        return true;
    }

    bool AddScenePivot(UBlueprint* Blueprint, const FJsonObject& Request, FString& Message)
    {
        USimpleConstructionScript* Script = Blueprint->SimpleConstructionScript;
        const FString Name = Field(Request, TEXT("FunctionName"));
        const FName MemberName(*Name);
        if (!Script || !IsIdentifier(Name) || HasMember(Blueprint, MemberName) ||
            Field(Request, TEXT("Revision")) != ComponentRevision(Script))
        {
            Message = TEXT("Inspect @Components first; a new pivot name and matching component revision are required.");
            return false;
        }
        USCS_Node* Parent = nullptr;
        const FName ParentName(*Field(Request, TEXT("ObjectPath")));
        for (USCS_Node* Node : Script->GetAllNodes())
            if (Node)
            {
                if (Node->GetVariableName() == MemberName)
                {
                    Message = TEXT("Pivot name already exists.");
                    return false;
                }
                if (Node->GetVariableName() == ParentName)
                    Parent = Node;
            }
        if (!Parent || !Cast<USceneComponent>(Parent->ComponentTemplate))
        {
            Message = TEXT("ObjectPath must name a local scene parent component.");
            return false;
        }
        double X, Y, Z;
        if (!Request.TryGetNumberField(TEXT("X"), X) || !Request.TryGetNumberField(TEXT("Y"), Y) ||
            !Request.TryGetNumberField(TEXT("Offset"), Z) || !FMath::IsFinite(X) || !FMath::IsFinite(Y) ||
            !FMath::IsFinite(Z) || FMath::Abs(X) > 100000 || FMath::Abs(Y) > 100000 || FMath::Abs(Z) > 100000)
        {
            Message = TEXT("Provide finite parent-local pivot coordinates X, Y and Offset (Z), in centimetres.");
            return false;
        }
        const bool IsBox = Field(Request, TEXT("NodeType")) == TEXT("BoxTrigger");
        TArray<FString> Names;
        Field(Request, TEXT("Value")).ParseIntoArray(Names, TEXT(","), true);
        FVector Extent = FVector::ZeroVector;
        if (IsBox)
        {
            double ExtentX, ExtentY, ExtentZ;
            if (Names.Num() != 3 || !LexTryParseString(ExtentX, *Names[0]) ||
                !LexTryParseString(ExtentY, *Names[1]) || !LexTryParseString(ExtentZ, *Names[2]) ||
                !FMath::IsFinite(ExtentX) || !FMath::IsFinite(ExtentY) || !FMath::IsFinite(ExtentZ) ||
                ExtentX <= 0 || ExtentY <= 0 || ExtentZ <= 0 ||
                ExtentX > 10000 || ExtentY > 10000 || ExtentZ > 10000)
            {
                Message = TEXT("BoxTrigger Value must contain three positive half-extents in centimetres.");
                return false;
            }
            Extent = FVector(ExtentX, ExtentY, ExtentZ);
            Names.Reset();
        }
        TArray<USCS_Node*> Children;
        for (const FString& ChildName : Names)
        {
            USCS_Node* Match = nullptr;
            for (USCS_Node* Child : Parent->GetChildNodes())
                if (Child && Child->GetVariableName() == FName(*ChildName.TrimStartAndEnd()))
                    Match = Child;
            const USceneComponent* Scene = Match ? Cast<USceneComponent>(Match->ComponentTemplate) : nullptr;
            if (!Scene || !Match->AttachToName.IsNone() || Scene->IsUsingAbsoluteLocation() ||
                Scene->IsUsingAbsoluteRotation() || Scene->IsUsingAbsoluteScale() || Children.Contains(Match))
            {
                Message = TEXT("Each selected child must be a distinct direct scene child without sockets or absolute transforms: ") + ChildName;
                return false;
            }
            Children.Add(Match);
        }
        if ((!IsBox && Children.IsEmpty()) || Children.Num() > 128)
        {
            Message = TEXT("Select between 1 and 128 direct children in Value.");
            return false;
        }
        FScopedTransaction Transaction(FText::FromString(TEXT("GitStatus create movable pivot")));
        Blueprint->Modify();
        Script->Modify();
        Parent->Modify();
        USCS_Node* Pivot = Script->CreateNode(IsBox ? UBoxComponent::StaticClass() : USceneComponent::StaticClass(), MemberName);
        if (!Pivot)
        {
            Transaction.Cancel();
            Message = TEXT("Could not create pivot.");
            return false;
        }
        Pivot->Modify();
        USceneComponent* PivotTemplate = CastChecked<USceneComponent>(Pivot->ComponentTemplate);
        PivotTemplate->Modify();
        const FVector Position(X, Y, Z);
        PivotTemplate->SetRelativeLocation(Position);
        PivotTemplate->SetMobility(EComponentMobility::Movable);
        if (UBoxComponent* Box = Cast<UBoxComponent>(PivotTemplate))
        {
            Box->InitBoxExtent(Extent);
            Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Box->SetCollisionObjectType(ECC_WorldDynamic);
            Box->SetCollisionResponseToAllChannels(ECR_Ignore);
            Box->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
            Box->SetGenerateOverlapEvents(true);
            Box->SetCanEverAffectNavigation(false);
        }
        Parent->AddChildNode(Pivot, true);
        for (USCS_Node* Child : Children)
        {
            Child->Modify();
            USceneComponent* Scene = CastChecked<USceneComponent>(Child->ComponentTemplate);
            Scene->Modify();
            const FVector Previous = Scene->GetRelativeLocation();
            Parent->RemoveChildNode(Child, false);
            Pivot->AddChildNode(Child, false);
            Scene->SetRelativeLocation(Previous - Position);
            // All descendants of the moving leaf must be movable as well.
            TArray<USCS_Node*> Descendants{Child};
            for (int32 Index = 0; Index < Descendants.Num(); ++Index)
            {
                USCS_Node* Descendant = Descendants[Index];
                if (!Descendant)
                    continue;
                if (USceneComponent* Component = Cast<USceneComponent>(Descendant->ComponentTemplate))
                {
                    Component->Modify();
                    Component->SetMobility(EComponentMobility::Movable);
                }
                for (USCS_Node* Nested : Descendant->GetChildNodes())
                    if (Nested)
                        Descendants.AddUnique(Nested);
            }
        }
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
        auto Result = MakeShared<FJsonObject>();
        Result->SetStringField(TEXT("Pivot"), Pivot->GetVariableName().ToString());
        Result->SetNumberField(TEXT("Reparented"), Children.Num());
        Result->SetStringField(TEXT("Revision"), ComponentRevision(Script));
        Result->SetBoolField(TEXT("Saved"), false);
        Message = Serialise(Result);
        return true;
    }

    FString Revision(const UEdGraph* Graph)
    {
        FString Text = Graph->GetPathName();
        for (const UEdGraphNode* Node : Graph->Nodes)
            if (Node)
                Text += Serialise(DescribeNode(Node));
        return FMD5::HashAnsiString(*Text);
    }

    bool Compile(UBlueprint* Blueprint, FString& Message)
    {
        FCompilerResultsLog Log(false);
        FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::None, &Log);
        auto Result = MakeShared<FJsonObject>();
        Result->SetNumberField(TEXT("Errors"), Log.NumErrors);
        Result->SetNumberField(TEXT("Warnings"), Log.NumWarnings);
        JsonArray Messages;
        for (const auto& Item : Log.Messages)
        {
            if (Messages.Num() >= 25)
                break;
            auto Entry = MakeShared<FJsonObject>();
            Entry->SetNumberField(TEXT("Severity"), static_cast<int32>(Item->GetSeverity()));
            Entry->SetStringField(TEXT("Text"), Item->ToText().ToString().Left(400));
            Messages.Add(MakeShared<FJsonValueObject>(Entry));
        }
        Result->SetArrayField(TEXT("Messages"), Messages);
        Message = Serialise(Result);
        return Log.NumErrors == 0 && (Blueprint->Status == BS_UpToDate || Blueprint->Status == BS_UpToDateWithWarnings);
    }

    bool Execute(const FString& Action, const FString& AssetPath, const FJsonObject& Request, FString& Message)
    {
        if (!GEditor || GEditor->PlayWorld)
        {
            Message = TEXT("Blueprint commands require an editor outside Play mode.");
            return false;
        }
        UBlueprint* Blueprint = LoadBlueprint(AssetPath);
        if (!Blueprint)
        {
            Message = TEXT("Expected an existing Blueprint in /Game.");
            return false;
        }

        const FString GraphName = Field(Request, TEXT("Graph"));
        if (Action == TEXT("BlueprintInspect") && GraphName == TEXT("@Components"))
            return DescribeComponents(Blueprint, Request, Message);

        if (Action == TEXT("BlueprintInspect") && GraphName.IsEmpty())
        {
            auto Result = MakeShared<FJsonObject>();
            Result->SetStringField(TEXT("Asset"), Blueprint->GetPathName());
            Result->SetNumberField(TEXT("Status"), static_cast<int32>(Blueprint->Status));
            Result->SetBoolField(TEXT("Dirty"), Blueprint->GetOutermost()->IsDirty());
            JsonArray Entries;
            TArray<UEdGraph*> Graphs;
            Blueprint->GetAllGraphs(Graphs);
            for (UEdGraph* Graph : Graphs)
            {
                if (!Graph)
                    continue;
                auto Entry = MakeShared<FJsonObject>();
                Entry->SetStringField(TEXT("Graph"), Graph->GetPathName());
                Entry->SetNumberField(TEXT("Nodes"), Graph->Nodes.Num());
                Entries.Add(MakeShared<FJsonValueObject>(Entry));
            }
            Result->SetArrayField(TEXT("Graphs"), Entries);
            Message = Serialise(Result);
            return true;
        }

        if (Action != TEXT("BlueprintInspect"))
        {
            bool Confirmed = false;
            if (!Request.TryGetBoolField(TEXT("Confirmed"), Confirmed) || !Confirmed)
            {
                Message = TEXT("Confirmed=true is required for edits, compilation and saving.");
                return false;
            }
        }
        if (Action == TEXT("BlueprintAddNode") && GraphName == TEXT("@Components") &&
            (Field(Request, TEXT("NodeType")) == TEXT("ScenePivot") ||
             Field(Request, TEXT("NodeType")) == TEXT("BoxTrigger")))
            return AddScenePivot(Blueprint, Request, Message);

        if (Action == TEXT("BlueprintCompile"))
            return Compile(Blueprint, Message);
        if (Action == TEXT("BlueprintSave"))
        {
            if (Blueprint->Status != BS_UpToDate && Blueprint->Status != BS_UpToDateWithWarnings)
            {
                Message = TEXT("Compile successfully before saving.");
                return false;
            }
            TArray<UPackage*> Packages{Blueprint->GetOutermost()};
            const bool Saved = UEditorLoadingAndSavingUtils::SavePackages(Packages, true)
                && !Blueprint->GetOutermost()->IsDirty();
            Message = Saved ? TEXT("Blueprint saved.") : TEXT("Blueprint save failed.");
            return Saved;
        }

        UEdGraph* Graph = FindGraph(Blueprint, GraphName);
        const UEdGraphSchema_K2* Schema = Graph ? Cast<UEdGraphSchema_K2>(Graph->GetSchema()) : nullptr;
        if (!Schema)
        {
            Message = TEXT("Expected an unambiguous K2 Blueprint graph.");
            return false;
        }
        const FString CurrentRevision = Revision(Graph);
        if (Action == TEXT("BlueprintInspect"))
        {
            double RequestedOffset = 0;
            Request.TryGetNumberField(TEXT("Offset"), RequestedOffset);
            const int32 Offset = static_cast<int32>(FMath::Clamp(RequestedOffset, 0.0, static_cast<double>(Graph->Nodes.Num())));
            auto Result = MakeShared<FJsonObject>();
            Result->SetStringField(TEXT("Graph"), Graph->GetPathName());
            Result->SetStringField(TEXT("Revision"), CurrentRevision);
            Result->SetNumberField(TEXT("Total"), Graph->Nodes.Num());
            JsonArray Nodes;
            int32 Index = Offset;
            int32 Characters = 0;
            for (; Index < Graph->Nodes.Num() && Nodes.Num() < 5; ++Index)
            {
                if (!Graph->Nodes[Index])
                    continue;
                auto Node = DescribeNode(Graph->Nodes[Index]);
                Characters += Serialise(Node).Len();
                if (Characters > 8500 && !Nodes.IsEmpty())
                    break;
                Nodes.Add(MakeShared<FJsonValueObject>(Node));
            }
            Result->SetArrayField(TEXT("Nodes"), Nodes);
            Result->SetNumberField(TEXT("NextOffset"), Index < Graph->Nodes.Num() ? Index : -1);
            Message = Serialise(Result);
            return true;
        }
        if (Field(Request, TEXT("Revision")) != CurrentRevision)
        {
            Message = TEXT("Graph has changed or Revision is missing; inspect again before editing.");
            return false;
        }

        if (Action == TEXT("BlueprintAddNode") && Field(Request, TEXT("NodeType")) == TEXT("MemberBoolean"))
        {
            const FString Name = Field(Request, TEXT("FunctionName"));
            const FName MemberName(*Name);
            const FString Default = Field(Request, TEXT("Value"));
            if (!IsIdentifier(Name) || HasMember(Blueprint, MemberName) ||
                (Default != TEXT("true") && Default != TEXT("false")))
            {
                Message = TEXT("Supply a new alphanumeric member name and true or false.");
                return false;
            }
            FScopedTransaction Transaction(FText::FromString(TEXT("GitStatus add Blueprint boolean")));
            Blueprint->Modify();
            FEdGraphPinType Type;
            Type.PinCategory = UEdGraphSchema_K2::PC_Boolean;
            if (!FBlueprintEditorUtils::AddMemberVariable(Blueprint, MemberName, Type, Default))
            {
                Transaction.Cancel();
                Message = TEXT("Blueprint editor refused the member.");
                return false;
            }
            auto Result = MakeShared<FJsonObject>();
            Result->SetStringField(TEXT("Revision"), Revision(Graph));
            Result->SetStringField(TEXT("Member"), Name);
            Result->SetBoolField(TEXT("Saved"), false);
            Message = Serialise(Result);
            return true;
        }

        UEdGraphNode* Node = FindNode(Graph, Field(Request, TEXT("Node")));
        UEdGraphPin* Pin = FindPin(Node, Field(Request, TEXT("Pin")));
        UEdGraphNode* OtherNode = FindNode(Graph, Field(Request, TEXT("OtherNode")));
        UEdGraphPin* OtherPin = FindPin(OtherNode, Field(Request, TEXT("OtherPin")));
        const bool Connect = Action == TEXT("BlueprintConnect");
        const bool Disconnect = Action == TEXT("BlueprintDisconnect");
        const bool SetDefault = Action == TEXT("BlueprintSetDefault");
        const bool Remove = Action == TEXT("BlueprintRemoveNode");
        const bool Add = Action == TEXT("BlueprintAddNode");

        if (Connect || Disconnect)
        {
            if (!Pin || !OtherPin || Pin == OtherPin || Pin->Direction == OtherPin->Direction ||
                Pin->bOrphanedPin || OtherPin->bOrphanedPin)
            {
                Message = TEXT("Select two valid opposing pins in the same graph.");
                return false;
            }
            if (Connect && Pin->LinkedTo.Contains(OtherPin))
            {
                Message = TEXT("Pins are already connected.");
                return true;
            }
            if (Disconnect && !Pin->LinkedTo.Contains(OtherPin))
            {
                Message = TEXT("Pins are not connected.");
                return false;
            }
            if (Connect && Schema->CanCreateConnection(Pin, OtherPin).Response != CONNECT_RESPONSE_MAKE)
            {
                Message = TEXT("Connection refused by schema, or it would replace another link or require conversion. Disconnect explicitly first.");
                return false;
            }
        }
        else if (SetDefault && (!Pin || Pin->Direction != EGPD_Input || !Pin->LinkedTo.IsEmpty() ||
            Pin->bOrphanedPin || Pin->bDefaultValueIsReadOnly || Pin->bDefaultValueIsIgnored))
        {
            Message = TEXT("Select an unconnected editable input pin.");
            return false;
        }
        else if (Remove && (!Node || !Node->CanUserDeleteNode()))
        {
            Message = TEXT("Node is missing or not user-deletable.");
            return false;
        }
        else if (!Connect && !Disconnect && !SetDefault && !Remove && !Add)
        {
            Message = TEXT("Unknown Blueprint action.");
            return false;
        }

        const FString NodeType = Field(Request, TEXT("NodeType"));
        UFunction* Function = nullptr;
        FObjectProperty* ComponentProperty = nullptr;
        UClass* ExternalClass = nullptr;
        UClass* CastClass = nullptr;
        UScriptStruct* Structure = nullptr;
        TSet<FName> SelectedFields;
        const FString Member = Field(Request, TEXT("FunctionName"));
        const FName MemberName(*Member);
        double Duration = 0.4;
        double Endpoint = 1.0;
        if (Add)
        {
            if (NodeType == TEXT("Timeline"))
            {
                Request.TryGetNumberField(TEXT("Offset"), Duration);
                const FString EndpointText = Field(Request, TEXT("Value"));
                if (!EndpointText.IsEmpty() && (!LexTryParseString(Endpoint, *EndpointText) ||
                    !FMath::IsFinite(Endpoint) || FMath::Abs(Endpoint) > 100000))
                {
                    Message = TEXT("Timeline endpoint must be a finite number within ±100000.");
                    return false;
                }
                if (!Blueprint->UbergraphPages.Contains(Graph) || !IsIdentifier(Member) ||
                    HasMember(Blueprint, MemberName) ||
                    Blueprint->FindTimelineTemplateByVariableName(MemberName) ||
                    !FMath::IsFinite(Duration) || Duration < 0.05 || Duration > 60.0)
                {
                    Message = TEXT("Timeline requires a new alphanumeric name, event graph and duration 0.05–60 seconds (Offset).");
                    return false;
                }
            }
            else if (NodeType == TEXT("ComponentEvent"))
            {
                const FName ComponentName(*Field(Request, TEXT("ObjectPath")));
                ComponentProperty = Blueprint->SkeletonGeneratedClass ?
                    FindFProperty<FObjectProperty>(Blueprint->SkeletonGeneratedClass, ComponentName) : nullptr;
                if (!Blueprint->UbergraphPages.Contains(Graph) || !ComponentProperty ||
                    !ComponentProperty->PropertyClass->IsChildOf(UPrimitiveComponent::StaticClass()) ||
                    (Member != TEXT("OnComponentBeginOverlap") && Member != TEXT("OnComponentEndOverlap")) ||
                    !FindFProperty<FMulticastDelegateProperty>(ComponentProperty->PropertyClass, MemberName) ||
                    FKismetEditorUtilities::FindBoundEventForComponent(Blueprint, MemberName, ComponentName))
                {
                    Message = TEXT("Expected a new overlap event on a local primitive component.");
                    return false;
                }
            }
            else if (NodeType == TEXT("CallFunction") || NodeType == TEXT("CallArrayFunction"))
            {
                const FString ClassPath = Field(Request, TEXT("FunctionClass"));
                if (ClassPath.StartsWith(TEXT("/Script/")) || ClassPath.StartsWith(TEXT("/Game/")))
                {
                    UClass* Class = LoadObject<UClass>(nullptr, *ClassPath);
                    if (Class)
                        Function = Class->FindFunctionByName(FName(*Field(Request, TEXT("FunctionName"))));
                }
                if (!Function || !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable | FUNC_BlueprintPure) ||
                    (NodeType == TEXT("CallArrayFunction") && !Function->HasMetaData(TEXT("ArrayParm"))))
                {
                    Message = TEXT("Expected a Blueprint-callable function on a native or project class.");
                    return false;
                }
            }
            else if (NodeType == TEXT("CustomEvent"))
            {
                if (!Blueprint->UbergraphPages.Contains(Graph) || !IsIdentifier(Member) ||
                    HasMember(Blueprint, MemberName) || FBlueprintEditorUtils::FindCustomEventNode(Blueprint, MemberName))
                {
                    Message = TEXT("Custom events require an event graph and a new alphanumeric event name.");
                    return false;
                }
            }
            else if (NodeType == TEXT("MakeStruct") || NodeType == TEXT("BreakStruct") ||
                NodeType == TEXT("SetStructMembers"))
            {
                const FString StructurePath = Field(Request, TEXT("ObjectPath"));
                if (StructurePath.StartsWith(TEXT("/Game/")) || StructurePath.StartsWith(TEXT("/Script/")))
                    Structure = LoadObject<UScriptStruct>(nullptr, *StructurePath);
                if (!Structure || (!Structure->IsA<UUserDefinedStruct>() && !Structure->GetBoolMetaData(TEXT("BlueprintType"))))
                {
                    Message = TEXT("Expected an exact Blueprint-visible struct object path.");
                    return false;
                }
                if (NodeType == TEXT("SetStructMembers"))
                {
                    TArray<FString> Names;
                    Field(Request, TEXT("Value")).ParseIntoArray(Names, TEXT(","), true);
                    if (Names.IsEmpty() || Names.Num() > 64)
                    {
                        Message = TEXT("Specify the exact internal names of the members to change.");
                        return false;
                    }
                    for (FString Name : Names)
                    {
                        Name.TrimStartAndEndInline();
                        const FName FieldName(*Name);
                        const FProperty* Property = FindFProperty<FProperty>(Structure, FieldName);
                        if (!Property || !Property->HasAnyPropertyFlags(CPF_BlueprintVisible) ||
                            Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly) || SelectedFields.Contains(FieldName))
                        {
                            Message = TEXT("Unknown, duplicate or non-writable struct field: ") + Name;
                            return false;
                        }
                        SelectedFields.Add(FieldName);
                    }
                }
            }
            else if (NodeType == TEXT("CastObject"))
            {
                const FString ClassPath = Field(Request, TEXT("ObjectPath"));
                if (ClassPath.StartsWith(TEXT("/Game/")) || ClassPath.StartsWith(TEXT("/Script/")))
                    CastClass = LoadObject<UClass>(nullptr, *ClassPath);
                if (!CastClass || CastClass->HasAnyClassFlags(CLASS_Interface | CLASS_Deprecated | CLASS_NewerVersionExists))
                {
                    Message = TEXT("Expected a valid object class for a dynamic cast.");
                    return false;
                }
            }
            else if (NodeType == TEXT("SplitStructPin"))
            {
                if (!Pin || Pin->bOrphanedPin || Pin->bHidden || !Pin->LinkedTo.IsEmpty() ||
                    !Pin->SubPins.IsEmpty() || !Schema->CanSplitStructPin(*Pin))
                {
                    Message = TEXT("Expected an unconnected splittable struct pin.");
                    return false;
                }
            }
            else if (NodeType == TEXT("VariableGet") || NodeType == TEXT("VariableSet"))
            {
                const FString ClassPath = Field(Request, TEXT("FunctionClass"));
                UClass* VariableClass = Blueprint->SkeletonGeneratedClass;
                if (!ClassPath.IsEmpty())
                {
                    if (ClassPath.StartsWith(TEXT("/Game/")) || ClassPath.StartsWith(TEXT("/Script/")))
                        ExternalClass = LoadObject<UClass>(nullptr, *ClassPath);
                    if (!ExternalClass || ExternalClass->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists))
                    {
                        Message = TEXT("Expected an exact current external class path.");
                        return false;
                    }
                    VariableClass = ExternalClass;
                }
                FProperty* Property = VariableClass ? FindFProperty<FProperty>(VariableClass, MemberName) : nullptr;
                if (ExternalClass && Property && (Property->HasAnyPropertyFlags(CPF_NativeAccessSpecifierPrivate | CPF_NativeAccessSpecifierProtected) ||
                    Property->GetBoolMetaData(TEXT("Private")) || Property->GetBoolMetaData(TEXT("BlueprintProtected"))))
                {
                    Message = TEXT("External members must be publicly accessible.");
                    return false;
                }
                if (!Property || !Property->HasAnyPropertyFlags(CPF_BlueprintVisible) ||
                    (NodeType == TEXT("VariableSet") && Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly)))
                {
                    Message = TEXT("Expected a visible Blueprint member, writable for VariableSet.");
                    return false;
                }
            }
            else if (NodeType != TEXT("SpawnActor") && NodeType != TEXT("Branch"))
            {
                Message = TEXT("Supported node types: CallFunction, CallArrayFunction, SpawnActor, Branch, CustomEvent, VariableGet, VariableSet, Timeline, ComponentEvent, MakeStruct, BreakStruct, SetStructMembers, CastObject, SplitStructPin.");
                return false;
            }
        }

        UObject* DefaultObject = nullptr;
        const FString ObjectPath = Field(Request, TEXT("ObjectPath"));
        FString DefaultValue;
        if (SetDefault)
        {
            if (!ObjectPath.IsEmpty())
            {
                if (!(ObjectPath.StartsWith(TEXT("/Game/")) || ObjectPath.StartsWith(TEXT("/Script/")) ||
                      ObjectPath.StartsWith(TEXT("/Engine/"))))
                {
                    Message = TEXT("Invalid object path.");
                    return false;
                }
                DefaultObject = LoadObject<UObject>(nullptr, *ObjectPath);
                if (!DefaultObject)
                {
                    Message = TEXT("Default object could not be loaded.");
                    return false;
                }
            }
            else if (!Request.TryGetStringField(TEXT("Value"), DefaultValue))
            {
                Message = TEXT("Supply ObjectPath or Value.");
                return false;
            }
        }

        FScopedTransaction Transaction(FText::FromString(TEXT("GitStatus Blueprint edit")));
        Blueprint->Modify();
        Graph->Modify();
        // Record every node before invoking the schema, which can reconstruct connected pins.
        for (UEdGraphNode* Existing : Graph->Nodes)
            if (Existing)
                Existing->Modify();
        FGuid ResultNode;
        if (Connect)
        {
            if (!Schema->TryCreateConnection(Pin, OtherPin))
            {
                Transaction.Cancel();
                Message = TEXT("Schema rejected the connection.");
                return false;
            }
        }
        else if (Disconnect)
            Schema->BreakSinglePinLink(Pin, OtherPin);
        else if (SetDefault)
        {
            const FGuid PinIdentifier = Pin->PinId;
            const FName PinName = Pin->PinName;
            const FGuid NodeIdentifier = Node->NodeGuid;
            if (DefaultObject)
                Schema->TrySetDefaultObject(*Pin, DefaultObject);
            else
                Schema->TrySetDefaultValue(*Pin, DefaultValue);
            // Class pin changes can reconstruct the node and its pins.
            Node = FindNode(Graph, NodeIdentifier.ToString());
            Pin = FindPin(Node, PinIdentifier.ToString());
            if (!Pin && Node)
                Pin = Node->FindPin(PinName, EGPD_Input);
            if (!Pin || (DefaultObject ? Pin->DefaultObject != DefaultObject : Pin->DefaultValue != DefaultValue))
            {
                Message = TEXT("Default was rejected or normalised by schema. Inspect the graph; undo if necessary.");
                return false;
            }
        }
        else if (Remove)
            FBlueprintEditorUtils::RemoveNode(Blueprint, Node, true);
        else if (Add)
        {
            double X = 0, Y = 0;
            Request.TryGetNumberField(TEXT("X"), X);
            Request.TryGetNumberField(TEXT("Y"), Y);
            UEdGraphNode* Created = nullptr;
            if (NodeType == TEXT("CallFunction"))
            {
                FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                NewNode->SetFromFunction(Function);
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("CallArrayFunction"))
            {
                FGraphNodeCreator<UK2Node_CallArrayFunction> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                NewNode->SetFromFunction(Function);
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("ComponentEvent"))
            {
                const FName ComponentName = ComponentProperty->GetFName();
                FKismetEditorUtilities::CreateNewBoundEventForClass(ComponentProperty->PropertyClass, MemberName,
                    Blueprint, ComponentProperty);
                const UK2Node_ComponentBoundEvent* Bound =
                    FKismetEditorUtilities::FindBoundEventForComponent(Blueprint, MemberName, ComponentName);
                Created = const_cast<UK2Node_ComponentBoundEvent*>(Bound);
                if (!Created || Created->GetGraph() != Graph)
                {
                    Message = TEXT("Overlap event creation did not return a node in the requested graph. Inspect before retrying.");
                    return false;
                }
            }
            else if (NodeType == TEXT("Timeline"))
            {
                UTimelineTemplate* Template = FBlueprintEditorUtils::AddNewTimeline(Blueprint, MemberName);
                if (!Template)
                {
                    Transaction.Cancel();
                    Message = TEXT("Unable to create timeline template.");
                    return false;
                }
                Template->Modify();
                Template->TimelineLength = static_cast<float>(Duration);
                FTTFloatTrack Track;
                Track.SetTrackName(FName(TEXT("Progress")), Template);
                Track.CurveFloat = NewObject<UCurveFloat>(Template, NAME_None, RF_Transactional);
                const FKeyHandle StartKey = Track.CurveFloat->FloatCurve.AddKey(0.0f, 0.0f);
                const FKeyHandle EndKey = Track.CurveFloat->FloatCurve.AddKey(static_cast<float>(Duration), static_cast<float>(Endpoint));
                Track.CurveFloat->FloatCurve.SetKeyInterpMode(StartKey, RCIM_Cubic);
                Track.CurveFloat->FloatCurve.SetKeyInterpMode(EndKey, RCIM_Cubic);
                Track.CurveFloat->FloatCurve.SetKeyTangentMode(StartKey, RCTM_User);
                Track.CurveFloat->FloatCurve.SetKeyTangentMode(EndKey, RCTM_User);
                Template->FloatTracks.Add(Track);
                FGraphNodeCreator<UK2Node_Timeline> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                NewNode->TimelineName = MemberName;
                NewNode->TimelineGuid = Template->TimelineGuid;
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("CustomEvent"))
            {
                FGraphNodeCreator<UK2Node_CustomEvent> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                NewNode->CustomFunctionName = MemberName;
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("MakeStruct"))
            {
                FGraphNodeCreator<UK2Node_MakeStruct> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                NewNode->StructType = Structure;
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("BreakStruct"))
            {
                FGraphNodeCreator<UK2Node_BreakStruct> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                NewNode->StructType = Structure;
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("SetStructMembers"))
            {
                FGraphNodeCreator<UK2Node_SetFieldsInStruct> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                NewNode->StructType = Structure;
                Creator.Finalize();
                TSet<FName> VisibleFields;
                for (FOptionalPinFromProperty& Option : NewNode->ShowPinForProperties)
                {
                    Option.bShowPin = SelectedFields.Contains(Option.PropertyName);
                    if (Option.bShowPin)
                        VisibleFields.Add(Option.PropertyName);
                }
                if (VisibleFields.Num() != SelectedFields.Num())
                {
                    FBlueprintEditorUtils::RemoveNode(Blueprint, NewNode, true);
                    Message = TEXT("Selected fields are not all supported by this struct node. No new node retained.");
                    return false;
                }
                NewNode->ReconstructNode();
                for (const FName Name : SelectedFields)
                    if (!NewNode->FindPin(Name, EGPD_Input))
                    {
                        FBlueprintEditorUtils::RemoveNode(Blueprint, NewNode, true);
                        Message = TEXT("Selected member pin was not allocated. No new node retained.");
                        return false;
                    }
                Created = NewNode;
            }
            else if (NodeType == TEXT("CastObject"))
            {
                FGraphNodeCreator<UK2Node_DynamicCast> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                NewNode->TargetType = CastClass;
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("SplitStructPin"))
            {
                Schema->SplitPin(Pin);
                Created = Node;
            }
            else if (NodeType == TEXT("VariableGet"))
            {
                FGraphNodeCreator<UK2Node_VariableGet> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                if (ExternalClass)
                    NewNode->VariableReference.SetExternalMember(MemberName, ExternalClass);
                else
                    NewNode->VariableReference.SetSelfMember(MemberName);
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("VariableSet"))
            {
                FGraphNodeCreator<UK2Node_VariableSet> Creator(*Graph);
                auto NewNode = Creator.CreateNode();
                if (ExternalClass)
                    NewNode->VariableReference.SetExternalMember(MemberName, ExternalClass);
                else
                    NewNode->VariableReference.SetSelfMember(MemberName);
                Creator.Finalize();
                Created = NewNode;
            }
            else if (NodeType == TEXT("SpawnActor"))
            {
                FGraphNodeCreator<UK2Node_SpawnActorFromClass> Creator(*Graph);
                Created = Creator.CreateNode();
                Creator.Finalize();
            }
            else
            {
                FGraphNodeCreator<UK2Node_IfThenElse> Creator(*Graph);
                Created = Creator.CreateNode();
                Creator.Finalize();
            }
            if (NodeType != TEXT("SplitStructPin"))
            {
                Created->NodePosX = static_cast<int32>(FMath::Clamp(X, -100000.0, 100000.0));
                Created->NodePosY = static_cast<int32>(FMath::Clamp(Y, -100000.0, 100000.0));
            }
            ResultNode = Created->NodeGuid;
        }
        if (Add && (NodeType == TEXT("CustomEvent") || NodeType == TEXT("Timeline") || NodeType == TEXT("ComponentEvent")))
            FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
        else
            FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
        Graph->NotifyGraphChanged();
        auto Result = MakeShared<FJsonObject>();
        Result->SetStringField(TEXT("Revision"), Revision(Graph));
        Result->SetStringField(TEXT("Node"), ResultNode.IsValid() ? ResultNode.ToString() : TEXT(""));
        Result->SetBoolField(TEXT("Saved"), false);
        Message = Serialise(Result);
        return true;
    }
}
