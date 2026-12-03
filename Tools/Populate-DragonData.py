"""Populate the agreed DragonCare data assets, using the editor-only schema library.

Run locally after the preview has built and passed its test checklist. Review this
script before executing it. No existing dragon definitions or name rows are changed.
"""
import unreal

assets = unreal.EditorAssetLibrary
folder = "/Game/DragonCare/Data"
schema = unreal.GitStatusDataSchemaLibrary
if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
    raise RuntimeError("Stop Play before editing the dragon data.")

def requireAsset(name, expectedType):
    asset = assets.load_asset(folder + "/" + name)
    if not isinstance(asset, expectedType):
        raise RuntimeError("Missing or incorrect asset: " + name)
    return asset

def requireResult(result, accepted):
    if result not in accepted:
        raise RuntimeError(result + " Do not save partial changes; inspect or undo.")

lifeStage = requireAsset("DragonLifeStage", unreal.UserDefinedEnum)
instance = requireAsset("DragonInstanceData", unreal.UserDefinedStruct)
definition = requireAsset("DragonDefinition", unreal.UserDefinedStruct)
stages = ["Egg", "Hatching", "Baby", "Growing", "Adult"]

instanceFields = [
    ("Identifier", "Integer64", None),
    ("DragonName", "String", None),
    ("Definition", "DataTableRowHandle", None),
    ("LifeStage", "Enumeration", lifeStage),
    ("Location", "Vector", None),
    ("Heading", "Float", None),
    ("HatchingProgress", "Float", None),
    ("GrowthProgress", "Float", None),
    ("HungerLevel", "Float", None),
    ("ThirstLevel", "Float", None),
    ("SleepLevel", "Float", None),
    ("IsOnQuest", "Boolean", None),
    ("QuestIdentifier", "Name", None),
]
definitionFields = [
    ("DisplayName", "Text", None),
    ("Colour", "LinearColour", None),
    ("SpawnWeight", "Float", None),
    ("ShellStrength", "Float", None),
    ("ShardsPerClick", "Integer64", None),
    ("HatchingReward", "Integer64", None),
    ("EggPrefab", "ActorClass", None),
    ("HatchingEggPrefab", "ActorClass", None),
    ("BabyDragonPrefab", "CharacterClass", None),
    ("AdultDragonPrefab", "CharacterClass", None),
    ("HungerRate", "Float", None),
    ("ThirstRate", "Float", None),
    ("SleepRate", "Float", None),
    ("GrowthDuration", "Float", None),
]

def inspect(asset):
    fields = [str(value).split("|") for value in schema.inspect_structure(asset)]
    if not fields or any(len(field) != 6 for field in fields):
        raise RuntimeError("Cannot inspect structure: " + asset.get_name())
    return fields

def preflight(asset, desired, saveGame):
    current = inspect(asset)
    expected = {name: (kind, reference) for name, kind, reference in desired}
    placeholders = []
    for guid, name, category, subcategory, referencePath, saveFlag in current:
        if name in expected:
            kind, reference = expected[name]
            # Existing members are checked, not mutated, by this operation.
            requireResult(schema.add_structure_field(asset, name, kind, reference, saveGame), ["AlreadyPresent"])
        elif name.replace("_", "").replace(" ", "").casefold() in ("membervar", "membervar0", "membervar1") and category == "bool":
            placeholders.append((guid, name))
        else:
            raise RuntimeError("Unexpected existing field: " + asset.get_name() + "." + name)
    if len(placeholders) > 1:
        raise RuntimeError("Multiple placeholders; review manually.")
    return placeholders

initialStages = [str(value) for value in schema.inspect_enumeration(lifeStage)]
placeholderEnum = len(initialStages) == 1 and initialStages[0].replace(" ", "").replace("_", "").casefold() == "newenumerator0"
if not placeholderEnum and initialStages != stages[:len(initialStages)]:
    raise RuntimeError("Unexpected life stages: " + repr(initialStages))

instancePlaceholders = preflight(instance, instanceFields, True)
definitionPlaceholders = preflight(definition, definitionFields, False)
tablePath = folder + "/DragonDefinitions"
if assets.does_asset_exist(tablePath):
    raise RuntimeError("DragonDefinitions already exists; inspect its schema and data manually before continuing.")

def populate(asset, desired, saveGame, placeholders):
    for name, kind, reference in desired:
        requireResult(schema.add_structure_field(asset, name, kind, reference, saveGame), ["Added", "AlreadyPresent"])
    for guid, name in placeholders:
        requireResult(schema.remove_structure_field(asset, name, guid), ["Removed"])
    actual = inspect(asset)
    if len(actual) != len(desired) or {field[1] for field in actual} != {field[0] for field in desired}:
        raise RuntimeError("Structure field verification failed: " + asset.get_name())
    for name, kind, reference in desired:
        requireResult(schema.add_structure_field(asset, name, kind, reference, saveGame), ["AlreadyPresent"])
    unreal.log(asset.get_name() + ": " + str(len(actual)) + " verified fields")

editors = unreal.get_editor_subsystem(unreal.AssetEditorSubsystem)
for asset in [lifeStage, instance, definition]:
    editors.close_all_editors_for_asset(asset)
with unreal.ScopedEditorTransaction("Populate DragonCare data schemas"):
    if placeholderEnum:
        requireResult(schema.rename_enumeration_entry(lifeStage, 0, initialStages[0], "Egg"), ["Renamed"])
    currentStages = [str(value) for value in schema.inspect_enumeration(lifeStage)]
    for stage in stages[len(currentStages):]:
        requireResult(schema.append_enumeration_entry(lifeStage, len(currentStages), stage), ["Added"])
        currentStages = [str(value) for value in schema.inspect_enumeration(lifeStage)]
    if currentStages != stages:
        raise RuntimeError("Life stage verification failed.")
    populate(instance, instanceFields, True, instancePlaceholders)
    populate(definition, definitionFields, False, definitionPlaceholders)
    factory = unreal.DataTableFactory()
    factory.set_editor_property("struct", definition)
    table = unreal.AssetToolsHelpers.get_asset_tools().create_asset("DragonDefinitions", folder, unreal.DataTable, factory)
    if not isinstance(table, unreal.DataTable):
        raise RuntimeError("Could not create DragonDefinitions Data Table.")
    if list(unreal.DataTableFunctionLibrary.get_data_table_row_names(table)):
        raise RuntimeError("Expected an empty new definitions table.")
    for asset in [lifeStage, instance, definition, table]:
        if not assets.save_loaded_asset(asset, False):
            raise RuntimeError("Save failed: " + asset.get_name())
editors.open_editor_for_assets([lifeStage, instance, definition, table])
unreal.log("DragonCare schemas verified and saved. DragonDefinitions is empty pending colour prefab assignment. DragonNames unchanged.")
