#pragma once

namespace SAPaths {
static const int NUM_PATH_AREAS = 64;
static const int NUM_DYNAMIC_LINK_SLOTS = 16*12;
static const float PATH_POS_SCALE = 1.0f/8.0f;
static const float PATH_WIDTH_SCALE = 1.0f/16.0f;
static const float NAVI_POS_SCALE = 1.0f/8.0f;
static const float NAVI_WIDTH_SCALE = 1.0f/16.0f;
static const float AREA_SIZE = 750.0f;
struct NodeAddress {
	uint16 areaId;
	uint16 nodeId;

	bool isValid(void) const {
		return areaId != 0xFFFF && nodeId != 0xFFFF;
	}
};

struct CarPathLinkAddress {
	uint16 raw;

	bool isValid(void) const {
		return raw != 0xFFFF;
	}
	uint16 areaId(void) const { return raw >> 10; }
	uint16 nodeId(void) const { return raw & 0x03FF; }
};

struct DiskNode {
	uint32 next;
	uint32 prev;
	int16 x, y, z;
	int16 totalDistFromOrigin;
	int16 baseLinkId;
	uint16 areaId;
	uint16 nodeId;
	uint8 pathWidth;
	uint8 floodFill;
	uint8 flags0;
	uint8 flags1;
	uint8 flags2;
	uint8 flags3;
};

struct DiskCarPathLink {
	int16 x, y;
	uint16 attachedAreaId;
	uint16 attachedNodeId;
	int8 dirX, dirY;
	uint8 pathWidth;
	uint8 laneFlags;
	uint16 flags;
};

static_assert(sizeof(NodeAddress) == 4, "NodeAddress size mismatch");
static_assert(sizeof(CarPathLinkAddress) == 2, "CarPathLinkAddress size mismatch");
static_assert(sizeof(DiskNode) == 28, "DiskNode size mismatch");
static_assert(sizeof(DiskCarPathLink) == 14, "DiskCarPathLink size mismatch");

struct Node {
	DiskNode raw;
	uint16 ownerAreaId;
	uint32 index;

	int numLinks(void) const { return raw.flags0 & 0x0F; }
	void setNumLinks(int n) { raw.flags0 = (raw.flags0 & 0xF0) | (n & 0x0F); }

	bool onDeadEnd(void) const { return (raw.flags0 & 0x10) != 0; }
	void setOnDeadEnd(bool b) { raw.flags0 = b ? raw.flags0 | 0x10 : raw.flags0 & ~0x10; }

	bool isSwitchedOff(void) const { return (raw.flags0 & 0x20) != 0; }
	void setSwitchedOff(bool b) { raw.flags0 = b ? raw.flags0 | 0x20 : raw.flags0 & ~0x20; }

	bool roadBlocks(void) const { return (raw.flags0 & 0x40) != 0; }
	void setRoadBlocks(bool b) { raw.flags0 = b ? raw.flags0 | 0x40 : raw.flags0 & ~0x40; }

	bool waterNode(void) const { return (raw.flags0 & 0x80) != 0; }
	void setWaterNode(bool b) { raw.flags0 = b ? raw.flags0 | 0x80 : raw.flags0 & ~0x80; }

	bool switchedOffOriginal(void) const { return (raw.flags1 & 0x01) != 0; }
	void setSwitchedOffOriginal(bool b) { raw.flags1 = b ? raw.flags1 | 0x01 : raw.flags1 & ~0x01; }

	bool dontWander(void) const { return (raw.flags1 & 0x04) != 0; }
	void setDontWander(bool b) { raw.flags1 = b ? raw.flags1 | 0x04 : raw.flags1 & ~0x04; }

	int speed() const { return (raw.flags1 >> 4) & 3; }
	void setSpeed(int v) { raw.flags1 = (raw.flags1 & ~0x30) | ((v & 3) << 4); }

	int spawnProbability(void) const { return raw.flags2 & 0x0F; }
	void setSpawnProbability(int n) { raw.flags2 = (raw.flags2 & 0xF0) | (n & 0x0F); }

	int behaviourType(void) const { return (raw.flags2 >> 4) & 0x0F; }
	void setBehaviourType(int n) { raw.flags2 = (raw.flags2 & 0x0F) | ((n & 0x0F) << 4); }

	float x(void) const { return raw.x * PATH_POS_SCALE; }
	float y(void) const { return raw.y * PATH_POS_SCALE; }
	float z(void) const { return raw.z * PATH_POS_SCALE; }
	void setPosition(float px, float py, float pz) {
		raw.x = (int16)(px / PATH_POS_SCALE);
		raw.y = (int16)(py / PATH_POS_SCALE);
		raw.z = (int16)(pz / PATH_POS_SCALE);
	}

	float width(void) const { return raw.pathWidth * PATH_WIDTH_SCALE; }
	void setWidth(float w) { raw.pathWidth = (uint8)clamp((int)(w / PATH_WIDTH_SCALE + 0.5f), 0, 255); }

	NodeAddress address(void) const { return { raw.areaId, raw.nodeId }; }
};

struct AreaData {
	bool loaded;
	// Compact exporters omit the spare lengths and the intersection table.
	bool compact;
	bool sectorPadded;
	bool dirty;
	char logicalPath[256];
	char sourcePath[1024];
	uint32 numNodes;
	uint32 numVehicleNodes;
	uint32 numPedNodes;
	uint32 numCarPathLinks;
	uint32 numAddresses;
	std::vector<Node> nodes;
	std::vector<DiskCarPathLink> naviNodes;
	std::vector<NodeAddress> nodeLinks;
	std::vector<CarPathLinkAddress> naviLinks;
	std::vector<uint8> linkLengths;
	std::vector<uint8> intersections;
};

static bool
readExact(const uint8 *data, size_t dataSize, size_t *offset, void *buf, size_t size)
{
	if(data == nil || offset == nil || *offset > dataSize || size > dataSize - *offset)
		return false;
	memcpy(buf, data + *offset, size);
	*offset += size;
	return true;
}

template <class T>
static void
appendBytes(std::vector<uint8> &out, const T &value)
{
	const uint8 *src = (const uint8*)&value;
	out.insert(out.end(), src, src + sizeof(T));
}

template <class T>
static void
appendBytes(std::vector<uint8> &out, const std::vector<T> &values)
{
	if(values.empty())
		return;
	const uint8 *src = (const uint8*)&values[0];
	out.insert(out.end(), src, src + sizeof(T)*values.size());
}

static bool
parseAreaData(int areaId, const std::vector<uint8> &fileData, const char *sourcePath,
              const char *logicalPath,
              AreaData *outArea, size_t *outRequiredBytes, char *outReason, size_t outReasonSize)
{
	size_t offset = 0;
	if(outRequiredBytes)
		*outRequiredBytes = 0;
	if(outReason && outReasonSize > 0)
		outReason[0] = '\0';
	if(fileData.empty()){
		if(outReason && outReasonSize > 0)
			snprintf(outReason, outReasonSize, "empty_data");
		return false;
	}
	const uint8 *fileBytes = &fileData[0];

	AreaData area = {};
	if(logicalPath){
		strncpy(area.logicalPath, logicalPath, sizeof(area.logicalPath)-1);
		area.logicalPath[sizeof(area.logicalPath)-1] = '\0';
	}
	strncpy(area.sourcePath, sourcePath, sizeof(area.sourcePath)-1);
	area.sourcePath[sizeof(area.sourcePath)-1] = '\0';

	if(!readExact(fileBytes, fileData.size(), &offset, &area.numNodes, sizeof(area.numNodes)) ||
	   !readExact(fileBytes, fileData.size(), &offset, &area.numVehicleNodes, sizeof(area.numVehicleNodes)) ||
	   !readExact(fileBytes, fileData.size(), &offset, &area.numPedNodes, sizeof(area.numPedNodes)) ||
	   !readExact(fileBytes, fileData.size(), &offset, &area.numCarPathLinks, sizeof(area.numCarPathLinks)) ||
	   !readExact(fileBytes, fileData.size(), &offset, &area.numAddresses, sizeof(area.numAddresses))){
		if(outRequiredBytes)
			*outRequiredBytes = 5*sizeof(uint32);
		if(outReason && outReasonSize > 0)
			snprintf(outReason, outReasonSize, "short_header");
		return false;
	}

	size_t numLinkSlots = area.numAddresses > 0 ? size_t(area.numAddresses) + NUM_DYNAMIC_LINK_SLOTS : 0;
	size_t requiredBytes = 5*sizeof(uint32) +
		sizeof(DiskNode)*area.numNodes +
		sizeof(DiskCarPathLink)*area.numCarPathLinks;
	if(area.numAddresses > 0){
		requiredBytes += sizeof(NodeAddress)*numLinkSlots;
		requiredBytes += sizeof(CarPathLinkAddress)*area.numAddresses;
		requiredBytes += sizeof(uint8)*numLinkSlots;
		requiredBytes += sizeof(uint8)*numLinkSlots;
	}
	if(outRequiredBytes)
		*outRequiredBytes = requiredBytes;

	if(area.numNodes > 65535 || area.numCarPathLinks > 1024 || area.numAddresses > 32768 ||
	   area.numVehicleNodes > area.numNodes || area.numPedNodes != area.numNodes - area.numVehicleNodes){
		if(outReason && outReasonSize > 0)
			snprintf(outReason, outReasonSize, "invalid_counts");
		return false;
	}

	area.nodes.resize(area.numNodes);
	for(uint32 i = 0; i < area.numNodes; i++){
		if(!readExact(fileBytes, fileData.size(), &offset, &area.nodes[i].raw, sizeof(DiskNode))){
			if(outReason && outReasonSize > 0)
				snprintf(outReason, outReasonSize, "short_nodes");
			return false;
		}
		area.nodes[i].ownerAreaId = areaId;
		area.nodes[i].index = i;
	}

	area.naviNodes.resize(area.numCarPathLinks);
	if(!area.naviNodes.empty() &&
	   !readExact(fileBytes, fileData.size(), &offset,
	              &area.naviNodes[0], sizeof(DiskCarPathLink)*area.naviNodes.size())){
		if(outReason && outReasonSize > 0)
			snprintf(outReason, outReasonSize, "short_navis");
		return false;
	}

	// Accept only the exact compact footprint (possibly rounded up to an
	// IMG sector with zero padding) with all 192 spare addresses marked free.
	// Never zero-fill a partially present table in an ordinary vanilla file.
	size_t compactEnd = offset + sizeof(NodeAddress)*NUM_DYNAMIC_LINK_SLOTS +
	                    size_t(area.numAddresses)*(sizeof(NodeAddress)+sizeof(CarPathLinkAddress)+1);
	size_t sectorEnd = (compactEnd+2047)/2048*2048;
	bool padded = fileData.size() == sectorEnd && sectorEnd > compactEnd;
	if((fileData.size() == compactEnd || padded) &&
	   fileData.size() != requiredBytes){
		bool valid = true;
		for(size_t j = offset + sizeof(NodeAddress)*area.numAddresses;
		    j < offset + sizeof(NodeAddress)*(area.numAddresses+NUM_DYNAMIC_LINK_SLOTS); j += 4){
			if(fileBytes[j] != 255 || fileBytes[j+1] != 255 || fileBytes[j+2] || fileBytes[j+3]){
				valid = false;
				break;
			}
		}
		for(size_t j = compactEnd; valid && j < fileData.size(); ++j) valid = fileBytes[j] == 0;
		area.compact = valid;
		area.sectorPadded = valid && padded;
		if(valid){
			numLinkSlots = area.numAddresses + NUM_DYNAMIC_LINK_SLOTS;
			if(outRequiredBytes) *outRequiredBytes = compactEnd;
		}
	}

	if(area.numAddresses > 0 || area.compact){
		area.nodeLinks.resize(numLinkSlots);
		area.linkLengths.resize(numLinkSlots);
		area.intersections.resize(numLinkSlots);
		area.naviLinks.resize(area.numAddresses);
		if(!readExact(fileBytes, fileData.size(), &offset,
		              &area.nodeLinks[0], sizeof(NodeAddress)*numLinkSlots) ||
		   (area.numAddresses && !readExact(fileBytes, fileData.size(), &offset,
		              area.naviLinks.data(), sizeof(CarPathLinkAddress)*area.naviLinks.size())) ||
		   !readExact(fileBytes, fileData.size(), &offset,
		              area.linkLengths.data(), area.compact ? area.numAddresses : numLinkSlots) ||
		   (!area.compact && !readExact(fileBytes, fileData.size(), &offset,
		              area.intersections.data(), sizeof(uint8)*numLinkSlots))){
			if(outReason && outReasonSize > 0)
				snprintf(outReason, outReasonSize, "short_links");
			return false;
		}
	}

	area.loaded = true;
	if(outArea)
		*outArea = std::move(area);
	return true;
}

static void
buildAreaFileData(const AreaData &area, std::vector<uint8> &out)
{
	out.clear();
	out.reserve(20+28*area.nodes.size()+14*area.naviNodes.size()+8*area.numAddresses+1152);
	appendBytes(out, area.numNodes);
	appendBytes(out, area.numVehicleNodes);
	appendBytes(out, area.numPedNodes);
	appendBytes(out, area.numCarPathLinks);
	appendBytes(out, area.numAddresses);
	for(uint32 i = 0; i < area.nodes.size(); i++)
		appendBytes(out, area.nodes[i].raw);
	appendBytes(out, area.naviNodes);
	appendBytes(out, area.nodeLinks);
	appendBytes(out, area.naviLinks);
	// Promote a compact area when an edit needs crossing / traffic flags.
	bool compact = area.compact;
	for(auto flag : area.intersections) if(flag) compact = false;
	if(compact){
		out.insert(out.end(),area.linkLengths.begin(),area.linkLengths.begin()+area.numAddresses);
		if(area.sectorPadded) out.resize((out.size()+2047)/2048*2048,0);
	}else{
		appendBytes(out, area.linkLengths);
		appendBytes(out, area.intersections);
	}
}

static int
findAreaIdForPosition(float x, float y)
{
	int gridX = clamp((int)((x + 3000.0f) / AREA_SIZE), 0, 7);
	int gridY = clamp((int)((y + 3000.0f) / AREA_SIZE), 0, 7);
	return gridY * 8 + gridX;
}

}
