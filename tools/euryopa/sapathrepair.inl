// A stale neighbouring file can still point to a valid (but different) ped
// after vehicles were inserted before the pedestrian table. Never infer a
// reverse edge simply because one is missing: custom paths can be directed.
struct PedFix {
	NodeAddress from, before, after;
	int slot;
};
static std::vector<PedFix> shiftedPedLinks(const PathGraph &g) {
	struct BorderEdge { int src, dst, slot, length; };
	std::vector<std::vector<BorderEdge>> borders(64*64);
	for(int i = 0; i < (int)g.vertices.size(); ++i){
		auto &v = g.vertices[i];
		int a = v.node.ownerAreaId;
		if(v.vehicle || gAreas[a].compact) continue;
		for(int j = 0; j < (int)v.edges.size(); ++j){
			auto &e = v.edges[j];
			auto &w = g.vertices[e.to];
			int b = w.node.ownerAreaId;
			if(a == b || gAreas[b].compact || w.edge(i) >= 0) continue;
			borders[a*64+b].push_back({i,e.to,v.node.raw.baseLinkId+j,e.distance});
		}
	}
	auto distance = [&](int a,int b){
		auto &p = g.vertices[a].node;
		auto &q = g.vertices[b].node;
		float x = p.x()-q.x(), y = p.y()-q.y(), z = p.z()-q.z();
		return std::sqrt(x*x+y*y+z*z);
	};
	std::vector<PedFix> result;
	for(int k = 0; k < 64*64; ++k){
		auto &bad = borders[k];
		auto &good = borders[(k%64)*64+k/64];
		// Require a complete one-to-one match with the same index shift
		// on at least two independent crossings of this border.
		if(bad.size() < 2 || bad.size() != good.size()) continue;
		std::sort(good.begin(),good.end(),[](const BorderEdge &a,const BorderEdge &b){ return a.dst < b.dst; });
		int delta = 0;
		std::vector<PedFix> batch;
		for(auto &e : bad){
			if(!e.length || distance(e.src,e.dst) <= e.length+10) break;
			int target = -1;
			auto it = std::lower_bound(good.begin(),good.end(),e.src,
			                           [](const BorderEdge &a,int id){ return a.dst < id; });
			for(; it != good.end() && it->dst == e.src; ++it){
				auto &r = *it;
				if(r.length != e.length ||
				   std::fabs(distance(e.src,r.src)-e.length) > 1.5f) continue;
				if(target >= 0){ target = -1; break; }
				target = r.src;
			}
			if(target < 0 || (delta && target-e.dst != delta) ||
			   g.vertices[e.src].edge(target) >= 0 ||
			   g.vertices[e.src].node.raw.baseLinkId+g.vertices[e.src].edge(e.dst) != e.slot) break;
			delta = target-e.dst;
			batch.push_back({g.vertices[e.src].node.address(),g.vertices[e.dst].node.address(),
			                 g.vertices[target].node.address(),e.slot});
		}
		if(batch.size() == bad.size())
			result.insert(result.end(),batch.begin(),batch.end());
	}
	return result;
}

static void repairPedLinks() {
	recordChange(false);
	PathGraph g;
	if(!g.read(gAreas)){ report(g); return; }
	auto fixes = shiftedPedLinks(g);
	if(fixes.empty()) return;
	for(auto &fix : fixes){
		gAreas[fix.from.areaId].nodeLinks[fix.slot] = fix.after;
		editor.changed[fix.from.areaId] = true;
	}
	recordChange(false);
	touchChangeSeq();
	editor.message = "Repaired "+std::to_string(fixes.size())+" pedestrian links. Review before saving or Undo.";
}
