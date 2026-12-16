// Link with autocol.cpp and the same include paths as euryopa, assertions enabled.
#include "../euryopa.h"
#include "../autocol.h"
#include <cstdio>
#include <cstring>
#include <cstdint>

template<class T> static T readField(const std::vector<char> &bytes, size_t pos)
{
	T value;
	assert(pos + sizeof(value) <= bytes.size());
	memcpy(&value, &bytes[pos], sizeof(value));
	return value;
}

int main()
{
	rw::V3d points[] = {{0,0,0}, {310.123f,0,0}, {0,1,0}};
	rw::Triangle face = {};
	face.v[1] = 1;
	face.v[2] = 2;
	rw::MorphTarget morph = {};
	morph.vertices = points;
	rw::Geometry geo = {};
	geo.numVertices = 3;
	geo.numTriangles = 1;
	geo.triangles = &face;
	geo.morphTargets = &morph;
	rw::Atomic atomic = {};
	atomic.geometry = &geo;
	std::vector<char> bytes;
	char err[256] = {};
	AutoColStats stats;
	assert(GenerateCol1FromAtomic(&atomic, "test", bytes, &stats, err, sizeof(err)));
	assert(bytes.size() == 144 && !memcmp(bytes.data(), "COLL", 4));
	assert(readField<uint32_t>(bytes, 4) == bytes.size()-8);
	assert(!strcmp(bytes.data()+8, "test") && readField<uint32_t>(bytes, 84) == 3);
	assert(readField<float>(bytes, 100) == points[1].x);
	assert(readField<uint32_t>(bytes, 124) == 1 && readField<uint32_t>(bytes, 136) == 2);
	assert(!GenerateCol3FromAtomic(&atomic, "test", bytes, &stats, err, sizeof(err)));
	points[1].x = 2;
	assert(GenerateCol3FromAtomic(&atomic, "test", bytes, &stats, err, sizeof(err)));
	assert(!memcmp(bytes.data(), "COL3", 4));
	face.v[2] = 1;
	assert(!GenerateCol1FromAtomic(&atomic, "test", bytes, &stats, err, sizeof(err)));
	puts("OK: COL1 float geometry, face offsets, COL3 range and degenerate triangles");
}
