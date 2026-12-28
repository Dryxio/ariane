// Headless editor with in-memory IMG I/O. A write may fail after modifying
// the entry, to exercise rollback of the current AND previous entries.
namespace SAPaths {
static AreaData gAreas[64];
static Node *selectedNode, *hoveredNode;
static int gSelectedLinkIndex;
static Node *getNode(NodeAddress a) {
	if(a.areaId >= 64 || a.nodeId >= gAreas[a.areaId].nodes.size()) return nullptr;
	return &gAreas[a.areaId].nodes[a.nodeId];
}
static void clearPreviewWalkers() {}
static void clearPreviewTrafficCars() {}
static void clearPreviewParkedCars() {}
static void touchChangeSeq() {}
#include "../sapathhistory.inl"

static bool gLoadSucceeded = true;
static int gSaveDestination, gActiveLoadSource;
enum { SAVE_DESTINATION_MODLOADER = 1, ACTIVE_LOAD_SOURCE_LOOSE = 2 };
static void EnsureLoaded() {}
static void log(const char *,const char *) {}
static std::string exportRoot;
static bool writeBufferToPath(const char *path,const std::vector<uint8> &data) {
	std::ofstream f(path,std::ios::binary);
	return !!f.write((const char*)data.data(),data.size());
}
static bool BuildModloaderLogicalExportPath(const char *logical,char *path,size_t size) {
	if(exportRoot.empty()) return false;
	return snprintf(path,size,"%s/%s.dat",exportRoot.c_str(),logical) < (int)size;
}
static bool buildAreaLogicalPathForActiveSource(int i,char *str,size_t n) {
	snprintf(str,n,"%d",i);
	return true;
}
static int failing = -1, writes = 0;
static std::vector<std::vector<uint8>> archive(64,std::vector<uint8>(2048,0xcc));
static bool GetCdImageEntryInfoByLogicalPath(const char *path,int *size,bool *,bool *,char *,size_t) {
	*size = (int)archive[atoi(path)].size();
	return true;
}
static bool ReadCdImageEntryByLogicalPath(const char *path,std::vector<uint8> &data,char *,size_t) {
	data = archive[atoi(path)];
	return true;
}
static bool WriteCdImageEntryByLogicalPath(const char *path,uint8 *data,int size) {
	archive[atoi(path)].assign(data,data+size);
	return ++writes != failing;
}
static int maskedArea = -1, registered = 0;
static const char *ModloaderNodeExportConflict(const char *logical,const char *) {
	return atoi(logical) == maskedArea ? "PathsFix" : nullptr;
}
static void ModloaderRegisterNodeExport(const char *,const char *) { ++registered; }
static void RefreshNodeEntrySource(const char *,const char *) {}
#include "../sapathsave.inl"

static void testSession() {
	for(auto &area : gAreas) area.loaded = true;
	rememberAreas();
	PathGraph g;
	assert(g.read(gAreas));
	int a = g.add(-1,2,3,true,false,1), b = g.add(1,2,3,true,false,1);
	assert(g.connect(a,b,1,0));
	assert(commit(g,b));
	assert(selectedNode && selectedNode->x() == 1);
	assert(gAreas[35].dirty && gAreas[36].dirty);
	History(false);
	assert(!selectedNode && !gAreas[35].dirty && !gAreas[36].dirty);
	History(true);
	assert(selectedNode && selectedNode->x() == 1);
	auto waypoint = gAreas[36].naviLinks[0];
	assert(exclusiveWaypoint(waypoint,selectedNode,&gAreas[35].nodes[0]));
	gAreas[35].naviLinks[0].raw = 0xffff;
	invalidatePreview();
	assert(!exclusiveWaypoint(waypoint,selectedNode,&gAreas[35].nodes[0]));
	gAreas[35].naviLinks[0] = waypoint;
	invalidatePreview();
	editor.extra.push_back({35,0});
	for(int area : {35,36}){
		gAreas[area].nodes[0].setSwitchedOff(true);
		editor.changed[area] = true;
	}
	recordChange(false);
	History(false);
	assert(editor.extra.size() == 1 && !selectedNode->isSwitchedOff() && !getNode(editor.extra[0])->isSwitchedOff());
	History(true);
	assert(selectedNode->isSwitchedOff() && getNode(editor.extra[0])->isSwitchedOff());
	History(false);
	editor.extra.clear();
	puts("OK: exclusive lane ownership and cross-area batch undo/redo");
	int n = -1;
	archive[36].resize(10);
	assert(!SaveDirtyAreas(&n) && n == 0 && writes == 0);
	archive[36].resize(2048);
	auto original = archive;
	failing = 2;
	assert(!SaveDirtyAreas(&n) && archive == original);
	assert(gAreas[35].dirty && gAreas[36].dirty);
	assert(SaveDirtyAreas(&n) && n == 2);
	assert(!gAreas[35].dirty && !gAreas[36].dirty);
	History(false);
	assert(gAreas[35].dirty && gAreas[36].dirty);

	History(true);
	assert(!gAreas[35].dirty && !gAreas[36].dirty);
	for(int i = 0; i < 3; ++i){
		selectedNode->setSpeed(i);
		editor.changed[36] = true;
		recordChange(true);
	}
	History(false);
	assert(selectedNode->speed() == 1 && !gAreas[36].dirty);
#ifndef _WIN32
	char dir[] = "/tmp/ariane-export-XXXXXX";
	assert(mkdtemp(dir));
	exportRoot = dir;
	selectedNode->setSpeed(2);
	editor.changed[36] = true;
	archive[36].resize(10);
	assert(!SaveDirtyAreas(&n) && editor.offerExport && !gAreas[35].dirty);
	gSaveDestination = SAVE_DESTINATION_MODLOADER;
	maskedArea = 36;
	assert(!SaveDirtyAreas(&n) && n == 0 && !registered && gAreas[36].dirty);
	assert(editor.message.find("PathsFix") != std::string::npos);
	assert(access((exportRoot+"/35.dat").c_str(),F_OK) != 0);
	maskedArea = -1;
	assert(SaveDirtyAreas(&n) && n == 2 && !editor.offerExport && registered == 2);
	for(int i : {35,36}){
		auto file = exportRoot+"/"+std::to_string(i)+".dat";
		std::ifstream in(file,std::ios::binary);
		std::vector<uint8> actual((std::istreambuf_iterator<char>(in)),{});
		assert(actual == *editor.current.bytes[i]);
		in.close();
		assert(remove(file.c_str()) == 0);
	}
	assert(rmdir(dir) == 0);
	History(false);
	gSaveDestination = 0;
	assert(!SaveDirtyAreas(&n) && gAreas[36].dirty);
	puts("OK: IMG full, complete linked export, undo, blocked shadowed direct write");
#endif
	puts("OK: history, drag coalescing, save preflight, write failure, rollback, redo after save");
}
}
