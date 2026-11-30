# Blueprint editor commands (GitStatus 0.5.0)

Source preview. Build and test on the matching Unreal installation before replacing any installed binary. The existing save/shutdown interface remains available. All Blueprint commands run on the editor thread and refuse Play mode. No arbitrary execution, network listener or Git write operations are added.

Use Tools/Invoke-GitStatusCommand.ps1 with the project root, Action, AssetPath, and an optional Arguments hashtable. Editing, compilation and saving require -ConfirmEdit.

| Action | Arguments |
| --- | --- |
| BlueprintInspect | Graph (omit to list graphs), Offset (optional) |
| BlueprintConnect | Graph, Revision, Node, Pin, OtherNode, OtherPin |
| BlueprintDisconnect | Graph, Revision, Node, Pin, OtherNode, OtherPin |
| BlueprintSetDefault | Graph, Revision, Node, Pin, Value or ObjectPath |
| BlueprintAddNode | Graph, Revision, NodeType (CallFunction, SpawnActor or Branch), X, Y; FunctionClass and FunctionName for CallFunction |
| BlueprintRemoveNode | Graph, Revision, Node |
| BlueprintCompile | None |
| BlueprintSave | None |

Use the actual node and pin GUIDs returned by inspection. Every graph edit requires the exact Revision from the most recent inspection or edit. Reinspect after changes that reconstruct pins, particularly a class pin change. Inspect returns paged nodes, NextOffset (-1 means finished). Results are in the response Message as JSON. Each successful edit is undoable and remains unsaved. A connection that requires breaking existing links or inserting a conversion is rejected; disconnect explicitly. Pin default changes that normalise the requested value may need inspection to verify. The editor retains undo history for recovery.

Example: inspect an existing function without changing the asset:

~~~powershell
.\Tools\Invoke-GitStatusCommand.ps1 -ProjectRoot 'D:\Projects\DragonCare' -Action BlueprintInspect -AssetPath '/Game/Blueprints/CoreGame/Gameplay/Eggs/BP_DragonEgg' -Arguments @{Graph='SpawnDragon'}
~~~

To repair an existing disconnected spawn node:
1. Inspect the graph. Identify the actual class pin and execution connections.
2. Use BlueprintSetDefault with the class object path (including generated class suffix), then inspect again.
3. Connect the verified execution pins using BlueprintConnect.
4. Compile, review errors and warnings, then save only when successful.

The existing SaveFile/SaveAll commands have unchanged semantics; use BlueprintSave for compilation-gated Blueprint saves. Graph edits use native schema validation and undo transactions. Initial node creation is deliberately limited; events, variable creation, graph creation and arbitrary node import are not supported yet.

## Acceptance tests before deployment

- Build against Unreal 5.7 using the existing Build-GitStatus helper.
- Use a disposable Blueprint in a test project. Inspect two pages and check GUIDs/links.
- Reject stale revision, invalid GUID, incompatible link and edit during Play mode.
- Add a branch, connect/disconnect pins, change default, remove the branch, undo each edit.
- Compile a valid and an invalid Blueprint; verify diagnostics and reject saving the invalid asset.
- Confirm an interrupted result write does not replay an edit.
- Verify existing toolbar and save/shutdown commands. Keep the previous binary until these tests pass.
