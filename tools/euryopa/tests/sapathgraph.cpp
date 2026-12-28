// c++ -std=c++14 -O2 tests/sapathgraph.cpp -o /tmp/path-test
// /tmp/path-test [directory containing NODES0.DAT ... NODES63.DAT]
#include <cassert>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <memory>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <vector>
#include <algorithm>
#include <queue>
#include <fstream>
using uint8 = uint8_t;
using uint16 = uint16_t;
using uint32 = uint32_t;
using int8 = int8_t;
using int16 = int16_t;
#define nil nullptr
static int clamp(int v,int a,int b) { return std::min(b,std::max(a,v)); }
#include "../sapathgraph.h"
#include "sapathsession.inl"
using namespace SAPaths;

static std::vector<uint8> bytes(const AreaData &a) {
	std::vector<uint8> data;
	buildAreaFileData(a,data);
	return data;
}
static void verify(const std::vector<AreaData> &areas) {
	PathGraph check;
	assert(check.read(areas.data()));
	std::vector<AreaData> out;
	assert(check.compile(areas.data(),out));
	for(int i = 0; i < 64; ++i){
		auto data = bytes(areas[i]);
		AreaData roundtrip;
		assert(parseAreaData(i,data,"","",&roundtrip,nullptr,nullptr,0));
		assert(bytes(roundtrip) == data);
		assert(bytes(out[i]) == data);
	}
}
// Directed pedestrian arcs and self references occur together in exports.
static void testCompact() {
	std::vector<AreaData> src(64), out;
	for(auto &area : src) area.loaded = area.compact = true;
	PathGraph g;
	assert(g.read(src.data()));
	int a = g.add(10,10,0,false,false,0), b = g.add(30,10,0,false,false,0);
	int c = g.add(50,10,0,false,false,0);
	assert(g.addPedArc(a,a,{a,-1,0,0,0}));
	assert(g.addPedArc(a,b,{b,-1,0,0,0}));
	assert(g.addPedArc(b,c,{c,-1,0,0,0}));
	assert(g.compile(src.data(),out));
	verify(out);
	auto &area = out[36];
	assert(area.numAddresses == 3);
	auto data = bytes(area);
	assert(data.size() == 20+3*28+768+3*7);
	AreaData parsed = {};
	assert(parseAreaData(36,data,"","",&parsed,nil,nil,0) && parsed.compact);
	data.resize(2048);
	assert(parseAreaData(36,data,"","",&parsed,nil,nil,0) && bytes(parsed) == data);
	data.resize(20+3*28+768+3*7);
	data[20+3*28+3*4] = 0;
	assert(!parseAreaData(36,data,"","",nil,nil,nil,0));
	data[20+3*28+3*4] = 255;
	data.pop_back();
	assert(!parseAreaData(36,data,"","",nil,nil,nil,0));
	parsed.intersections[1] = 3;
	data = bytes(parsed);
	assert(parseAreaData(36,data,"","",&parsed,nil,nil,0) && !parsed.compact && parsed.intersections[1] == 3);
	PathGraph h;
	assert(h.read(out.data()));
	assert(h.move(b,32,10,0) && h.vertices[a].edges[1].distance == 22 && h.vertices[b].edges[0].distance == 18);
	int mid = h.add(20,10,0,false,false,0);
	assert(h.split(a,b,mid) && h.vertices[mid].edge(a) < 0 && h.vertices[b].edge(mid) < 0);
	assert(h.mergePed(mid,b) && h.vertices[a].edge(b) >= 0 && h.vertices[b].edge(a) < 0);
	assert(h.erase(b) && h.vertices[a].edges.size() == 1 && h.vertices[a].edge(a) == 0);
	assert(h.erase(a));
	assert(h.compile(out.data(),src));
	verify(src);
	puts("OK: compact, sector padding, crossing flags, directed edit and self-link deletion");
}

#ifndef _WIN32
static void testSavePack(const std::vector<AreaData> &src) {
	editor = EditorState{};
	selectedNode = nullptr;
	std::copy(src.begin(),src.end(),gAreas);
	rememberAreas();
	PathGraph g;
	assert(g.read(gAreas));
	int car = -1, ped = -1;
	for(int i = 0; i < (int)g.vertices.size(); ++i){
		auto &v = g.vertices[i];
		if(car < 0 && v.vehicle && !v.edges.empty() && v.edges.front().to != i) car = i;
		if(ped < 0 && !v.vehicle && v.edge(i) >= 0) ped = i;
	}
	assert(car >= 0);
	auto &node = g.vertices[car].node;
	node.setSpeed((node.speed()+1)%4);
	if(ped >= 0){
		Node p = g.vertices[ped].node;
		assert(g.move(ped,p.x(),p.y(),p.z()+0.25f));
	}
	assert(commit(g,car));
	History(false);
	for(int i = 0; i < 64; ++i) assert(bytes(src[i]) == bytes(gAreas[i]));
	History(true);
	char dir[] = "/tmp/ariane-compat-XXXXXX";
	assert(mkdtemp(dir));
	exportRoot = dir;
	gSaveDestination = SAVE_DESTINATION_MODLOADER;
	int saved = 0;
	assert(SaveDirtyAreas(&saved) && saved > 0);
	auto reloaded = src;
	int count = 0;
	for(int i = 0; i < 64; ++i){
		auto name = exportRoot+"/"+std::to_string(i)+".dat";
		std::ifstream in(name,std::ios::binary);
		if(!in.good()){ assert(bytes(src[i]) == bytes(gAreas[i])); continue; }
		++count;
		std::vector<uint8> data((std::istreambuf_iterator<char>(in)),{});
		assert(data != bytes(src[i]));
		assert(parseAreaData(i,data,"","",&reloaded[i],nil,nil,0));
		assert(bytes(reloaded[i]) == bytes(gAreas[i]));
		in.close();
		assert(remove(name.c_str()) == 0);
	}
	assert(count == saved && rmdir(dir) == 0);
	verify(reloaded);
	printf("OK: edit, undo, redo, disk save, reload (%d areas written)\n",count);
}
#endif

static void testShiftedBorder() {
	editor = EditorState{};
	selectedNode = nullptr;
	for(auto &a : gAreas){ a = AreaData{}; a.loaded = true; }
	PathGraph g;
	assert(g.read(gAreas));
	for(int y : {100,200}) g.add(-250,y,0,false,false,1);
	for(int y : {100,200}){
		int a = g.add(-5,y,0,false,false,1);
		int b = g.add(5,y,0,false,false,1);
		assert(g.connect(a,b,0,0));
	}
	std::vector<AreaData> out;
	assert(g.compile(gAreas,out));
	std::copy(out.begin(),out.end(),gAreas);
	auto &border = gAreas[36];
	for(int i = 0; i < 2; ++i) border.nodeLinks[i].nodeId -= 2;
	auto broken = bytes(border);
	rememberAreas();
	PathGraph check;
	assert(check.read(gAreas));
	assert(shiftedPedLinks(check).size() == 2);
	border.compact = true;
	assert(shiftedPedLinks(check).empty());
	border.compact = false;
	int saved = 0;
	assert(!SaveDirtyAreas(&saved) && !saved && editor.auditOpen);
	repairPedLinks();
	assert(bytes(border) == bytes(out[36]) && border.dirty && !gAreas[35].dirty);
	History(false);
	assert(bytes(border) == broken && !border.dirty);
	History(true);
	assert(bytes(border) == bytes(out[36]));
	puts("OK: stale pedestrian border, compact exclusion, repair, undo and redo");
}

int main(int argc,char **argv) {
	testSession();
	testShiftedBorder();
	testCompact();
	std::vector<AreaData> src(64), out;
	for(int i = 0; i < 64; ++i){
		src[i].loaded = true;
		if(argc > 1){
			std::ifstream f(std::string(argv[1])+"/NODES"+std::to_string(i)+".DAT",std::ios::binary);
			if(!f) f.open(std::string(argv[1])+"/Nodes"+std::to_string(i)+".dat",std::ios::binary);
			assert(f.good());
			std::vector<uint8> data((std::istreambuf_iterator<char>(f)),{});
			assert(parseAreaData(i,data,"","",&src[i],nullptr,nullptr,0));
			assert(bytes(src[i]) == data);
			if(src[i].sectorPadded || !src[i].numAddresses) continue;
			data.pop_back();
			assert(!parseAreaData(i,data,"","",nullptr,nullptr,nullptr,0));
		}
	}
	verify(src);
	if(argc > 1){
#ifndef _WIN32
		testSavePack(src);
#endif
		PathGraph streets;
		assert(streets.read(src.data()));
		int first = 0;
		auto edge = streets.vertices[first].edges.front();
		Node p = streets.vertices[first].node, q = streets.vertices[edge.to].node;
		int k = streets.add((p.x()+q.x())/2,(p.y()+q.y())/2,(p.z()+q.z())/2,true,p.waterNode(),1);
		assert(k >= 0 && streets.split(first,edge.to,k));
		assert(streets.compile(src.data(),out));
		int changes = 0;
		for(int i = 0; i < 64; ++i) changes += bytes(src[i]) != bytes(out[i]);
		printf("Original network split: %d modified areas\n",changes);
		assert(changes > 0 && changes < 10);
		verify(out);
	}
	PathGraph g;
	assert(g.read(src.data()));
	int a = g.add(-30,55,4,true,false,1), b = g.add(10,55,4,true,false,1);
	int c = g.add(-10,55,4,true,false,1);
	assert(g.connect(a,b,2,0));
	assert(g.split(a,b,c));
	assert(g.compile(src.data(),out));
	verify(out);
	auto from = g.vertices[a].node.address(), to = g.vertices[b].node.address();
	PathGraph h;
	assert(h.read(out.data()));
	int cost = -1;
	std::vector<NodeAddress> path;
	assert(h.route(h.id(from),h.id(to),path,cost) && path.size() == 3 && cost == 40);
	assert(!h.route(h.id(to),h.id(from),path,cost));
	assert(g.position(a,-10,55,4));
	assert(g.position(c,10,55,4));
	assert(g.position(b,30,55,4));
	assert(g.refresh(a) && g.refresh(c) && g.refresh(b));
	assert(g.move(c,2,56,4));
	assert(g.compile(src.data(),out));
	verify(out);
	assert(g.vertices[c].node.ownerAreaId == g.vertices[b].node.ownerAreaId);
	assert(g.erase(c));
	assert(g.compile(src.data(),out));
	assert(g.vertices[a].node.raw.floodFill != g.vertices[b].node.raw.floodFill);
	verify(out);
	int ped = g.add(5,5,0,false,false,0);
	assert(!g.connect(a,ped,1,1));
	assert(!g.connect(a,a,1,1));
	assert(g.add(3000,0,0,true,false,0) == -1);
	assert(g.connect(ped,g.add(7,8,1,false,false,0),0,0,3));
	assert(g.compile(src.data(),out));
	verify(out);
	printf("OK: 64 areas, %d original nodes, roundtrip, split, one-way, migration, delete, pedestrian links\n",g.start[64]);
}
