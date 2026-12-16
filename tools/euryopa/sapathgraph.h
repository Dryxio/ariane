#pragma once
#include "sapathdata.h"

namespace SAPaths {

// Addresses are only assigned at compile time. During one edit even deleted
// vertices keep their slot, so incoming edges never follow a shifted index.
struct PathGraph {
	struct Arc {
		int to, nav;
		uint8 distance, flags;
		uint16 pedValue;
	};
	struct Vertex {
		Node node;
		bool vehicle, removed, regroup;
		std::vector<Arc> edges;
		int edge(int to) const {
			for(size_t i = 0; i < edges.size(); ++i)
				if(edges[i].to == to) return (int)i;
			return -1;
		}
	};
	struct Nav {
		DiskCarPathLink data;
		int attached, area, refs;
		bool removed;
	};
	std::vector<Vertex> vertices;
	std::vector<Nav> navs;
	int start[65] = {}, navStart[65] = {};
	const char *error = nullptr;
	int problem = -1;

	bool fail(const char *why, int id = -1) {
		error = why;
		problem = id;
		return false;
	}
	int id(NodeAddress a) const {
		return a.areaId < 64 && a.nodeId < start[a.areaId+1]-start[a.areaId] ?
		       start[a.areaId]+a.nodeId : -1;
	}
	bool read(const AreaData *areas) {
		for(int i = 0; i < 64; ++i){
			const AreaData &a = areas[i];
			if(!a.loaded) return fail("Load all 64 areas before editing.");
			start[i+1] = start[i] + (int)a.nodes.size();
			navStart[i+1] = navStart[i] + (int)a.naviNodes.size();
		}
		vertices.reserve(start[64]+16);
		navs.reserve(navStart[64]+16);
		for(int i = 0; i < 64; ++i){
			const AreaData &a = areas[i];
			for(auto &d : a.naviNodes){
				int attached = id({d.attachedAreaId,d.attachedNodeId});
				if(attached < 0) return fail("Lane waypoint references a missing node.");
				navs.push_back({d,attached,i,0,false});
			}
		}
		for(int i = 0; i < 64; ++i){
			const AreaData &a = areas[i];
			int expected = 0;
			for(auto &n : a.nodes){
				int k = (int)vertices.size();
				bool car = n.index < a.numVehicleNodes;
				vertices.push_back({n,car,false,false,{}});
				if(id(n.address()) != k || (n.numLinks() && n.raw.baseLinkId != expected) ||
				   expected+n.numLinks() > (int)a.numAddresses)
					return fail("Inconsistent node address or link range.",k);
				auto &edges = vertices.back().edges;
				edges.reserve(n.numLinks());
				for(int j = 0; j < n.numLinks(); ++j){
					int s = expected++, to = id(a.nodeLinks[s]), nav = -1;
					if(to < 0) return fail("Link to a missing node.", k);
					CarPathLinkAddress l = a.naviLinks[s];
					if(car){
						if(!l.isValid() || l.nodeId() >= areas[l.areaId()].naviNodes.size())
							return fail("Vehicle link has no valid lane waypoint.",k);
						nav = navStart[l.areaId()]+l.nodeId();
						++navs[nav].refs;
					}
					edges.push_back({to, nav, a.linkLengths[s], a.intersections[s], l.raw});
				}
			}
			if(expected != (int)a.numAddresses) return fail("Unreferenced link slots in source.");
		}
		for(int i = 0; i < start[64]; ++i)
			for(auto &e : vertices[i].edges){
				auto &b = vertices[e.to];
				if(b.vehicle != vertices[i].vehicle || (b.vehicle && b.edge(i) < 0))
					return fail("Missing return link or mixed vehicle and pedestrian networks.",i);
			}
		return true;
	}
	static bool inRange(float x, float y, float z) {
		return x >= -3000 && x < 3000 && y >= -3000 && y < 3000 && z >= -4096 && z < 4096;
	}
	int add(float x, float y, float z, bool car, bool boat, int speed) {
		if(!inRange(x,y,z)){
			fail("Outside the San Andreas path grid.");
			return -1;
		}
		Node n = {};
		n.setPosition(x,y,z);
		n.ownerAreaId = findAreaIdForPosition(n.x(),n.y());
		n.raw.totalDistFromOrigin = 0x7ffe;
		n.setWaterNode(boat);
		n.setSpeed(speed);
		n.setSpawnProbability(15);
		vertices.push_back({n,car,false,true,{}});
		return (int)vertices.size()-1;
	}
	bool compatible(int a, int b) const {
		return vertices[a].vehicle == vertices[b].vehicle &&
			vertices[a].node.waterNode() == vertices[b].node.waterNode();
	}
	bool geometry(int a, int b, uint8 &distance, int nav) {
		auto &p = vertices[a].node;
		auto &q = vertices[b].node;
		float dx = q.x()-p.x(), dy = q.y()-p.y(), dz = q.z()-p.z();
		float horizontal = std::sqrt(dx*dx+dy*dy);
		float d = std::sqrt(horizontal*horizontal+dz*dz);
		if(d < 0.125f || (nav >= 0 && horizontal < 0.125f))
			return fail("Separate overlapping nodes first.",a);
		if(d > 255) return fail("Segment exceeds 255 m. Insert a node in between.",a);
		distance = (uint8)clamp((int)std::round(d),1,255);
		if(nav >= 0){
			Nav &l = navs[nav];
			auto &v = l.data;
			v.x = (p.raw.x+q.raw.x)/2;
			v.y = (p.raw.y+q.raw.y)/2;
			float scale = (l.attached == b ? 100.f : -100.f)/horizontal;
			v.dirX = (int8)std::round(dx*scale);
			v.dirY = (int8)std::round(dy*scale);
			l.area = findAreaIdForPosition(v.x/8.f,v.y/8.f);
		}
		return true;
	}
	bool connect(int a, int b, int forward, int backward, uint8 flags = 0,
	             const DiskCarPathLink *style = nullptr, bool towardB = true) {
		if(a == b || vertices[a].edge(b) >= 0 || vertices[b].edge(a) >= 0) return fail("Choose two different, unconnected nodes.",a);
		if(!compatible(a,b)) return fail("Choose nodes on the same network.",a);
		auto &p = vertices[a], &q = vertices[b];
		size_t maxLinks = p.vehicle ? 15 : 11;
		if(p.edges.size() >= maxLinks || q.edges.size() >= maxLinks) return fail("Node link limit reached.",a);
		int nav = -1;
		if(p.vehicle){
			if(!style && !(forward || backward)) return fail("At least one lane is required.",a);
			nav = (int)navs.size();
			DiskCarPathLink data = {};
			if(style) data = *style;
			else data.laneFlags = forward | (backward << 3);
			navs.push_back({data,towardB ? b : a,0,2,false});
		}
		uint8 dist;
		if(!geometry(a,b,dist,nav)) return false;
		p.edges.push_back({b,nav,dist,flags,0});
		q.edges.push_back({a,nav,dist,flags,0});
		p.regroup = q.regroup = true;
		return true;
	}
	// Imported pedestrian arcs can be directed. Preserve their order, flags
	// and opaque lane values. Never infer a reverse arc from a self reference.
	bool addPedArc(int from, int to, Arc arc) {
		auto &v = vertices[from];
		if(v.edges.size() >= 11) return fail("Pedestrian link limit reached.",from);
		arc.to = to;
		if(from != to && !geometry(from,to,arc.distance,-1)) return false;
		v.edges.push_back(arc);
		v.regroup = vertices[to].regroup = true;
		return true;
	}
	bool mergePed(int from, int to) {
		if(from == to || vertices[from].vehicle || !compatible(from,to))
			return fail("Choose two different pedestrian nodes.");
		auto &src = vertices[from], &dst = vertices[to];
		for(auto arc : src.edges){
			if(arc.to == from || arc.to == to) continue;
			if(dst.edge(arc.to) >= 0) return fail("Disconnect the duplicate branch first.");
			if(!addPedArc(to,arc.to,arc)) return false;
		}
		for(int k = 0; k < (int)vertices.size(); ++k){
			auto &u = vertices[k];
			if(k == from || k == to || u.vehicle) continue;
			for(auto &arc : u.edges){
				if(arc.to != from) continue;
				if(u.edge(to) >= 0) return fail("Disconnect the duplicate branch first.");
				arc.to = to;
				if(!geometry(k,to,arc.distance,-1)) return false;
				u.regroup = true;
			}
		}
		dst.regroup = true;
		return erase(from);
	}
	bool disconnect(int a, int b) {
		if(!vertices[a].vehicle){
			auto &x = vertices[a], &y = vertices[b];
			int i = x.edge(b), j = y.edge(a);
			if(i < 0 && j < 0) return fail("No connection between these nodes.",a);
			if(i >= 0) x.edges.erase(x.edges.begin()+i);
			if(a != b && j >= 0) y.edges.erase(y.edges.begin()+j);
			x.regroup = y.regroup = true;
			return true;
		}
		if(a == b) return fail("Cannot disconnect a vehicle loop.",a);
		for(int from : {a,b}){
			auto &v = vertices[from];
			int to = from == a ? b : a;
			int idx = v.edge(to);
			if(idx < 0) return fail("No connection between these nodes.",from);
			int nav = v.edges[idx].nav;
			if(nav >= 0 && --navs[nav].refs == 0) navs[nav].removed = true;
			v.edges.erase(v.edges.begin()+idx);
			if(v.edge(to) >= 0) return fail("Ambiguous duplicate connection.",from);
			v.regroup = true;
		}
		return true;
	}
	bool erase(int a) {
		auto &v = vertices[a];
		while(!v.edges.empty())
			if(!disconnect(a,v.edges.back().to)) return false;
		if(!v.vehicle){
			for(auto &w : vertices){
				auto it = std::remove_if(w.edges.begin(),w.edges.end(),[a](const Arc &e){ return e.to == a; });
				if(it != w.edges.end()){
					w.edges.erase(it,w.edges.end());
					w.regroup = true;
				}
			}
		}
		v.removed = true;
		return true;
	}
	bool split(int a, int b, int mid) {
		int idx = vertices[a].edge(b);
		if(idx < 0) return fail("Select an existing connection.");
		if(a == b) return fail("Cannot split a self-link.",a);
		Arc old = vertices[a].edges[idx];
		if(old.nav < 0){
			if(vertices[mid].vehicle) return fail("Select a pedestrian node.",mid);
			int rev = vertices[b].edge(a);
			Arc back = rev >= 0 ? vertices[b].edges[rev] : Arc{};
			if(!disconnect(a,b) || !addPedArc(a,mid,old) || !addPedArc(mid,b,old)) return false;
			return rev < 0 || (addPedArc(b,mid,back) && addPedArc(mid,a,back));
		}
		DiskCarPathLink style = {};
		bool toward = true;
		if(old.nav >= 0){
			style = navs[old.nav].data;
			toward = navs[old.nav].attached == b;
		}
		if(!disconnect(a,b)) return false;
		// Keep the signal on the half adjoining the original stop end.
		bool stopAtB = toward == !!(style.laneFlags & 64);
		auto first = style, second = style;
		(stopAtB ? first : second).flags &= ~3;
		return connect(a,mid,0,0,old.flags,&first,toward) &&
		       connect(mid,b,0,0,old.flags,&second,toward);
	}
	bool position(int a, float x, float y, float z) {
		if(!inRange(x,y,z)) return fail("Outside the San Andreas path grid.",a);
		auto &v = vertices[a];
		v.node.setPosition(x,y,z);
		v.node.ownerAreaId = findAreaIdForPosition(v.node.x(),v.node.y());
		return true;
	}
	bool refresh(int a) {
		auto &v = vertices[a];
		if(!v.vehicle){
			for(auto &e : v.edges)
				if(e.to != a && !geometry(a,e.to,e.distance,-1)) return false;
			for(int k = 0; k < (int)vertices.size(); ++k){
				if(k == a || vertices[k].vehicle) continue;
				for(auto &e : vertices[k].edges)
					if(e.to == a && !geometry(k,a,e.distance,-1)) return false;
			}
			return true;
		}
		for(auto &e : v.edges){
			if(e.to == a) continue;
			auto &w = vertices[e.to];
			int reverse = w.edge(a);
			if(reverse < 0) return fail("Missing return link.",a);
			auto &back = w.edges[reverse];
			if(e.nav >= 0 && (back.nav != e.nav || navs[e.nav].refs != 2))
				return fail("Shared or asymmetric lane waypoint. Disconnect before moving.",a);
			if(!geometry(a,e.to,e.distance,e.nav)) return false;
			back.distance = e.distance;
		}
		return true;
	}
	bool move(int a, float x, float y, float z) {
		return position(a,x,y,z) && refresh(a);
	}
	int lanes(const Arc &e) const {
		if(e.nav < 0) return 1;
		auto &nav = navs[e.nav];
		return (nav.data.laneFlags >> (nav.attached == e.to ? 0 : 3)) & 7;
	}
	bool route(int a, int b, std::vector<NodeAddress> &path, int &cost) {
		path.clear();
		if(!compatible(a,b)) return fail("Start and end must use the same network.");
		if(vertices[a].node.raw.floodFill != vertices[b].node.raw.floodFill)
			return fail("Different navigation groups. Connect the networks first.");
		using Step = std::pair<int,int>;
		std::priority_queue<Step,std::vector<Step>,std::greater<Step>> queue;
		std::vector<int> dist(vertices.size(),0x7ffe), prev(vertices.size(),-1);
		queue.emplace(0,a);
		dist[a] = 0;
		while(!queue.empty()){
			int v = queue.top().second, d = queue.top().first;
			queue.pop();
			if(dist[v] != d) continue;
			if(v == b){
				for(int k = b; k >= 0; k = prev[k]) path.push_back(vertices[k].node.address());
				std::reverse(path.begin(),path.end());
				cost = d;
				return true;
			}
			for(auto &e : vertices[v].edges){
				int next = d+e.distance;
				if(!lanes(e) || next >= dist[e.to] || !compatible(v,e.to) ||
				   vertices[e.to].node.isSwitchedOff()) continue;
				dist[e.to] = next;
				prev[e.to] = v;
				queue.emplace(next,e.to);
			}
		}
		return fail("No route. Check one-way lanes, disabled nodes and gaps.");
	}
	// Preserve vanilla group numbers on untouched components. After a cut,
	// the largest remaining piece retains the previous number.
	void groups() {
		// Navigation groups follow weak connectivity, routing follows outgoing arcs.
		std::vector<std::vector<int>> incoming(vertices.size());
		for(int i = 0; i < (int)vertices.size(); ++i)
			if(!vertices[i].vehicle)
				for(auto &e : vertices[i].edges) incoming[e.to].push_back(i);
		std::vector<bool> seen(vertices.size());
		std::vector<std::vector<int>> pieces;
		bool used[256] = {};
		for(int i = 0; i < (int)vertices.size(); ++i){
			if(seen[i] || vertices[i].removed) continue;
			std::vector<int> part(1,i);
			seen[i] = true;
			bool edit = false;
			for(size_t k = 0; k < part.size(); ++k){
				auto &v = vertices[part[k]];
				edit |= v.regroup;
				for(int prev : incoming[part[k]])
					if(!seen[prev]){
						seen[prev] = true;
						part.push_back(prev);
					}
				for(auto &e : v.edges)
					if(!seen[e.to]){
						seen[e.to] = true;
						part.push_back(e.to);
					}
			}
			if(edit) pieces.push_back(std::move(part));
			else used[vertices[i].node.raw.floodFill] = true;
		}
		std::stable_sort(pieces.begin(),pieces.end(),[](const std::vector<int> &a,const std::vector<int> &b){
			return a.size() > b.size();
		});
		// Vanilla deliberately reuses group IDs across disconnected networks.
		// An unrelated component must not force the whole main road network
		// to be relabelled when one street is added.
		bool retained[256] = {};
		int reuse = 128;
		for(auto &p : pieces){
			int count[256] = {}, g = 0;
			for(int k : p){
				int prev = vertices[k].node.raw.floodFill;
				if(prev && !retained[prev] && ++count[prev] > count[g]) g = prev;
			}
			if(!g){
				for(g = 1; g < 256 && used[g]; ++g){}
				if(g == 256){
					g = reuse++;
					if(reuse == 256) reuse = 128;
				}
			}
			retained[g] = used[g] = true;
			for(int k : p) vertices[k].node.raw.floodFill = (uint8)g;
		}
	}

	bool compile(const AreaData *src, std::vector<AreaData> &out) {
		groups();
		out.assign(64,AreaData{});
		std::vector<int> order[64];
		for(bool vehicle : {true,false})
			for(int i = 0; i < (int)vertices.size(); ++i){
				auto &v = vertices[i];
				if(v.removed || v.vehicle != vehicle) continue;
				auto &n = v.node;
				int a = n.ownerAreaId;
				if(order[a].size() >= 65535) return fail("Too many nodes in this area.",i);
				n.raw.areaId = a;
				n.index = n.raw.nodeId = (uint16)order[a].size();
				order[a].push_back(i);
				if(vehicle) ++out[a].numVehicleNodes;
			}
		// CarCtrl also chooses direction by comparing region/index. A move or
		// insertion can reverse that order, including on an existing one-way.
		for(int i = 0; i < (int)vertices.size(); ++i){
			for(auto &e : vertices[i].edges){
				if(e.nav < 0 || navs[e.nav].refs != 2) continue;
				auto &l = navs[e.nav];
				auto a = vertices[i].node.address(), b = vertices[e.to].node.address();
				if(a.areaId > b.areaId || (a.areaId == b.areaId && a.nodeId >= b.nodeId)) continue;
				if(l.attached == i) continue;
				auto &d = l.data;
				if(l.attached == e.to){
					d.dirX = -d.dirX;
					d.dirY = -d.dirY;
					d.laneFlags = ((d.laneFlags ^ 64) & 0xc0) |
					              ((d.laneFlags & 7) << 3) | ((d.laneFlags >> 3) & 7);
				}else{
					// A previously shared vanilla waypoint lost its original edge.
					l.attached = i;
					uint8 unused;
					if(!geometry(i,e.to,unused,e.nav)) return false;
				}
				l.attached = i;
			}
		}
		std::vector<uint16> raw(navs.size());
		for(size_t i = 0; i < navs.size(); ++i){
			auto &l = navs[i];
			if(l.removed) continue;
			if(vertices[l.attached].removed) return fail("Another waypoint still uses the deleted node.");
			auto at = vertices[l.attached].node.address();
			l.data.attachedAreaId = at.areaId;
			l.data.attachedNodeId = at.nodeId;
			auto &list = out[l.area].naviNodes;
			if(list.size() >= (l.area == 63 ? 1023u : 1024u))
				return fail("Lane waypoint limit reached in this area.",l.attached);
			raw[i] = (uint16)((l.area<<10) | list.size());
			list.push_back(l.data);
		}
		for(int i = 0; i < 64; ++i){
			auto &a = out[i];
			auto &old = src[i];
			a.loaded = true;
			a.compact = old.compact;
			a.sectorPadded = old.sectorPadded;
			memcpy(a.logicalPath,old.logicalPath,sizeof(a.logicalPath));
			memcpy(a.sourcePath,old.sourcePath,sizeof(a.sourcePath));
			a.numNodes = (uint32)order[i].size();
			a.numPedNodes = a.numNodes-a.numVehicleNodes;
			a.numCarPathLinks = (uint32)a.naviNodes.size();
			a.nodes.reserve(a.numNodes);
			for(int k : order[i]){
				auto &v = vertices[k];
				Node n = v.node;
				if(a.nodeLinks.size() > 32767 || a.nodeLinks.size()+v.edges.size() > 32768-NUM_DYNAMIC_LINK_SLOTS)
					return fail("Too many links for a signed 16-bit offset.",k);
				n.raw.baseLinkId = (int16)a.nodeLinks.size();
				n.setNumLinks((int)v.edges.size());
				a.nodes.push_back(n);
				for(auto &e : v.edges){
					a.nodeLinks.push_back(vertices[e.to].node.address());
					a.naviLinks.push_back({e.nav >= 0 ? raw[e.nav] : e.pedValue});
					a.linkLengths.push_back(e.distance);
					a.intersections.push_back(e.flags);
				}
			}
			a.numAddresses = (uint32)a.nodeLinks.size();
			if(a.numAddresses || a.compact){
				// The game streams three spare tables, but no spare lane IDs.
				for(int j = 0; j < NUM_DYNAMIC_LINK_SLOTS; ++j){
					size_t s = old.numAddresses+j;
					a.nodeLinks.push_back(old.numAddresses ? old.nodeLinks[s] : NodeAddress{0xffff,0});
					a.linkLengths.push_back(old.numAddresses ? old.linkLengths[s] : 0);
					a.intersections.push_back(old.numAddresses ? old.intersections[s] : 0);
				}
			}
		}
		return true;
	}
};
}
