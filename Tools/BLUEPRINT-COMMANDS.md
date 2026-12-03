# Blueprint editor commands (GitStatus 0.5.1)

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

The existing SaveFile/SaveAll commands have unchanged semantics; use BlueprintSave for compilation-gated Blueprint saves. Graph edits use native schema validation and undo transactions. The 0.5.1 source preview also supports custom events, local member access, boolean members, float timelines, component inspection, movable pivots and pawn-overlap box triggers. Graph creation and arbitrary node import remain unsupported.

## Acceptance tests before deployment

- Build against Unreal 5.7 using the existing Build-GitStatus helper.
- Use a disposable Blueprint in a test project. Inspect two pages and check GUIDs/links.
- Reject stale revision, invalid GUID, incompatible link and edit during Play mode.
- Add a branch, connect/disconnect pins, change default, remove the branch, undo each edit.
- Compile a valid and an invalid Blueprint; verify diagnostics and reject saving the invalid asset.
- Confirm an interrupted result write does not replay an edit.
- Verify existing toolbar and save/shutdown commands. Keep the previous binary until these tests pass.

## 0.5.1 component and animation authoring

All additions use the existing BlueprintInspect / BlueprintAddNode actions and confirmation and revision checks. These are editor-only features; no runtime plugin is needed.

- BlueprintInspect with Graph=@Components and optional Offset returns 12 local construction-script nodes per page, transforms, parent, child class, mobility, Total, NextOffset and a component Revision.
- BlueprintAddNode with Graph=@Components, Revision, NodeType=ScenePivot, FunctionName (new name), ObjectPath (local parent component name), Value (comma-separated distinct direct child names), X, Y, Offset (parent-local Z) groups only the selected children. Existing closed transforms are preserved; the pivot and selected descendants become movable. Sockets and absolute transforms are refused. Review child actor collision and their own root mobility separately.
- BoxTrigger uses the same component arguments, but Value is three positive half-extents in centimetres. It is query-only, overlaps Pawn, and cannot affect navigation.
- CustomEvent: FunctionName is a new alphanumeric event name; event graphs only.
- VariableGet / VariableSet: FunctionName identifies an existing visible member; sets require writable members.
- MemberBoolean: FunctionName is a new member name; Value is true or false.
- Timeline: FunctionName is a new timeline name, Offset is duration in seconds (0.05–60; default 0.4); Value is optional numeric endpoint (default 1). Progress is a reversible float track with cubic endpoints.
- ComponentEvent: ObjectPath is a local primitive component name; FunctionName is OnComponentBeginOverlap or OnComponentEndOverlap. Only new events are allowed.
- CallArrayFunction: FunctionClass and FunctionName identify a Blueprint-callable array function.

Inspect and compile after each structural operation, and save only after a successful compile. A successful compile does not establish the in-game behaviour: test on a disposable actor before using the gate prefab. Test undo, revision rejection, closed-transform preservation and trigger collisions before deployment. Do not distribute this preview without matching engine build and runtime acceptance.


## 0.5.4 lifecycle authoring preview

All operations remain editor-only, require confirmation and the current graph revision, and do not save automatically. Use the existing BlueprintAddNode action.

| NodeType | Additional arguments |
| --- | --- |
| MakeStruct | ObjectPath: exact Blueprint-visible script struct |
| BreakStruct | ObjectPath: exact Blueprint-visible script struct |
| SetStructMembers | ObjectPath: struct; Value: comma-separated exact internal reflected names of the fields to modify |
| CastObject | ObjectPath: exact object class (generated class path for Blueprints) |
| VariableGet / VariableSet | FunctionName: member name; optional FunctionClass: exact external owner class |
| SplitStructPin | Node, Pin: current GUIDs of an unconnected splittable struct pin |

Other fields are Graph, Revision, and optional X/Y for new node positions. Struct field names may contain Unreal's generated GUID suffixes: inspect the actual type rather than guessing. SetStructMembers exposes only selected fields; connect the struct reference before setting values. Inspect after reconstruction. For external access, connect the returned target pin to the correct object; handle failed casts explicitly. Pin inspection now includes type object, subcategory, container, reference, hidden and parent pin metadata. This does not change the existing connection policy.

Acceptance before deployment: build against the actual installed Unreal 5.7 engine; in a disposable Blueprint create and connect a custom struct, split a nested row handle, modify a single member while preserving other sentinel values, cast a spawned actor, set an external struct member, compile, save/reopen and verify the values in Play. Reject stale revisions, invalid classes, private or read-only external members, duplicate/invalid struct fields, linked split pins, and editing in Play. Verify undo and existing commands. No automated build or runtime acceptance is claimed by this source revision.
