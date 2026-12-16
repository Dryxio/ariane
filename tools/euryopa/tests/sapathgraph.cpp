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
int main(int argc,char **argv) {
	testSession();
	std::vector<AreaData> src(64), out;
	for(int i = 0; i < 64; ++i){
		src[i].loaded = true;
		if(argc > 1){
			std::ifstream f(std::string(argv[1])+"/NODES"+std::to_string(i)+".DAT",std::ios::binary);
			assert(f.good());
			std::vector<uint8> data((std::istreambuf_iterator<char>(f)),{});
			assert(parseAreaData(i,data,"","",&src[i],nullptr,nullptr,0));
			assert(bytes(src[i]) == data);
			data.pop_back();
			assert(!parseAreaData(i,data,"","",nullptr,nullptr,nullptr,0));
		}
	}
	verify(src);
	if(argc > 1){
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
