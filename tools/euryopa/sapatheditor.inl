// Path tools use the same transaction for a whole stroke or a group edit.
static const char *presets[] = {"Two-way street", "One-way street", "Boulevard", "Highway", "Footpath", "Boat route"};
static bool pedestrian() { return editor.preset == 4; }
static bool boat() { return editor.preset == 5; }

bool Editing() { return editor.open && isSA() && !IsIplMapDocumentOpen(); }
bool CanTranslate() { return !Editing() || editor.tool == Inspect; }

static void selectOnly(Node *n) {
	selectedNode = n;
	editor.extra.clear();
	editor.issue = none;
	editor.route.clear();
	editor.message.clear();
	gSelectedLinkIndex = -1;
}

static bool matchesPreset(const Node *n) {
	return n && isVehicleNode(n) != pedestrian() && n->waterNode() == boat();
}

static void showLayer(bool ped) {
	if(ped) gRenderSaPedPaths = true;
	else gRenderSaCarPaths = true;
}

static bool visible(const Node *n) {
	return n && (isVehicleNode(n) ? gRenderSaCarPaths : gRenderSaPedPaths);
}

static void chooseTool(PathTool tool) {
	// Merge is destructive. Always require an explicit source click.
	editor.tool = tool;
	if(tool == Draw){
		showLayer(pedestrian());
		selectOnly(nil);
	}else if(tool != Inspect)
		selectOnly(tool != Merge && visible(selectedNode) ? selectedNode : nil);
}

static void finishStroke() {
	if(editor.tool != Draw || !selectedNode) editor.tool = Inspect;
	selectOnly(nil);
}

static void changeVisibility() {
	if(editor.tool == Draw && !(pedestrian() ? gRenderSaPedPaths : gRenderSaCarPaths))
		editor.tool = Inspect;
	if(selectedNode && !visible(selectedNode)) selectOnly(nil);
	auto &extra = editor.extra;
	extra.erase(std::remove_if(extra.begin(),extra.end(),[](NodeAddress a){ return !visible(getNode(a)); }),extra.end());
}

static const char *targetError(Node *target, const rw::V3d &p) {
	if(editor.tool == Draw && target && !matchesPreset(target))
		return "Choose a preset matching this node.";
	if(!PathGraph::inRange(p.x,p.y,p.z) && !target)
		return "Outside the San Andreas path grid.";
	if(!selectedNode) return nil;
	if(selectedNode == target) return "Pick a different node.";
	if(target && (isVehicleNode(selectedNode) != isVehicleNode(target) ||
	   selectedNode->waterNode() != target->waterNode()))
		return "Pick a node on the same network.";
	if(editor.tool == Test) return nil;
	float dist = length(sub(p,getNodePosition(*selectedNode)));
	if(editor.tool == Connect && dist > 255.f) return "Over 255 m. Use Draw to add intermediate nodes.";
	if(editor.tool == Draw && dist > PATH_DRAW_DIST) return "Over 300 m. Add a nearer point first.";
	if((editor.tool == Connect || editor.tool == Draw) && target &&
	   (findReciprocalLinkSlot(selectedAddress(),target->address(),nil,nil) ||
	    findReciprocalLinkSlot(target->address(),selectedAddress(),nil,nil)))
		return "Already connected. Use Select to edit this segment.";
	return nil;
}

void ToggleEditor() {
	if(editor.open){
		editor.open = false;
		editor.extra.clear();
		editor.route.clear();
		editor.tool = Inspect;
		return;
	}
	if(!isSA() || IsIplMapDocumentOpen()) return;
	EnsureLoaded();
	ClearSelection();
	if(gBrushMode) ExitBrushMode();
	if(gPlaceMode) SpawnExitPlaceMode();
	if(gPrefabPlaceMode) ExitPrefabPlaceMode();
	WaterLevel::gWaterEditMode = false;
	editor.open = true;
	showLayer(selectedNode && !isVehicleNode(selectedNode));
}

static bool cursorPosition(rw::V3d &p) {
	if(hoveredNode){
		p = getNodePosition(*hoveredNode);
		return true;
	}
	if(boat()){
		auto ray = TheCamera.m_mouseDir;
		if(fabs(ray.z) < 0.001f) return false;
		float t = ((selectedNode ? selectedNode->z() : 0.f)-TheCamera.m_position.z)/ray.z;
		if(t <= 0.f) return false;
		p = add(TheCamera.m_position,scale(ray,t));
		return true;
	}
	rw::V3d normal;
	return GetBrushSurfaceHit(&p,&normal);
}

static int newPoint(PathGraph &g, rw::V3d p) {
	return g.add(p.x,p.y,p.z,!pedestrian(),boat(),editor.preset == 3 ? 2 : 1);
}

// Snap to a nearby segment unless Alt is held. Distance is
// measured in 3D so an underpass cannot attach to the deck above it.
struct Junction {
	Node *a = nil, *b = nil;
	int link = -1;
	bool find(rw::V3d &p, bool inspect = false, bool waterOnly = false) {
		if(CPad::IsAltDown() || hoveredNode) return false;
		float best = 1.75f;
		rw::V3d snap = p;
		for(int i = 0; i < 64; ++i){
			if(!areaInDrawRange(i)) continue;
			auto &area = gAreas[i];
			for(auto &n : area.nodes){
				if(waterOnly && !n.waterNode()) continue;
				if(inspect ? !visible(&n) : !matchesPreset(&n)) continue;
				auto start = getNodePosition(n);
				if(length(sub(start,p)) > 255) continue;
				for(int k = 0; k < n.numLinks(); ++k){
					int s = n.raw.baseLinkId+k;
					if(s < 0 || s >= (int)area.numAddresses) continue;
					auto other = getNode(area.nodeLinks[s]);
					if(!other || (!inspect && (other == selectedNode || &n == selectedNode))) continue;
					auto d = sub(getNodePosition(*other),start);
					float sq = dot(d,d);
					if(sq < 4.f) continue;
					float t = dot(sub(p,start),d)/sq;
					if(t <= 0.f || t >= 1.f) continue;
					auto q = add(start,scale(d,t));
					float dist = length(sub(q,p));
					if(dist < best){
						a = &n; b = other; link = k;
						snap = q;
						best = dist;
					}
				}
			}
		}
		p = snap;
		return a != nil;
	}
};

enum GroupAction { Level, Straighten, Smooth, Duplicate };
static void editGroup(GroupAction action) {
	PathGraph g;
	if(!g.read(gAreas)){ report(g); return; }
	std::vector<int> ids = {g.id(selectedAddress())};
	for(auto addr : editor.extra) ids.push_back(g.id(addr));
	std::vector<rw::V3d> points;
	for(auto id : ids) points.push_back(getNodePosition(g.vertices[id].node));
	if(action == Duplicate){
		std::vector<int> copies(g.vertices.size(),-1);
		for(int k : ids){
			Node n = g.vertices[k].node;
			int copy = g.add(n.x()+8,n.y(),n.z(),g.vertices[k].vehicle,n.waterNode(),n.speed());
			if(copy < 0){ report(g); return; }
			auto &newNode = g.vertices[copy].node;
			newNode.raw.flags0 = n.raw.flags0 & 0xf0;
			newNode.raw.flags1 = n.raw.flags1 & ~2;
			newNode.raw.flags2 = n.raw.flags2;
			newNode.raw.pathWidth = n.raw.pathWidth;
			copies[k] = copy;
		}
		for(int k : ids){
			for(auto e : g.vertices[k].edges){
				if(copies[e.to] < 0) continue;
				if(!g.vertices[k].vehicle){
					if(!g.addPedArc(copies[k],copies[e.to],e)){ report(g); return; }
					continue;
				}
				if(e.to <= k) continue;
				auto style = e.nav >= 0 ? g.navs[e.nav].data : DiskCarPathLink{};
				bool toward = e.nav >= 0 && g.navs[e.nav].attached == e.to;
				if(!g.connect(copies[k],copies[e.to],0,0,e.flags,&style,toward)){ report(g); return; }
			}
		}
		if(commit(g,copies[ids.front()]))
			for(size_t i = 1; i < ids.size(); ++i)
				editor.extra.push_back(g.vertices[copies[ids[i]]].node.address());
		return;
	}
	for(size_t j = 0; j < ids.size(); ++j){
		auto p = points[j];
		if(action == Level) p.z = points[0].z;
		else if(j > 0 && j+1 < ids.size()){
			if(action == Smooth) p = add(scale(p,0.5f),scale(add(points[j-1],points[j+1]),0.25f));
			else p = add(points.front(),scale(sub(points.back(),points.front()),float(j)/(ids.size()-1)));
		}
		if(!g.position(ids[j],p.x,p.y,p.z)){ report(g); return; }
	}
	for(int k : ids) if(!g.refresh(k)){ report(g); return; }
	commit(g,ids[0],false,true);
}

static rw::V3d strokePoint(rw::V3d start, rw::V3d diff, int j, int steps) {
	auto p = add(start,scale(diff,float(j)/steps));
	rw::V3d hit;
	if(!boat() && GetGroundPlacementSurface(p,&hit,nil,true) && fabs(hit.z-p.z) < 2.f) p = hit;
	return p;
}

static bool segmentAtCursor(Junction &segment) {
	if(hoveredNode || CPad::IsCtrlDown() || CPad::IsShiftDown()) return false;
	rw::V3d hit, normal;
	bool surface = GetBrushSurfaceHit(&hit,&normal);
	if(surface && segment.find(hit,true)) return true;
	auto ray = TheCamera.m_mouseDir;
	auto eye = TheCamera.m_position;
	if(!gRenderSaCarPaths || fabs(ray.z) < 0.001f) return false;
	float t = -eye.z/ray.z;
	if(t <= 0 || (surface && length(scale(ray,t)) > length(sub(hit,eye)))) return false;
	auto water = add(eye,scale(ray,t));
	return segment.find(water,true,true);
}

static void drawTo(rw::V3d point) {
	Junction junction;
	junction.find(point);
	PathGraph g;
	if(!g.read(gAreas)){ report(g); return; }
	int prev = g.id(selectedAddress());
	int end = g.id(hoveredNode ? hoveredNode->address() : none);
	if(prev >= 0){
		auto start = getNodePosition(*selectedNode);
		auto diff = sub(point,start);
		if(length(diff) > PATH_DRAW_DIST){
			editor.message = "Move closer or add a nearer point first.";
			return;
		}
		int steps = (int)std::ceil(length(diff)/editor.spacing);
		for(int j = 1; j < steps; ++j){
			auto p = strokePoint(start,diff,j,steps);
			int k = newPoint(g,p);
			if(k < 0 || !g.connect(prev,k,editor.forward,editor.backward)){ report(g); return; }
			prev = k;
		}
	}
	if(end < 0) end = newPoint(g,point);
	if(end >= 0 && junction.a && !g.split(g.id(junction.a->address()),g.id(junction.b->address()),end)){
		report(g); return;
	}
	if(end < 0 || (prev >= 0 && !g.connect(prev,end,editor.forward,editor.backward))){
		report(g);
		return;
	}
	commit(g,end);
}

static bool reroute(PathGraph &g, int from, int to) {
	if(!g.compatible(from,to)) return g.fail("Choose nodes on the same network.");
	if(!g.vertices[from].vehicle) return g.mergePed(from,to);
	auto edges = g.vertices[from].edges;
	for(auto e : edges){
		if(e.to != to && g.vertices[to].edge(e.to) >= 0)
			return g.fail("Both nodes share a neighbour. Disconnect the duplicate branch first.");
		DiskCarPathLink style = {};
		bool toward = true;
		if(e.nav >= 0){
			style = g.navs[e.nav].data;
			toward = g.navs[e.nav].attached == e.to;
		}
		if(!g.disconnect(from,e.to)) return false;
		if(e.to != to && !g.connect(to,e.to,0,0,e.flags,&style,toward)) return false;
	}
	return g.erase(from);
}

void HandleEditor() {
	if(!gLoadSucceeded) return;
	if(CPad::IsMButtonClicked(3)){
		finishStroke();
		return;
	}
	if(!CPad::IsMButtonClicked(1)) return;
	// The normal render pass runs after input. Pick again with this frame's
	// cursor so a quick click never acts on the previous frame's node.
	hoveredNode = nil;
	if(gRenderSaPedPaths) drawNodeSet(false,true);
	if(gRenderSaCarPaths) drawNodeSet(true,true);
	if(editor.tool == Inspect){
		Junction segment;
		if(segmentAtCursor(segment)){
			selectOnly(segment.a);
			gSelectedLinkIndex = segment.link;
			return;
		}
		if(selectedNode && hoveredNode && CPad::IsCtrlDown() && hoveredNode != selectedNode){
			PathGraph g;
			int cost;
			std::vector<NodeAddress> chain;
			if(!g.read(gAreas) || !g.route(g.id(selectedAddress()),g.id(hoveredNode->address()),chain,cost)){
				report(g); return;
			}
			editor.extra.assign(chain.begin()+1,chain.end());
			editor.message = "Selected route in travel order.";
		}else if(CPad::IsShiftDown() && selectedNode){
			if(!hoveredNode) return;
			if(hoveredNode == selectedNode){
				if(editor.extra.empty()) selectOnly(nil);
				else{
					selectedNode = getNode(editor.extra.front());
					editor.extra.erase(editor.extra.begin());
					gSelectedLinkIndex = -1;
				}
				return;
			}
			auto &nodes = editor.extra;
			auto it = std::find_if(nodes.begin(),nodes.end(),[](NodeAddress a){ return getNode(a) == hoveredNode; });
			if(it == nodes.end()) nodes.push_back(hoveredNode->address());
			else nodes.erase(it);
		}else selectOnly(hoveredNode);
		return;
	}
	if(editor.tool == Draw){
		rw::V3d p;
		if(!cursorPosition(p)){ editor.message = boat() ? "Aim at the water plane." : "No ground under cursor."; return; }
		if(auto why = targetError(hoveredNode,p)){ editor.message = why; return; }
		if(!selectedNode && hoveredNode) selectOnly(hoveredNode);
		else drawTo(p);
		return;
	}
	if(!hoveredNode){ editor.message = "Click a visible node."; return; }
	if(!selectedNode){ selectOnly(hoveredNode); return; }
	if(auto why = targetError(hoveredNode,getNodePosition(*hoveredNode))){ editor.message = why; return; }
	PathGraph g;
	if(!g.read(gAreas)){ report(g); return; }
	int a = g.id(selectedAddress()), b = g.id(hoveredNode->address());
	if(editor.tool == Test){
		int cost;
		if(!g.route(a,b,editor.route,cost)){ report(g); return; }
		editor.message = std::to_string(editor.route.size())+" nodes, route cost "+std::to_string(cost);
		editor.issue = none;
	}else if(editor.tool == Merge){
		if(reroute(g,a,b) && commit(g,b)) selectOnly(nil);
		else report(g);
	}else{
		if(g.connect(a,b,editor.forward,editor.backward)) commit(g,b);
		else report(g);
	}
}

void DeleteNodes(bool reconnect) {
	if(!selectedNode || editor.tool != Inspect) return;
	PathGraph g;
	if(!g.read(gAreas)){ report(g); return; }
	int a = g.id(selectedAddress());
	auto &v = g.vertices[a];
	if(reconnect){
		if(v.edges.size() != 2 || !editor.extra.empty()) return;
		int b = v.edges.front().to;
		if(b == a || v.edges.back().to == a || b == v.edges.back().to){
			editor.message = "Reconnect needs two distinct neighbours.";
			return;
		}
		if((v.vehicle && !g.disconnect(a,b)) || !reroute(g,a,b)){ report(g); return; }
		commit(g,b);
		return;
	}
	for(auto addr : editor.extra)
		if(!g.erase(g.id(addr))){ report(g); return; }
	if(!g.erase(a)){ report(g); return; }
	commit(g,-1);
}

static void segmentAction(int action) {
	PathGraph g;
	if(!g.read(gAreas)){ report(g); return; }
	int a = g.id(selectedAddress());
	auto &v = g.vertices[a];
	if(gSelectedLinkIndex < 0 || gSelectedLinkIndex >= (int)v.edges.size()) return;
	auto e = v.edges[gSelectedLinkIndex];
	if(action == 0){
		if(e.to == a){ editor.message = "Cannot split a self-link."; return; }
		auto p = scale(add(getNodePosition(v.node),getNodePosition(g.vertices[e.to].node)),0.5f);
		int k = g.add(p.x,p.y,p.z,v.vehicle,v.node.waterNode(),v.node.speed());
		if(k < 0){ report(g); return; }
		g.vertices[k].node.raw.pathWidth = g.vertices[a].node.raw.pathWidth;
		g.vertices[k].node.setSpawnProbability(g.vertices[a].node.spawnProbability());
		if(g.split(a,e.to,k)) commit(g,k);
		else report(g);
	}else if(action == 1){
		if(g.disconnect(a,e.to)) commit(g,a);
		else report(g);
	}else if(e.nav >= 0){
		auto &l = g.navs[e.nav];
		if((l.attached != a && l.attached != e.to) ||
		   !exclusiveWaypoint({e.pedValue},selectedNode,getNode(g.vertices[e.to].node.address()))){
			editor.message = "Cannot reverse a shared or ambiguous waypoint.";
			return;
		}
		uint8 &f = l.data.laneFlags;
		f = (f & 0xc0) | ((f & 7)<<3) | ((f>>3)&7);
		int index = gSelectedLinkIndex;
		if(commit(g,a)) gSelectedLinkIndex = index;
	}
}

static void validatePaths() {
	editor.auditPending = false;
	editor.auditSummary.clear();
	editor.findings.clear();
	PathGraph g;
	if(!g.read(gAreas)){ report(g); return; }
	editor.repairSummary.clear();
	auto fixes = shiftedPedLinks(g);
	if(!fixes.empty()){
		auto &f = fixes.front();
		char msg[224];
		snprintf(msg,sizeof(msg),"%d shifted pedestrian links. First correction: %d:%d points to %d:%d instead of %d:%d.",
		         (int)fixes.size(),f.from.areaId,f.from.nodeId,f.before.areaId,f.before.nodeId,f.after.areaId,f.after.nodeId);
		editor.repairSummary = msg;
		editor.issue = f.from;
	}
	int isolated = 0, blocked = 0, groups = 0, duplicate = 0;
	int checked = 0;
	for(auto &v : g.vertices){
		bool dirty = gAreas[v.node.ownerAreaId].dirty;
		if(editor.modifiedOnly && !dirty) continue;
		++checked;
		auto warn = [&](const char *text){ editor.findings.push_back({v.node.address(),text}); };
		if(v.edges.empty()){ ++isolated; warn("Isolated node. Connect it to a neighbour or remove it."); }
		for(size_t i = 0; i < v.edges.size(); ++i){
			auto &e = v.edges[i];
			if(e.to < g.id(v.node.address()) && g.vertices[e.to].edge(g.id(v.node.address())) >= 0 &&
			   (!editor.modifiedOnly || gAreas[g.vertices[e.to].node.ownerAreaId].dirty)) continue;
			if(e.nav >= 0 && !(g.navs[e.nav].data.laneFlags & 63)){ ++blocked; warn("Closed segment. Add at least one lane."); }
			if(v.node.raw.floodFill != g.vertices[e.to].node.raw.floodFill){ ++groups; warn("Navigation groups differ. Reconnect this segment."); }
			if(v.edge(e.to) != (int)i){ ++duplicate; if(!editor.hideDuplicates) warn("Duplicate connection. Check the original data."); }
		}
	}
	char msg[192];
	snprintf(msg,sizeof(msg),"%d nodes checked. Isolated: %d   No lanes: %d   Group conflicts: %d   Duplicate links: %d",
	         checked,isolated,blocked,groups,duplicate);
	editor.auditSummary = checked ? msg : "No modified areas to check.";
	editor.finding = clamp(editor.finding,0,max(0,(int)editor.findings.size()-1));
}

static void labelNode(Node *node, const char *label) {
	if(!visible(node)) return;
	rw::V3d screen;
	float w,h;
	auto p = getNodePosition(*node);
	if(TheCamera.distanceTo(p) > PATH_DRAW_DIST || !Sprite::CalcScreenCoors(p,&screen,&w,&h,false)) return;
#ifdef IMGUI_HAS_VIEWPORT
	auto dl = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());
#else
	auto dl = ImGui::GetBackgroundDrawList();
#endif
	auto at = EditorUiPoint(screen.x,screen.y);
	float unit = ImGui::GetFontSize();
	auto size = ImGui::CalcTextSize(label);
	at.x -= size.x*0.5f;
	at.y -= unit*2.1f;
	dl->AddRectFilled(ImVec2(at.x-5,at.y-2),ImVec2(at.x+size.x+5,at.y+size.y+2),IM_COL32(12,21,34,224),4);
	dl->AddText(at,IM_COL32(255,255,255,255),label);
}

static void cursorHint(const char *hint, bool warning = false) {
	if(ImGui::GetIO().WantCaptureMouse || ImGui::IsMouseDragging(0) || ImGui::IsMouseDragging(2)) return;
	if(ImGui::BeginTooltip()){
		if(warning) ImGui::TextColored(ImVec4(1.f,0.65f,0.4f,1.f),"%s",hint);
		else ImGui::TextUnformatted(hint);
		ImGui::EndTooltip();
	}
}

void RenderEditor() {
	if(!Editing() || !gLoadSucceeded) return;
	if(!editor.extra.empty()) labelNode(selectedNode,"1");
	else if(selectedNode && editor.tool != Inspect)
		labelNode(selectedNode,editor.tool == Merge ? "Remove" : editor.tool == Test ? "A" : "From");
	if(!editor.route.empty()) labelNode(getNode(editor.route.back()),"B");
	for(size_t i = 0; i < editor.extra.size(); ++i){
		Node *n = getNode(editor.extra[i]);
		if(!visible(n)) continue;
		bool last = i+1 == editor.extra.size();
		drawNodeSphere(getNodePosition(*n),last ? cyan : yellow,isVehicleNode(n));
		if(last || editor.extra.size() < 16){
			char order[16];
			snprintf(order,sizeof(order),"%d",(int)i+2);
			labelNode(n,order);
		}
	}
	for(size_t i = 1; i < editor.route.size(); ++i){
		auto a = getNode(editor.route[i-1]), b = getNode(editor.route[i]);
		if(!a || !b || TheCamera.distanceTo(getNodePosition(*a)) > PATH_DRAW_DIST) continue;
		auto p = getNodePosition(*a), q = getNodePosition(*b);
		p.z += 0.5f; q.z += 0.5f;
		RenderLine(p,q,cyan,cyan);
		drawArrow(scale(add(p,q),0.5f),sub(q,p),3.f,cyan);
	}
	if(editor.tool == Inspect){
		Junction segment;
		if(!ImGui::GetIO().WantCaptureMouse && segmentAtCursor(segment)){
			RenderLine(getNodePosition(*segment.a),getNodePosition(*segment.b),cyan,cyan);
			cursorHint("Select segment");
		}
		if(hoveredNode && hoveredNode != selectedNode){
			char text[80];
			snprintf(text,sizeof(text),"%s  %d:%d",!isVehicleNode(hoveredNode) ? "Pedestrian" :
			         hoveredNode->waterNode() ? "Boat" : "Vehicle",hoveredNode->ownerAreaId,hoveredNode->index);
			cursorHint(text);
		}
		if(!selectedNode || !editor.extra.empty() || gSelectedLinkIndex < 0 ||
		   gSelectedLinkIndex >= selectedNode->numLinks()) return;
		auto &a = gAreas[selectedNode->ownerAreaId];
		int s = selectedNode->raw.baseLinkId+gSelectedLinkIndex;
		if(s < 0 || s >= (int)a.numAddresses) return;
		Node *other = getNode(a.nodeLinks[s]);
		if(other) RenderLine(getNodePosition(*selectedNode),getNodePosition(*other),yellow,yellow);
		return;
	}
	if(ImGui::GetIO().WantCaptureMouse || (editor.tool != Draw && !hoveredNode)) return;
	rw::V3d p;
	if(!cursorPosition(p)){ cursorHint(boat() ? "Aim at the water plane" : "No surface under cursor",true); return; }
	Junction junction;
	bool snap = editor.tool == Draw && junction.find(p);
	const char *why = targetError(hoveredNode,p);
	auto color = why ? red : snap ? yellow : cyan;
	if(snap) RenderLine(getNodePosition(*junction.a),getNodePosition(*junction.b),color,color);
	drawNodeSphere(p,color,hoveredNode ? isVehicleNode(hoveredNode) : !pedestrian());
	if(why){ if(!hoveredNode || hoveredNode != selectedNode) cursorHint(why,true); return; }
	if(!selectedNode){
		cursorHint(editor.tool == Merge ? "Pick node to remove" : snap ? "Start at new junction" :
		           hoveredNode ? "Start here" : "Place first node");
		return;
	}
	if(editor.tool == Test){
		cursorHint("Test route to this node");
		return;
	}
	auto a = getNodePosition(*selectedNode);
	auto d = sub(p,a);
	RenderLine(a,p,color,color);
	bool cars = isVehicleNode(selectedNode);
	if(editor.tool == Merge){
		drawArrow(scale(add(a,p),0.5f),d,3.f,color);
		cursorHint("Keep this node and transfer links here");
		return;
	}
	float arrowSize = min(3.f,length(d)*0.22f);
	if(cars && editor.forward) drawArrow(add(a,scale(d,0.56f)),d,arrowSize,color);
	if(cars && editor.backward) drawArrow(add(a,scale(d,0.44f)),scale(d,-1.f),arrowSize,color);
	int steps = editor.tool == Draw ? max(1,(int)std::ceil(length(d)/editor.spacing)) : 1;
	for(int j = 1; j < steps; ++j) drawNodeSphere(strokePoint(a,d,j,steps),cyan,cars);
	char hint[96];
	snprintf(hint,sizeof(hint),"%s  %.1f m  /  %d segment%s",snap ? "Join road" :
	         hoveredNode ? "Connect" : "Draw",length(d),steps,steps == 1 ? "" : "s");
	cursorHint(hint);
}

static void toolHint() {
	switch(editor.tool){
	case Inspect:
		if(!selectedNode){
			ImGui::TextWrapped("Click a node or segment to edit it. Choose Draw to start a new path.");
			ImGui::TextDisabled("Shift-click to add nodes. Ctrl-click for a route.");
		}else if(gGizmoEnabled) ImGui::TextWrapped("Drag the gizmo to move. Shift-click to add nodes or Ctrl-click to select a route.");
		else if(ImGui::Button("Enable movement gizmo")) gGizmoEnabled = true;
		break;
	case Draw:
		ImGui::TextWrapped(selectedNode ? "Click to extend. Right-click or Esc to finish." :
		                   "Click the ground or an existing node to start.");
		ImGui::TextWrapped("Yellow joins a segment. Hold Alt to skip snapping.");
		break;
	case Connect:
		ImGui::TextWrapped(selectedNode ? "Click the next node to connect it. Right-click to finish." :
		                   "Pick the first node. Connect links existing nodes without adding points.");
		break;
	case Test:
		ImGui::TextWrapped(selectedNode ? "Pick a destination for the cyan route from A." :
		                   "Pick a start node, then a destination. The test checks lane directions and navigation groups.");
		break;
	case Merge:
		ImGui::TextWrapped(selectedNode ? "Click the node to keep. It will receive the removed node's links. Esc cancels." :
		                   "Pick the node to remove first, then the one to keep.");
		break;
	}
}

// The native lane fields are relative to a stored endpoint. Show the actual
// travel directions relative to the selected node instead.
static bool laneControls(int &out, int &back) {
	ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x*0.52f);
	bool changed = ImGui::SliderInt("Forward lanes",&out,back ? 0 : 1,7,"%d",ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("Lanes going from the selected node to the next one.");
	changed |= ImGui::SliderInt("Return lanes",&back,out ? 0 : 1,7,"%d",ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("Lanes coming back to the selected node. Set to zero for one-way traffic.");
	ImGui::PopItemWidth();
	return changed;
}

static void segmentLanes() {
	auto &area = gAreas[selectedNode->ownerAreaId];
	int s = selectedNode->raw.baseLinkId+gSelectedLinkIndex;
	if(s < 0 || s >= (int)area.nodeLinks.size() || s >= (int)area.naviLinks.size()) return;
	auto addr = area.naviLinks[s];
	auto navi = getPreviewTrafficNavi(addr);
	Node *target = getNode(area.nodeLinks[s]);
	if(!navi || !target) return;
	bool toward = navi->attachedAreaId == target->ownerAreaId && navi->attachedNodeId == target->index;
	if(!exclusiveWaypoint(addr,selectedNode,target) ||
	   (!toward && (navi->attachedAreaId != selectedNode->ownerAreaId || navi->attachedNodeId != selectedNode->index))){
		ImGui::TextWrapped("Shared or ambiguous waypoint. Lane controls are read-only.");
		return;
	}
	int out = toward ? getNaviSameLanes(*navi) : getNaviOppositeLanes(*navi);
	int back = toward ? getNaviOppositeLanes(*navi) : getNaviSameLanes(*navi);
	if(laneControls(out,back)){
		setNaviSameLanes(*navi,toward ? out : back);
		setNaviOppositeLanes(*navi,toward ? back : out);
		markAreaDirty(addr.areaId());
	}
}

static void editBatchProperties() {
	bool road = isVehicleNode(selectedNode) && !selectedNode->waterNode();
	for(auto a : editor.extra){
		auto n = getNode(a);
		road &= n && isVehicleNode(n) && !n->waterNode();
	}
	if(!ImGui::TreeNode("Apply to selection")) return;
	ImGui::TextWrapped("Values start from node 1. Change a field to apply just that field to all selected nodes.");
	int speed = selectedNode->speed();
	const char *speeds[] = {"Slow","Normal","Fast","Normal (3)"};
	bool setSpeed = road && ImGui::Combo("Speed",&speed,speeds,4);
	float width = selectedNode->width()*2.f;
	bool setWidth = ImGui::DragFloat("Width",&width,0.125f,0.f,31.875f,"%.3f m",ImGuiSliderFlags_AlwaysClamp);
	int density = selectedNode->spawnProbability();
	bool setDensity = ImGui::SliderInt("Density",&density,0,15,"%d",ImGuiSliderFlags_AlwaysClamp);
	bool off = selectedNode->isSwitchedOff();
	bool setOff = ImGui::Checkbox("Switched off",&off);
	if(setWidth || setSpeed || setDensity || setOff){
		auto apply = [&](Node *n){
			if(!n) return;
			if(setOff) n->setSwitchedOff(off);
			if(setWidth) n->setWidth(width*0.5f);
			if(setSpeed) n->setSpeed(speed);
			if(setDensity) n->setSpawnProbability(density);
			setAreaDirty(n->ownerAreaId,false);
		};
		apply(selectedNode);
		for(auto a : editor.extra) apply(getNode(a));
		recordChange(ImGui::IsMouseDown(0));
		touchChangeSeq();
	}
	ImGui::TreePop();
}

static void inspector() {
	if(!selectedNode) return;
	ensureSelectedLinkIndex();
	ImGui::SeparatorText("Selection");
	ImGui::Text("%s   %d:%d   |   %d selected",!isVehicleNode(selectedNode) ? "Pedestrian" :
	            selectedNode->waterNode() ? "Boat" : "Vehicle",selectedNode->ownerAreaId,
	            selectedNode->index,1+(int)editor.extra.size());
	if(editor.extra.empty() && ImGui::Button("Extend")){
		if(!matchesPreset(selectedNode)){
			editor.preset = !isVehicleNode(selectedNode) ? 4 : selectedNode->waterNode() ? 5 : 0;
			editor.forward = editor.backward = 1;
		}
		editor.tool = Draw;
		selectOnly(selectedNode);
		return;
	}
	if(editor.extra.empty()) ImGui::SameLine();
	if(ImGui::Button("Delete")){ DeleteNodes(false); return; }
	if(selectedNode->numLinks() == 2 && editor.extra.empty()){
		ImGui::SameLine();
		if(ImGui::Button("Delete & reconnect")){ DeleteNodes(true); return; }
		ImGui::SetItemTooltip("Keep the second segment's lanes and flags.");
	}
	if(!editor.extra.empty()){
		editBatchProperties();
		ImGui::TextWrapped("Shape follows selection order. Level uses the height of node 1.");
		if(ImGui::Button("Level Z")) editGroup(Level);
		ImGui::SameLine();
		if(ImGui::Button("Duplicate")) editGroup(Duplicate);
		ImGui::SetItemTooltip("Copy selected nodes and their internal links 8 m east.");
		if(editor.extra.size() > 1){
			if(ImGui::Button("Straighten & space")) editGroup(Straighten);
			ImGui::SameLine();
			if(ImGui::Button("Smooth")) editGroup(Smooth);
		}
		return;
	}
	if(gSelectedLinkIndex >= 0){
		auto &area = gAreas[selectedNode->ownerAreaId];
		ImGui::SeparatorText("Connected segments");
		for(int j = 0; j < selectedNode->numLinks(); ++j){
			int s = selectedNode->raw.baseLinkId+j;
			if(s < 0 || s >= (int)area.numAddresses) continue;
			Node *n = getNode(area.nodeLinks[s]);
			if(!n) continue;
			char label[96];
			int forward = 0, back = 0;
			if(isVehicleNode(n)){
				getPreviewDirectedVehicleLink(selectedAddress(),n->address(),nil,nil,nil,&forward);
				getPreviewDirectedVehicleLink(n->address(),selectedAddress(),nil,nil,nil,&back);
			}
			snprintf(label,sizeof(label),"To %d:%d    %d m    %d out / %d in##edge%d",
			         n->ownerAreaId,n->index,area.linkLengths[s],forward,back,j);
			if(!isVehicleNode(n)) snprintf(label,sizeof(label),"To %d:%d    %d m##edge%d",
			                               n->ownerAreaId,n->index,area.linkLengths[s],j);
			if(n == selectedNode) snprintf(label,sizeof(label),"Self-link (imported)##edge%d",j);
			else if(!isVehicleNode(n) && !findReciprocalLinkSlot(selectedAddress(),n->address(),nil,nil))
				snprintf(label,sizeof(label),"To %d:%d    %d m    one-way##edge%d",n->ownerAreaId,n->index,area.linkLengths[s],j);
			if(ImGui::Selectable(label,gSelectedLinkIndex == j)) gSelectedLinkIndex = j;
		}
		if(isVehicleNode(selectedNode)) segmentLanes();
		if(ImGui::Button("Split in half")){ segmentAction(0); return; }
		ImGui::SameLine();
		if(ImGui::Button("Disconnect")){ segmentAction(1); return; }
		if(isVehicleNode(selectedNode)){
			ImGui::SameLine();
			if(ImGui::Button("Reverse lanes")){ segmentAction(2); return; }
		}
	}
	if(ImGui::CollapsingHeader("Node properties")) drawNodeEditor();
	if(ImGui::CollapsingHeader("Advanced links and signals")) drawLinksEditor();
	recordChange(ImGui::IsMouseDown(0));
}

static void locate(NodeAddress addr) {
	auto n = getNode(addr);
	if(!n) return;
	editor.tool = Inspect;
	selectOnly(n);
	showLayer(!isVehicleNode(n));
	auto p = getNodePosition(*n);
	TheCamera.setTarget(p);
	TheCamera.m_position = add(p,{0,-14,20});
}

static void auditPanel() {
	if(!editor.auditOpen) return;
	ImGui::SeparatorText("Network check");
	if(ImGui::Checkbox("Modified areas only",&editor.modifiedOnly)){
		editor.finding = 0;
		editor.auditPending = true;
	}
	if(ImGui::Checkbox("Hide duplicate findings",&editor.hideDuplicates)){
		editor.finding = 0;
		editor.auditPending = true;
	}
	ImGui::SameLine();
	if(ImGui::SmallButton("Dismiss")){
		editor.auditOpen = false;
		editor.findings.clear();
		editor.auditSummary.clear();
		return;
	}
	if(editor.auditPending && !ImGui::IsMouseDown(0)) validatePaths();
	if(editor.auditPending) return;
	if(!editor.repairSummary.empty()){
		ImGui::TextWrapped("%s",editor.repairSummary.c_str());
		if(ImGui::Button("Repair pedestrian links")){ repairPedLinks(); return; }
	}
	ImGui::TextWrapped("%s",editor.auditSummary.c_str());
	if(editor.findings.empty()) return;
	int n = (int)editor.findings.size();
	if(ImGui::SmallButton("Previous")) editor.finding = (editor.finding+n-1)%n;
	ImGui::SameLine(); ImGui::Text("%d / %d",editor.finding+1,n);
	ImGui::SameLine();
	if(ImGui::SmallButton("Next")) editor.finding = (editor.finding+1)%n;
	auto &f = editor.findings[editor.finding];
	ImGui::SameLine();
	if(ImGui::SmallButton("Locate")) locate(f.addr);
	ImGui::TextWrapped("%d:%d  %s",f.addr.areaId,f.addr.nodeId,f.hint);
}

// Queue at the root ImGui scope so menu, shortcut and panel share one prompt.
bool DeferOverwrite(void (*resume)()) {
	if(editor.confirmingSave || editor.savedDestination >= 0 ||
	   gSaveDestination != SAVE_DESTINATION_ORIGINAL_FILES || !HasDirtyAreas()) return false;
	if(!editor.pendingSave) editor.pendingSave = resume;
	return true;
}

void DrawOverwritePrompt() {
	if(!editor.pendingSave) return;
	const char *title = "Overwrite loaded path files?";
	if(!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
	if(!ImGui::BeginPopupModal(title,nil,ImGuiWindowFlags_AlwaysAutoResize)) return;
	int n = GetDirtyAreaCount();
	ImGui::Text("This will replace %d path file%s in place.",n,n == 1 ? "" : "s");
	ImGui::TextUnformatted("Further direct saves overwrite without asking until reload.");
	ImGui::TextUnformatted("For a copy, cancel and choose File > Save Target > Mod Loader.");
	void (*resume)() = nullptr;
	if(ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)){
		editor.pendingSave = nullptr;
		ImGui::CloseCurrentPopup();
	}
	ImGui::SetItemDefaultFocus();
	ImGui::SameLine();
	if(ImGui::Button("Overwrite and continue")){
		resume = editor.pendingSave;
		editor.pendingSave = nullptr;
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
	if(resume){
		editor.confirmingSave = true;
		resume();
		editor.confirmingSave = false;
	}
}

static void savePathsFromPanel() {
	if(DeferOverwrite(savePathsFromPanel)) return;
	int saved = 0;
	if(SaveDirtyAreas(&saved)){
		editor.message = "Saved "+std::to_string(saved)+(saved == 1 ? " area." : " areas.");
		Toast(TOAST_SAVE,"%s",editor.message.c_str());
	}else Toast(TOAST_SAVE,"%s",editor.message.c_str());
}

static void savePanel() {
	int dirty = GetDirtyAreaCount();
	bool overrides = editor.savedDestination == SAVE_DESTINATION_MODLOADER;
	bool conflict = overrides && gSaveDestination != SAVE_DESTINATION_MODLOADER;
	bool exportCopy = gSaveDestination == SAVE_DESTINATION_MODLOADER;
	int count = dirty;
	if(exportCopy && editor.savedDestination == SAVE_DESTINATION_ORIGINAL_FILES)
		for(int i = 0; i < 64; ++i)
			if(editor.published[i] && !gAreas[i].dirty) ++count;

	ImGui::BeginDisabled(editor.undo.empty());
	if(ImGui::Button("Undo")) History(false);
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(editor.redo.empty());
	if(ImGui::Button("Redo")) History(true);
	ImGui::EndDisabled();
	ImGui::SameLine();
	if(ImGui::Button("Validate")){
		editor.auditOpen = editor.focusAudit = true;
		editor.auditPending = true;
		editor.finding = 0;
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!dirty || conflict);
	if(ImGui::Button(exportCopy ? "Export paths" : "Save paths")) savePathsFromPanel();
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Write only path areas. Ctrl+S saves the entire map.");

	ImGui::AlignTextToFramePadding();
	ImGui::Text("%d modified",dirty);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(-1);
	if(ImGui::BeginCombo("##mapTarget",exportCopy ? "Mod Loader copy" : "Loaded files (direct)")){
		ImGui::TextDisabled("Map save target (all tools)");
		if(ImGui::Selectable("Export to modloader/Ariane",exportCopy)) gSaveDestination = SAVE_DESTINATION_MODLOADER;
		ImGui::BeginDisabled(overrides);
		if(ImGui::Selectable("Write to loaded files",!exportCopy)) gSaveDestination = SAVE_DESTINATION_ORIGINAL_FILES;
		ImGui::EndDisabled();
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("Same as File > Save Target. Applies to the whole map.");
	if(conflict) ImGui::TextWrapped("Select Mod Loader copy to keep linked overrides together.");
	if(dirty && editor.offerExport && !exportCopy){
		if(ImGui::Button("Export linked paths to Mod Loader")){
			gSaveDestination = SAVE_DESTINATION_MODLOADER;
			savePathsFromPanel();
		}
		ImGui::SetItemTooltip("Switch the map save target and export the entire linked set to modloader/Ariane.");
	}
	if(dirty && !conflict){
		char label[96];
		snprintf(label,sizeof(label),"Review %d file%s to %s",count,count == 1 ? "" : "s",exportCopy ? "export" : "overwrite");
		if(ImGui::SmallButton(label)) ImGui::OpenPopup("Path targets");
		ImGui::SetNextWindowSizeConstraints(ImVec2(0,0),ImVec2(30*ImGui::GetFontSize(),14*ImGui::GetFontSize()));
		if(ImGui::BeginPopup("Path targets")){
			ImGui::TextUnformatted(exportCopy ? "Export destinations" : "Files to overwrite");
			ImGui::Separator();
			for(int i = 0; i < 64; ++i){
				if(!gAreas[i].dirty && !(exportCopy && editor.savedDestination == SAVE_DESTINATION_ORIGINAL_FILES && editor.published[i])) continue;
				char logical[256], target[1024];
				const char *path = gAreas[i].sourcePath;
				if(exportCopy) path = buildAreaLogicalPathForActiveSource(i,logical,sizeof(logical)) &&
				    BuildModloaderLogicalExportPath(logical,target,sizeof(target)) ? target : "Unavailable";
				ImGui::TextWrapped("%s",path);
			}
			ImGui::EndPopup();
		}
	}
}

void DrawEditor() {
	if(!editor.open) return;
	if(!Editing() || gBrushMode || gPlaceMode || gPrefabPlaceMode || WaterLevel::gWaterEditMode){
		ToggleEditor();
		return;
	}
	changeVisibility();
	if(editor.tool == Draw && selectedNode && !matchesPreset(selectedNode)) editor.tool = Inspect;
	bool open = true;
	if(!ImGui::IsMouseDown(0)) editor.dragging = false;
	if(!ImGui::GetIO().WantCaptureKeyboard && !ImGui::IsAnyItemActive() && !CPad::IsCtrlDown() && !CPad::IsAltDown()){
		for(int i = 0; i < 5; ++i)
			if(CPad::IsKeyJustDown('1'+i) && editor.tool != i) chooseTool((PathTool)i);
	}
	if(CPad::IsKeyJustDown(KEY_ESC) && !ImGui::GetIO().WantTextInput){
		finishStroke();
	}
	float unit = ImGui::GetFontSize();
	auto view = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(ImVec2(view->WorkPos.x+view->WorkSize.x-unit,view->WorkPos.y+unit),
	                        ImGuiCond_FirstUseEver,ImVec2(1,0));
	ImGui::SetNextWindowSizeConstraints(ImVec2(29*unit,21*unit),ImVec2(FLT_MAX,FLT_MAX));
	ImGui::SetNextWindowSize(ImVec2(31*unit,min(39*unit,view->WorkSize.y-2*unit)),ImGuiCond_FirstUseEver);
	if(ImGui::Begin("Path Editor",&open)){
		if(!gLoadSucceeded){
			DrawInfoPanel();
		}else{
			const char *names[] = {"Select","Draw","Connect","Test route","Merge"};
			for(int i = 0; i < 5; ++i){
				if(i) ImGui::SameLine();
				bool active = editor.tool == i;
				if(active) ImGui::PushStyleColor(ImGuiCol_Button,ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
				if(ImGui::Button(names[i])){
					if(!active) chooseTool((PathTool)i);
				}
				if(active) ImGui::PopStyleColor();
				ImGui::SetItemTooltip("%s  [%d]",names[i],i+1);
			}
			ImGui::Separator();
			if(!editor.message.empty()) ImGui::TextWrapped("%s",editor.message.c_str());
			if(getNode(editor.issue) && ImGui::SmallButton("Locate issue")) locate(editor.issue);
			float footer = 4*ImGui::GetFrameHeightWithSpacing()+ImGui::GetStyle().ItemSpacing.y;
			ImGui::BeginChild("PathDetails",ImVec2(0,max(4*unit,ImGui::GetContentRegionAvail().y-footer)));
			static PathTool previous = Inspect;
			if(previous != editor.tool || editor.focusAudit) ImGui::SetScrollY(0);
			editor.focusAudit = false;
			previous = editor.tool;
			toolHint();
			if(editor.tool == Draw || editor.tool == Connect){
				if(editor.tool == Draw){
					if(ImGui::Combo("Preset",&editor.preset,presets,IM_ARRAYSIZE(presets))){
						editor.forward = editor.preset == 2 || editor.preset == 3 ? 2 : 1;
						editor.backward = editor.preset == 1 ? 0 : editor.forward;
						showLayer(pedestrian());
						selectOnly(matchesPreset(selectedNode) ? selectedNode : nil);
					}
					ImGui::SliderInt("Max spacing",&editor.spacing,5,100,"%d m",ImGuiSliderFlags_AlwaysClamp);
				}
				if(editor.tool == Draw ? !pedestrian() : !selectedNode || isVehicleNode(selectedNode)){
					laneControls(editor.forward,editor.backward);
				}
			}
			if(editor.tool != Inspect && selectedNode){
				ImGui::Text("%s %d:%d",editor.tool == Merge ? "Remove" : editor.tool == Test ? "Start" : "From",selectedNode->ownerAreaId,selectedNode->index);
				ImGui::SameLine();
				if(ImGui::SmallButton(editor.tool == Draw ? "Finish stroke" : "Clear start")) selectOnly(nil);
			}
			auditPanel();
			if(editor.tool == Inspect) inspector();
			ImGui::SeparatorText("View");
			if(ImGui::Checkbox("Vehicles",&gRenderSaCarPaths)) changeVisibility();
			ImGui::SameLine(); if(ImGui::Checkbox("Peds",&gRenderSaPedPaths)) changeVisibility();
			ImGui::SameLine(); ImGui::Checkbox("Arrows",&editor.arrows);
			ImGui::SameLine(); ImGui::Checkbox("Grid",&gRenderSaAreaGrid);
			if(ImGui::TreeNode("Traffic preview")){
				if(ImGui::Checkbox("Cars",&gRenderSaCarPathTraffic) && gRenderSaCarPathTraffic) gRenderSaCarPaths = true;
				ImGui::SameLine();
				if(ImGui::Checkbox("Walkers",&gRenderSaPedPathWalkers) && gRenderSaPedPathWalkers) gRenderSaPedPaths = true;
				ImGui::SliderInt("Car count",&gSaCarPathTrafficCount,1,32);
				ImGui::SliderInt("Ped count",&gSaPedPathWalkerCount,1,32);
				ImGui::TreePop();
			}
			ImGui::EndChild();
			ImGui::Separator();
			savePanel();
		}
	}
	ImGui::End();
	if(!open && editor.open) ToggleEditor();
}
