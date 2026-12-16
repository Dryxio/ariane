# San Andreas Path Editor

Choose **Window → Path Editor** on a full San Andreas map. Close any individual IPL document first. Use **1** for Select, **2** for Draw, **3** for Connect, **4** for Test route and **5** for Merge.

## Draw a street

1. Choose **File → Save Target → Export copy to modloader/Ariane** to keep source files intact. The target selector at the bottom of Path Editor changes this same setting for the whole map.
2. In **Draw**, choose a street, highway, footpath or boat preset. Forward follows click order. Set return lanes to zero for one-way traffic.
3. Draw starts fresh. To continue from a selected node, use **Extend**. Otherwise click a starting node or the ground, then click along the route. Long segments receive intermediate nodes at the chosen spacing. Boat routes use the first node's elevation or sea level.
4. Yellow previews a junction. Clicking splits that segment and connects your path. Hold **Alt** to bypass segment snapping. Check heights at bridges. Crossing a line between clicks does not create a junction.
5. Right-click or press **Esc** to end the stroke. Repeat to return to Select. **Ctrl+Z** and **Ctrl+Y** undo and redo path edits while the editor is open.

## Adjust the network

- **Select** a node and drag the translation gizmo. **Shift-click** toggles additional nodes. **Ctrl-click** selects a reachable chain from the first node. Smoothing and equal spacing use selection order. Level Z uses the first node's height. Duplicate copies internal links and offsets the group 8 m east.
- Click a segment in the viewport or choose it under **Connected segments**. Split, disconnect or reverse its lanes. Forward points away from the selected node. Shared or ambiguous lane waypoints are protected. Expand **Node properties** for speed and parking or **Advanced links and signals** for crossings and light cycles.
- **Apply to selection** changes width, density, switched-off state or road speed across the selection. Undo reverses the whole field change.
- **Connect** links existing nodes. **Merge** removes the first node and transfers its connections to the second. Delete & reconnect keeps the second segment's settings.
- **Test route** checks lanes, navigation groups and disabled nodes. Cyan shows a possible path. Cost is the sum of stored link lengths. The route search and traffic preview are editor approximations. Check actual behaviour in GTA.
- **Validate** lists isolated nodes, blocked roads, group conflicts and duplicate links. Choose **Locate** to inspect a finding. The report refreshes after edits. Filter to modified areas or hide duplicate findings while retaining the total count. Original files can contain duplicates.

## Save and verify

**Save paths** writes modified path areas. **Ctrl+S** on the full map also saves other map changes. Adding a vehicle node can shift pedestrian indices and update neighbouring files. Keep the entire exported set together.

Use **Review** to check the affected files. Ariane asks before the first direct overwrite after loading. Further direct saves overwrite loaded files without asking. Keep backups in case of a crash or power loss.

If an IMG entry is compressed or too small, choose **Export linked paths to Mod Loader**. Switching from direct saves to Mod Loader includes all areas written during this session and keeps undo history. Earlier direct writes remain on disk. After exporting, keep using Mod Loader to avoid writing underneath active overrides. To return to direct saves, resolve pending edits, close Path Editor and use **Object Info → San Andreas Streamed Paths → Reload SA Paths** with no objects selected. Reloading clears path history. Verify the active source before editing again.

## Regression tests

Run from the repository root. The optional argument points to 64 unpacked NODES files. Tests only read those files.

```sh
c++ -std=c++14 -O2 tools/euryopa/tests/sapathgraph.cpp -o /tmp/ariane-path-test
/tmp/ariane-path-test
/tmp/ariane-path-test "/path/to/GTA San Andreas/data/Paths"
```
