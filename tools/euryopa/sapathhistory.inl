// Included inside SAPaths. Each undo entry shares immutable binary area
// snapshots with the previous entry, except for the areas actually changed.
using PathBytes = std::shared_ptr<std::vector<uint8>>;
static const NodeAddress none = {0xffff,0xffff};
struct PathSnapshot {
	PathBytes bytes[64];
	NodeAddress selection = none;
	std::vector<NodeAddress> extra;
};
enum PathTool { Inspect, Draw, Connect, Test, Merge };
static struct EditorState {
	bool open = false;
	PathTool tool = Inspect;
	int preset = 0;
	int savedDestination = -1;
	int forward = 1, backward = 1;
	bool changed[64] = {}, published[64] = {};
	bool offerExport = false, focusAudit = false;
	void (*pendingSave)() = nullptr;
	bool confirmingSave = false;
	int cachedWaypoint = -1, waypointRefs = 0;
	bool hideDuplicates = false;
	bool auditOpen = false, auditPending = false, modifiedOnly = false;
	std::string auditSummary, repairSummary;
	bool dragging = false;
	bool arrows = true;
	int spacing = 25;
	std::string message;
	std::vector<NodeAddress> route, extra;
	NodeAddress issue = none;
	struct Finding { NodeAddress addr; const char *hint; };
	std::vector<Finding> findings;
	int finding = 0;
	PathSnapshot current, saved;
	std::vector<PathSnapshot> undo, redo;
} editor;

static NodeAddress selectedAddress() { return selectedNode ? selectedNode->address() : none; }

static void rememberAreas() {
	for(int i = 0; i < 64; ++i){
		auto &bytes = editor.current.bytes[i];
		bytes = std::make_shared<std::vector<uint8>>();
		buildAreaFileData(gAreas[i],*bytes);
	}
	editor.saved = editor.current;
}

// Only edit a waypoint owned by the two directions of this segment.
static bool exclusiveWaypoint(CarPathLinkAddress addr, Node *from, Node *to) {
	if(!addr.isValid() || !from || !to || from == to) return false;
	if(editor.cachedWaypoint != addr.raw){
		editor.cachedWaypoint = addr.raw;
		editor.waypointRefs = 0;
		for(auto &area : gAreas){
			for(auto &node : area.nodes){
				if(node.index >= area.numVehicleNodes) break;
				for(int k = 0; k < node.numLinks(); ++k){
					int slot = node.raw.baseLinkId+k;
					if(slot >= 0 && slot < (int)area.naviLinks.size() && area.naviLinks[slot].raw == addr.raw)
						++editor.waypointRefs;
				}
			}
		}
	}
	if(editor.waypointRefs != 2) return false;
	auto uses = [&](Node *a, Node *b){
		auto &area = gAreas[a->ownerAreaId];
		for(int k = 0; k < a->numLinks(); ++k){
			int s = a->raw.baseLinkId+k;
			if(s >= 0 && s < (int)area.naviLinks.size() && s < (int)area.nodeLinks.size() &&
			   area.naviLinks[s].raw == addr.raw && getNode(area.nodeLinks[s]) == b) return true;
		}
		return false;
	};
	return uses(from,to) && uses(to,from);
}

static void invalidatePreview() {
	editor.cachedWaypoint = -1;
	hoveredNode = nil;
	editor.route.clear();
	editor.issue = none;
	editor.findings.clear();
	editor.repairSummary.clear();
	editor.auditPending = editor.auditOpen;
	editor.message.clear();
	clearPreviewWalkers();
	clearPreviewTrafficCars();
	clearPreviewParkedCars();
}

static void recordChange(bool continuous) {
	bool started = false;
	for(int i = 0; i < 64; ++i){
		if(!editor.changed[i]) continue;
		editor.changed[i] = false;
		auto data = std::make_shared<std::vector<uint8>>();
		buildAreaFileData(gAreas[i],*data);
		gAreas[i].dirty = *data != *editor.saved.bytes[i];
		if(*data == *editor.current.bytes[i]) continue;
		if(!started){
			if(!continuous || !editor.dragging){
				editor.current.selection = selectedAddress();
				editor.current.extra = editor.extra;
				if(editor.undo.size() >= 48) editor.undo.erase(editor.undo.begin());
				editor.undo.push_back(editor.current);
			}
			editor.dragging = continuous;
			editor.redo.clear();
			invalidatePreview();
			started = true;
		}
		editor.current.bytes[i] = std::move(data);
	}
}

void History(bool redo) {
	auto &from = redo ? editor.redo : editor.undo;
	auto &to = redo ? editor.undo : editor.redo;
	if(from.empty()) return;
	editor.current.selection = selectedAddress();
	editor.current.extra = editor.extra;
	to.push_back(editor.current);
	PathSnapshot &snap = from.back();
	for(int i = 0; i < 64; ++i){
		if(snap.bytes[i] == editor.current.bytes[i]) continue;
		auto &area = gAreas[i];
		parseAreaData(i,*snap.bytes[i],area.sourcePath,area.logicalPath,&area,nil,nil,0);
		area.dirty = *snap.bytes[i] != *editor.saved.bytes[i];
	}
	editor.current = std::move(snap);
	from.pop_back();
	editor.dragging = false;
	selectedNode = getNode(editor.current.selection);
	editor.extra = editor.current.extra;
	if(!editor.extra.empty() || editor.tool == Merge) editor.tool = Inspect;
	gSelectedLinkIndex = -1;
	invalidatePreview();
	touchChangeSeq();
}

static bool report(PathGraph &g) {
	editor.message = g.error ? g.error : "Unable to edit paths.";
	editor.route.clear();
	editor.issue = g.problem >= 0 && g.problem < g.start[64] ? g.vertices[g.problem].node.address() : none;
	return false;
}

#include "sapathrepair.inl"

static bool commit(PathGraph &g, int select, bool drag = false, bool keepExtra = false) {
	std::vector<AreaData> result;
	if(g.error || !g.compile(gAreas,result)) return report(g);
	std::vector<NodeAddress> extra;
	if(keepExtra)
		for(auto addr : editor.extra){
			int k = g.id(addr);
			if(k >= 0 && !g.vertices[k].removed) extra.push_back(g.vertices[k].node.address());
		}
	// Keep selection valid while recording the before image.
	std::vector<uint8> bytes;
	for(int i = 0; i < 64; ++i){
		buildAreaFileData(result[i],bytes);
		editor.changed[i] = bytes != *editor.current.bytes[i];
		if(editor.changed[i]) std::swap(gAreas[i],result[i]);
	}
	recordChange(drag);
	selectedNode = select < 0 ? nil : getNode(g.vertices[select].node.address());
	editor.extra.swap(extra);
	gSelectedLinkIndex = -1;
	touchChangeSeq();
	return true;
}
