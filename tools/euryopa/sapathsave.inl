struct AreaWrite {
	int area;
	std::string path, logical;
	bool archive = false, existed = false;
	std::vector<uint8> before, after;

	bool read(std::vector<uint8> &bytes) const {
		if(archive) return ReadCdImageEntryByLogicalPath(path.c_str(),bytes,nil,0);
		FILE *f = fopen(path.c_str(),"rb");
		if(!f) return false;
		bool ok = fseek(f,0,SEEK_END) == 0;
		long n = ftell(f);
		if(n < 0 || n > 16*1024*1024) ok = false;
		if(ok){
			rewind(f);
			bytes.resize(n);
			ok = n == 0 || fread(bytes.data(),1,n,f) == (size_t)n;
		}
		fclose(f);
		return ok;
	}

	bool write(std::vector<uint8> &bytes) const {
		if(archive) return WriteCdImageEntryByLogicalPath(path.c_str(),bytes.data(),(int)bytes.size());
		return writeBufferToPath(path.c_str(),bytes);
	}
};

static bool saveError(int area, const char *message)
{
	editor.message = "Area "+std::to_string(area)+": "+message;
	log("SAPaths: %s\n",editor.message.c_str());
	return false;
}

bool
SaveDirtyAreas(int *savedAreas)
{
	if(savedAreas) *savedAreas = 0;
	EnsureLoaded();
	if(!gLoadSucceeded) return false;
	recordChange(false);
	// Once overrides exist, a subsequent direct write can be hidden in game.
	// The opposite switch is safe if we export the entire linked set.
	bool switching = editor.savedDestination >= 0 && editor.savedDestination != (int)gSaveDestination;
	if(switching && gSaveDestination != SAVE_DESTINATION_MODLOADER){
		editor.message = "Use Mod Loader for this session. Existing overrides would hide direct edits.";
		return false;
	}
	PathGraph check;
	if(!check.read(gAreas)) return report(check);
	auto fixes = shiftedPedLinks(check);
	if(!fixes.empty()){
		editor.auditOpen = editor.auditPending = editor.focusAudit = true;
		return saveError(fixes.front().from.areaId,"Shifted pedestrian links. Use Validate > Repair pedestrian links before saving.");
	}

	// An insertion can change addresses in several files. Resolve all spans
	// and retain the previous bytes before writing any part of the edit.
	std::vector<AreaWrite> plan;
	for(int i = 0; i < 64; ++i){
		auto &a = gAreas[i];
		if(!a.dirty && !(switching && editor.published[i])) continue;
		AreaWrite w;
		w.area = i;
		buildAreaFileData(a,w.after);
		char logical[256], target[1024];
		if(!buildAreaLogicalPathForActiveSource(i,logical,sizeof(logical)))
			return saveError(i,"Cannot resolve path.");
		if(gSaveDestination == SAVE_DESTINATION_MODLOADER){
			if(!BuildModloaderLogicalExportPath(logical,target,sizeof(target)))
				return saveError(i,"Cannot resolve Mod Loader destination.");
			if(auto blocker = ModloaderNodeExportConflict(logical,target)){
				std::string msg = std::string("Cannot export ")+logical+". Conflict: "+blocker+
				                  ". Check duplicate files and give Ariane higher priority in modloader.ini before restarting.";
				return saveError(i,msg.c_str());
			}
			w.logical = logical;
			w.path = target;
		}else if(gActiveLoadSource == ACTIVE_LOAD_SOURCE_LOOSE){
			w.path = a.sourcePath;
		}else{
			int size = 0;
			bool compressed = false, loose = false;
			if(!GetCdImageEntryInfoByLogicalPath(logical,&size,&compressed,&loose,target,sizeof(target)))
				return saveError(i,"Cannot resolve archive entry.");
			if(!loose){
				if(compressed || size <= 0 || w.after.size() > (size_t)size){
					editor.offerExport = true;
					return saveError(i,"IMG entry cannot hold this edit. Export the linked areas to Mod Loader.");
				}
				w.after.resize(size,0);
				w.archive = true;
			}
			w.path = loose ? target : logical;
		}
		errno = 0;
		w.existed = w.read(w.before);
		if(!w.existed && (w.archive || errno != ENOENT || gSaveDestination != SAVE_DESTINATION_MODLOADER))
			return saveError(i,"Cannot back up destination.");
		if(w.archive && w.before.size() != w.after.size())
			return saveError(i,"Inconsistent IMG span. Use Mod Loader.");
		plan.push_back(std::move(w));
	}
	for(int k = 0; k < (int)plan.size(); ++k){
		auto &w = plan[k];
		std::vector<uint8> verify;
		if(w.write(w.after) && w.read(verify) && verify == w.after) continue;
		bool restored = true;
		for(int j = k; j >= 0; --j){
			auto &old = plan[j];
			if(!old.existed){
				if(remove(old.path.c_str()) != 0 && errno != ENOENT) restored = false;
			}else if(!old.read(verify) || verify != old.before){
				if(!old.write(old.before) || !old.read(verify) || verify != old.before) restored = false;
			}
		}
		return saveError(w.area,restored ? "Save failed. Previous files restored." :
		                 "Save and rollback failed. Restore backups before running GTA.");
	}
	for(auto &w : plan){
		if(!w.logical.empty()){
			ModloaderRegisterNodeExport(w.logical.c_str(),w.path.c_str());
			if(gActiveLoadSource != ACTIVE_LOAD_SOURCE_LOOSE)
				RefreshNodeEntrySource(w.logical.c_str(),w.path.c_str());
			snprintf(gAreas[w.area].sourcePath,sizeof(gAreas[w.area].sourcePath),"%s",w.path.c_str());
		}
		gAreas[w.area].dirty = false;
		editor.published[w.area] = true;
		editor.saved.bytes[w.area] = editor.current.bytes[w.area];
	}
	editor.offerExport = false;
	editor.auditPending = editor.auditOpen;
	if(!plan.empty()) editor.savedDestination = (int)gSaveDestination;
	if(savedAreas) *savedAreas = (int)plan.size();
	return true;
}
