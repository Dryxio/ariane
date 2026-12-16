# Ariane 1.41.1 | Windows test build

Use a copy of your game folder and back up your path files. Test one pack at a time. This build targets the original 64-area SA grid, including compact files with or without sector padding.

1. Put the 64 NODES files in modloader/YourTestPack/models/gta3.img/ before starting Ariane. Ensure no other mod overrides those entries. Alternatively use data/Paths and select Loose in Object Info > San Andreas Streamed Paths with the Path Editor closed.
2. Open Window > Path Editor. Confirm roads and pedestrians appear in a populated area. Try area 18 for VCS or area 0 for Province.
3. Move a node, undo and redo. Split a road and test the route. Imported pedestrian self-links and one-way links are preserved. Some existing network warnings may remain.
4. Choose Mod Loader copy, review the destinations and click Export paths. To check the result, restart on a copy with the exported files taking precedence over the originals. Confirm the change and check traffic in game.
5. If anything fails, report the build channel, pack, area and node ID, the exact action, and the full message. Keep the original and edited files for comparison.

Adding crossing or pedestrian traffic light flags to a compact area requires writing the full SA tables for that area. Back up your files before testing.
