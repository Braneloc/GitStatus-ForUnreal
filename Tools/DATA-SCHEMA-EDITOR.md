# Data schema editor preview

Based on GitStatus 0.5.2, commit dbfe592244437062e67ef773fc60aa232cbc0d2c.

The editor-only GitStatusDataSchemaLibrary provides native user-defined struct and enum editing to locally reviewed Unreal Python scripts. No new relay command, listener, automatic script execution or automatic save has been added. Use the existing local review workflow. No change to the installed plugin or the Command Bridge build pin is part of this preview.

## Build and smoke test before deployment

1. Build the isolated preview on the same Unreal Engine installation as the project. Do not replace the installed plugin until a successful build and package test.
2. In a disposable project create a user-defined structure and enumeration. Confirm Python exposes unreal.GitStatusDataSchemaLibrary and inspection reports the actual names, GUIDs, types and save flags.
3. Test each supported field type, including Integer64, Float, DataTableRowHandle, Enumeration, ActorClass and CharacterClass. Repeat the same addition and expect AlreadyPresent without changes. Test wrong type, duplicate names, mismatched removal GUID and stale enumeration count; all must reject. Confirm editing is rejected during Play.
4. Test appending and renaming enumeration entries, verifying the order and generated sentinel. Test removal of an explicitly identified disposable default field only after adding another field.
5. Check Undo, save, close and reopen the test assets, then independently verify values and compiled types. Confirm ordinary Blueprint commands still work.
6. Only after validation install via the normal reviewed build/install procedure with a backed-up plugin. Do not change the existing build pin until a tested revision and version have been selected.

## DragonCare setup

Review Tools/Populate-DragonData.py and execute it locally only after these tests pass. It uses the existing DragonLifeStage, DragonInstanceData and DragonDefinition assets in /Game/DragonCare/Data. It refuses unexpected existing members and existing DragonDefinitions tables; default Boolean placeholder removal is explicit and verified. It enables SaveGame flags on the instance fields and leaves the definition fields unflagged. It creates an empty DragonDefinitions table only after the schemas verify. It does not change DragonNames, existing gameplay, the save system or any existing dragon prefabs.

The script is intentionally not a production migration; if an operation fails, inspect the unsaved changes and undo before saving. The first valid identifier is 1; the next identifier belongs to the player save separately. SpawnWeight zero excludes the Starter definition from random selection. The starter reward and colour prefab rows require later configuration from verified assets and prices.

Editor build and live-project tests are pending; no successful compile or installation is claimed.
