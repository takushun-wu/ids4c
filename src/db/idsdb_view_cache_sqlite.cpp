#include "ids4c/idsconst.h"
#include "idsdb_internal.h"
#include "idsdb_prepared_cache.h"

#include <sqlite3.h>

#include <chrono>
#include <limits>
#include <charconv>

namespace {
class Connection {
public:
    sqlite3* db = nullptr;
    Connection(const std::string& path, int flags) {
        if(sqlite3_open_v2(path.c_str(),&db,flags,nullptr) != SQLITE_OK) {
            if(db) sqlite3_close(db);
            db = nullptr;
        }
        if(db) sqlite3_busy_timeout(db,5000);
    }
    ~Connection() { if(db) sqlite3_close(db); }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
};
class Statement {
public:
    sqlite3_stmt* sql = nullptr;
    Statement(sqlite3* db, const char* text) { sqlite3_prepare_v2(db,text,-1,&sql,nullptr); }
    ~Statement() { if(sql) sqlite3_finalize(sql); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    bool text(int index,const std::string& value) {
        return sql && sqlite3_bind_text(sql,index,value.data(),static_cast<int>(value.size()),SQLITE_TRANSIENT) == SQLITE_OK;
    }
    bool integer(int index,sqlite3_int64 value) {
        return sql && sqlite3_bind_int64(sql,index,value) == SQLITE_OK;
    }
    bool blob(int index,const std::string& value) {
        return sql && sqlite3_bind_blob(sql,index,value.data(),static_cast<int>(value.size()),SQLITE_TRANSIENT)==SQLITE_OK;
    }
    bool insert() {
        if(!sql || sqlite3_step(sql) != SQLITE_DONE) return false;
        return sqlite3_reset(sql) == SQLITE_OK && sqlite3_clear_bindings(sql) == SQLITE_OK;
    }
};
std::string Text(sqlite3_stmt* sql,int index) {
    const auto* value = sqlite3_column_text(sql,index);
    return value ? std::string(reinterpret_cast<const char*>(value),sqlite3_column_bytes(sql,index)) : std::string();
}
// SQLite 内使用转义前缀压缩常见路径片段；内存和公开接口仍使用完整路径。
std::string EncodeViewPath(const std::string& path) {
    if(path.compare(0, 4, "root") != 0) return path;
    std::string result;
    for(size_t i = 4; i < path.size();) {
        const bool child = path.compare(i, 7, "/child[") == 0;
        const bool ids = path.compare(i, 5, ".ids[") == 0;
        if(!child && !ids) return path;
        const size_t begin = i + (child ? 7 : 5);
        const size_t end = path.find(']', begin);
        if(end == std::string::npos || end == begin) return path;
        for(size_t j = begin; j < end; ++j)
            if((path[j] < '0' || path[j] > '9') && path[j] != ':') return path;
        result += child ? "/c" : ".i";
        result.append(path, begin, end - begin);
        i = end + 1;
    }
    return result.empty() ? "/" : result;
}
bool DecodeViewPath(const std::string& stored, std::string& path) {
    if(stored == "/") { path = "root"; return true; }
    if(stored.compare(0, 2, "/c") == 0 || stored.compare(0, 2, ".i") == 0) {
        std::string decoded = "root";
        for(size_t i = 0; i < stored.size();) {
            const bool child = stored.compare(i, 2, "/c") == 0;
            const bool ids = stored.compare(i, 2, ".i") == 0;
            if(!child && !ids) return false;
            const size_t begin = i + 2;
            i = begin;
            while(i < stored.size() && ((stored[i] >= '0' && stored[i] <= '9') || stored[i] == ':')) ++i;
            if(i == begin) return false;
            decoded += child ? "/child[" : ".ids[";
            decoded.append(stored, begin, i - begin);
            decoded += ']';
        }
        path = std::move(decoded);
        return true;
    }
    if(stored.compare(0, 2, "~1") != 0) { path = stored; return true; }
    path.clear();
    for(size_t i = 2; i < stored.size(); ++i) {
        if(stored[i] != '~') { path += stored[i]; continue; }
        if(++i == stored.size()) return false;
        if(stored[i] == 'c') path += "/child[";
        else if(stored[i] == 'i') path += ".ids[";
        else if(stored[i] == '~') path += '~';
        else return false;
    }
    return true;
}
std::vector<IDS*> Nodes(IDS* tree) {
    std::vector<IDS*> nodes;
    std::function<void(IDS*)> visit = [&](IDS* node) {
        nodes.push_back(node);
        if(node->GetType() == IDS_PATTERN)
            for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) visit(child.get());
    };
    visit(tree);
    return nodes;
}
uint64_t Elapsed(std::chrono::steady_clock::time_point started) {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now()-started).count());
}

// 持久化只保留源表达式和紧凑的节点属性；运行时仍重建原有精确键。
void PutNumber(std::string& out,uint64_t value) {
    do { unsigned char byte=value&127; value>>=7; out.push_back(static_cast<char>(byte|(value?128:0))); } while(value);
}
bool GetNumber(const std::string& in,size_t& pos,uint64_t& value) {
    value=0;
    for(unsigned shift=0;shift<64;shift+=7) {
        if(pos==in.size()) return false;
        const auto byte=static_cast<unsigned char>(in[pos++]);
        if(shift==63 && byte>1) return false;
        value|=uint64_t(byte&127)<<shift;
        if(!(byte&128)) return true;
    }
    return false;
}
bool Decimal(const std::string& in,size_t& pos,char delimiter,uint64_t& value) {
    const size_t end=in.find(delimiter,pos);
    if(end==std::string::npos || end==pos) return false;
    const auto parsed=std::from_chars(in.data()+pos,in.data()+end,value);
    if(parsed.ec!=std::errc() || parsed.ptr!=in.data()+end) return false;
    pos=end+1; return true;
}
bool SplitSource(const std::string& key,std::string& expression,std::string& metadata,int& modes) {
    size_t pos=0; uint64_t axis=0,length=0;
    if(!Decimal(key,pos,':',axis) || key.compare(pos,2,"c:")!=0) return false;
    pos+=2; modes=0;
    for(int i=0;i<3;++i) {
        if(pos==key.size() || (key[pos]!='0' && key[pos]!='1')) return false;
        modes=(modes<<1)|(key[pos++]-'0');
    }
    if(pos==key.size() || key[pos++]!=':' || !Decimal(key,pos,':',length) || length>key.size()-pos) return false;
    expression=key.substr(pos,static_cast<size_t>(length)); pos+=static_cast<size_t>(length);
    while(pos<key.size()) {
        if(key[pos++]!=':' || !Decimal(key,pos,':',length) || length>key.size()-pos) return false;
        const auto separator=key.substr(pos,static_cast<size_t>(length)); pos+=static_cast<size_t>(length);
        if(pos==key.size() || (key[pos]!='0' && key[pos]!='1')) return false;
        unsigned char flags=(key[pos++]=='1')?2:0;
        uint64_t split=std::numeric_limits<size_t>::max();
        if(pos<key.size() && key[pos]==':') {
            // pattern 的拆分点以分号结束；叶节点的下一属性仍以冒号分隔。
            const auto colon=key.find(':',pos+1), semicolon=key.find(';',pos+1);
            if(semicolon!=std::string::npos && (colon==std::string::npos || semicolon<colon)) {
                ++pos; if(!Decimal(key,pos,';',split)) return false; flags|=1;
                if(split!=std::numeric_limits<size_t>::max()) flags|=8;
            }
        }
        if(!separator.empty()) flags|=4;
        metadata.push_back(static_cast<char>(flags));
        if(flags&4) { PutNumber(metadata,separator.size()); metadata+=separator; }
        if(flags&8) PutNumber(metadata,split);
    }
    return true;
}
bool JoinSource(int axis,int modes,const std::string& expression,const std::string& metadata,std::string& key) {
    if(modes<0 || modes>7) return false;
    key=std::to_string(axis)+":c:";
    for(int bit=2;bit>=0;--bit) key.push_back((modes&(1<<bit))?'1':'0');
    key+=":"+std::to_string(expression.size())+":"+expression;
    size_t pos=0;
    while(pos<metadata.size()) {
        const auto flags=static_cast<unsigned char>(metadata[pos++]);
        if(flags&~15 || ((flags&8) && !(flags&1))) return false;
        uint64_t length=0,split=std::numeric_limits<size_t>::max();
        if((flags&4) && (!GetNumber(metadata,pos,length) || length>metadata.size()-pos)) return false;
        key+=":"+std::to_string(length)+":"+metadata.substr(pos,static_cast<size_t>(length));
        pos+=static_cast<size_t>(length); key+=(flags&2)?'1':'0';
        if((flags&8) && !GetNumber(metadata,pos,split)) return false;
        if(flags&1) key+=":"+std::to_string(split)+";";
    }
    return true;
}
} // namespace

std::string IDSdatabase::StructureViewCacheSignature(const IDSqueryOptions& options) {
    if(_structureViewDataSignature.empty()) {
        std::vector<std::string> records;
        const auto field = [](std::string& out,const std::string& text) {
            out += std::to_string(text.size())+":"+text;
        };
        int source = 0;
        for(const auto* storage: {&_rawIDSDB,&_idsDB,&_strokeNeutralCompositionDB}) {
            for(const auto& entry: *storage) {
                size_t ordinal = 0;
                for(const auto& tree: entry.second) {
                    std::string record = std::to_string(source)+":"+std::to_string(ordinal++)+":";
                    field(record,entry.first.toString());
                    field(record,tree->toString());
                    for(IDS* node: Nodes(tree.get())) {
                        field(record,node->GetUniqueSeparator());
                        record += node->IsAlternativeDefinition() ? '1' : '0';
                    }
                    records.push_back(std::move(record));
                }
            }
            ++source;
        }
        for(size_t level = 0; level < _unifiableIDSGroups.size(); ++level) {
            for(const auto& group: _unifiableIDSGroups[level]) {
                std::string record = "iwds-ids:"+std::to_string(level)+":";
                for(const auto& member: group) field(record,member);
                records.push_back(std::move(record));
            }
            for(const auto& group: _unifiableIdeoGroups[level]) {
                std::string record = "iwds-glyph:"+std::to_string(level)+":";
                for(const auto& member: group) field(record,member.toString());
                records.push_back(std::move(record));
            }
        }
        // .ids[n] 取决于无精确后缀时的定义顺序；相同集合但顺序不同也必须失效。
        for(const auto& entry: _cache_IdeoSuffixLookup) {
            std::string record = "definition-order:";
            field(record,entry.first.toString());
            for(const auto& variant: entry.second) {
                field(record,std::to_string(variant.vs));
                field(record,variant.suffix);
            }
            records.push_back(std::move(record));
        }
        std::sort(records.begin(),records.end());
        uint64_t first = UINT64_C(14695981039346656037), second = UINT64_C(7809847782465536322);
        size_t bytes = 0;
        for(const auto& record: records) {
            const std::string framed = std::to_string(record.size())+":"+record;
            bytes += framed.size();
            for(unsigned char c: framed) {
                first = (first^c)*UINT64_C(1099511628211);
                second = (second^c)*UINT64_C(14029467366897019727);
            }
        }
        _structureViewDataSignature = std::to_string(first)+":"+std::to_string(second)+":"+std::to_string(bytes);
    }
    // 规则、容量、元数据编码变化时提升版本；候选侧定向推导不依赖具体查询。
    std::string signature = std::string("structure-views-v2:")+IDS4C_STRUCTURE_RULE_SIGNATURE+":"+_structureViewDataSignature;
    const auto append = [&](const std::string& value) { signature += ":"+std::to_string(value.size())+":"+value; };
    const auto& fuzzy = config.fuzzyMatch;
    append(std::to_string(_format));
    append(std::to_string(fuzzy.unificationLevel));
    append(fuzzy.defaultRegion);
    append(std::to_string(fuzzy.localeSuffixFallbackOrder.size()));
    for(const auto& item: fuzzy.localeSuffixFallbackOrder) append(item);
    signature += fuzzy.strokeNeutralComposition ? '1' : '0';
    signature += fuzzy.excludeNonEquivalentSameIDS ? '1' : '0';
    signature += config.misc.enableCache ? '1' : '0';
    signature += config.misc.symFallback ? '1' : '0';
    signature += config.misc.suffixRisAltForm ? '1' : '0';
    signature += options.strictEnclosureMatch ? '1' : '0';
    signature += options.overlapMatchMode == IDS_OVERLAP_MATCH_CONSTRAINED ? '1' : '0';
    signature += options.filter.ignoreOverlayStructure ? '1' : '0';
    return signature;
}

bool IDSdatabase::LoadStructureViewCache(const std::string& signature,IDSQueryProfile* profile) {
    const auto started = std::chrono::steady_clock::now();
    Connection connection("db/"+name+".sqlite",SQLITE_OPEN_READONLY);
    if(!connection.db) return false;
    auto* db = connection.db;
    if(sqlite3_exec(db,"BEGIN",nullptr,nullptr,nullptr) != SQLITE_OK) return false;
    Statement metadata(db,"SELECT signature,entry_count,view_count FROM component_view_metadata WHERE id=1");
    if(!metadata.sql || sqlite3_step(metadata.sql) != SQLITE_ROW || Text(metadata.sql,0) != signature) return false;
    const auto expectedEntries = sqlite3_column_int64(metadata.sql,1);
    const auto expectedViews = sqlite3_column_int64(metadata.sql,2);
    if(expectedEntries < 0 || expectedEntries > 2000000 || expectedViews < 0 || expectedViews > 4000000) return false;
    auto loaded = std::make_shared<PreparedStructureCache>();
    std::unordered_map<sqlite3_int64,std::shared_ptr<PreparedStructureCache::Entry>> entries;
    Statement readEntries(db,"SELECT e.id,e.axis,s.ids_text,e.complete,e.modes,s.node_metadata FROM component_view_entries e JOIN component_view_sources s ON s.id=e.source_id ORDER BY e.id");
    if(!readEntries.sql) return false;
    int result;
    while((result = sqlite3_step(readEntries.sql)) == SQLITE_ROW) {
        const auto id = sqlite3_column_int64(readEntries.sql,0);
        const int axis = sqlite3_column_int(readEntries.sql,1);
        const int complete = sqlite3_column_int(readEntries.sql,3);
        if((axis != IDC_HORIZONAL_ARRANGE && axis != IDC_VERTICAL_ARRANGE) || (complete != 0 && complete != 1)) return false;
        auto entry = std::make_shared<PreparedStructureCache::Entry>();
        entry->complete = complete != 0;
        auto& target = axis == IDC_HORIZONAL_ARRANGE ? loaded->horizontal : loaded->vertical;
        const auto* data=sqlite3_column_blob(readEntries.sql,5);
        const int bytes=sqlite3_column_bytes(readEntries.sql,5);
        std::string key;
        if(!data || bytes<=0 || !JoinSource(axis,sqlite3_column_int(readEntries.sql,4),Text(readEntries.sql,2),
            std::string(static_cast<const char*>(data),static_cast<size_t>(bytes)),key)) return false;
        if(!target.expressions.emplace(key,entry).second || !entries.emplace(id,entry).second) return false;
        if(static_cast<sqlite3_int64>(entries.size()) > expectedEntries) return false;
    }
    if(result != SQLITE_DONE || static_cast<sqlite3_int64>(entries.size()) != expectedEntries) return false;
    struct Location { std::shared_ptr<PreparedStructureCache::Entry> entry; size_t ordinal; };
    std::unordered_map<sqlite3_int64,Location> locations;
    Statement readViews(db,"SELECT id,entry_id,ordinal,ids_text FROM component_views ORDER BY entry_id,ordinal");
    if(!readViews.sql) return false;
    size_t totalNodes = 0;
    while((result = sqlite3_step(readViews.sql)) == SQLITE_ROW) {
        const auto parent = entries.find(sqlite3_column_int64(readViews.sql,1));
        const auto ordinal = sqlite3_column_int64(readViews.sql,2);
        if(parent == entries.end() || ordinal != static_cast<sqlite3_int64>(parent->second->views.size()) || ordinal >= 64) return false;
        ComponentView view;
        view.tree = ParseIDSOwned(Text(readViews.sql,3));
        if(!view.tree || view.tree->GetType() != IDS_PATTERN) return false;
        totalNodes += Nodes(view.tree.get()).size();
        if(totalNodes > 4194304) return false;
        parent->second->views.push_back(std::move(view));
        if(!locations.emplace(sqlite3_column_int64(readViews.sql,0),Location{parent->second,static_cast<size_t>(ordinal)}).second)
            return false;
        if(static_cast<sqlite3_int64>(locations.size()) > expectedViews) return false;
    }
    if(result != SQLITE_DONE || static_cast<sqlite3_int64>(locations.size()) != expectedViews) return false;
    Statement readNodes(db,"SELECT view_id,node_index,unique_separator,is_alternative FROM component_view_nodes ORDER BY view_id,node_index");
    if(!readNodes.sql) return false;
    sqlite3_int64 previousView = -1;
    std::vector<IDS*> nodes;
    while((result = sqlite3_step(readNodes.sql)) == SQLITE_ROW) {
        const auto id = sqlite3_column_int64(readNodes.sql,0);
        const auto found = locations.find(id);
        if(found == locations.end()) return false;
        if(id != previousView) {
            nodes = Nodes(found->second.entry->views[found->second.ordinal].tree.get());
            previousView = id;
        }
        const auto index = sqlite3_column_int64(readNodes.sql,1);
        const int alternative = sqlite3_column_int(readNodes.sql,3);
        if(index < 0 || static_cast<size_t>(index) >= nodes.size() || (alternative != 0 && alternative != 1)) return false;
        nodes[static_cast<size_t>(index)]->SetUniqueSeparator(Text(readNodes.sql,2));
        nodes[static_cast<size_t>(index)]->SetAlternativeDefinition(alternative != 0);
    }
    if(result != SQLITE_DONE) return false;
    Statement readPaths(db,"SELECT view_id,mapping_index,target_index,from_path,to_path FROM component_view_paths ORDER BY view_id,mapping_index,target_index");
    if(!readPaths.sql) return false;
    while((result = sqlite3_step(readPaths.sql)) == SQLITE_ROW) {
        const auto found = locations.find(sqlite3_column_int64(readPaths.sql,0));
        if(found == locations.end()) return false;
        auto& mapping = found->second.entry->views[found->second.ordinal].mapping;
        const auto index = sqlite3_column_int64(readPaths.sql,1), target = sqlite3_column_int64(readPaths.sql,2);
        if(index < 0 || static_cast<size_t>(index) > mapping.size()) return false;
        std::string from, to;
        if(!DecodeViewPath(Text(readPaths.sql,3),from) || !DecodeViewPath(Text(readPaths.sql,4),to)) return false;
        if(static_cast<size_t>(index) == mapping.size()) mapping.push_back({from,{}});
        auto& item = mapping[static_cast<size_t>(index)];
        if(target != static_cast<sqlite3_int64>(item.to.size()) || item.from != from) return false;
        item.to.push_back(std::move(to));
    }
    if(result != SQLITE_DONE) return false;
    loaded->horizontal.ready = loaded->vertical.ready = true;
    loaded->loadAttempted = true;
    loaded->persistedSignature = signature;
    _preparedStructureCache = std::move(loaded);
    if(profile) { profile->preparedViewsLoadUs += Elapsed(started); profile->preparedViewsLoaded += entries.size(); }
    return true;
}

bool IDSdatabase::SaveStructureViewCache(const std::string& signature,IDSQueryProfile* profile) {
    if(!CheckDatabaseWriteAllowed() || !_preparedStructureCache ||
        !_preparedStructureCache->horizontal.ready || !_preparedStructureCache->vertical.ready) return false;
    const auto started = std::chrono::steady_clock::now();
    Connection connection("db/"+name+".sqlite",SQLITE_OPEN_READWRITE);
    if(!connection.db) { _lastError = "Cannot open database to persist structure views."; return false; }
    auto* db = connection.db;
    // 派生缓存独立提交；失败回滚后保留上一次可用缓存，不触及原始 IDS 表。
    const char* schema =
        "BEGIN IMMEDIATE;"
        "DROP TABLE IF EXISTS component_view_paths;DROP TABLE IF EXISTS component_view_nodes;"
        "DROP TABLE IF EXISTS component_views;DROP TABLE IF EXISTS component_view_entries;"
        "DROP TABLE IF EXISTS component_view_sources;"
        "DROP TABLE IF EXISTS component_view_metadata;"
        "CREATE TABLE component_view_metadata(id INTEGER PRIMARY KEY CHECK(id=1),signature TEXT NOT NULL,entry_count INTEGER NOT NULL,view_count INTEGER NOT NULL);"
        "CREATE TABLE component_view_sources(id INTEGER PRIMARY KEY,ids_text TEXT NOT NULL,node_metadata BLOB NOT NULL);"
        "CREATE TABLE component_view_entries(id INTEGER PRIMARY KEY,axis INTEGER NOT NULL,source_id INTEGER NOT NULL REFERENCES component_view_sources(id),modes INTEGER NOT NULL CHECK(modes BETWEEN 0 AND 7),complete INTEGER NOT NULL CHECK(complete IN (0,1)));"
        "CREATE TABLE component_views(id INTEGER PRIMARY KEY,entry_id INTEGER NOT NULL,ordinal INTEGER NOT NULL,ids_text TEXT NOT NULL);"
        "CREATE TABLE component_view_nodes(view_id INTEGER NOT NULL,node_index INTEGER NOT NULL,unique_separator TEXT NOT NULL,is_alternative INTEGER NOT NULL,PRIMARY KEY(view_id,node_index)) WITHOUT ROWID;"
        "CREATE TABLE component_view_paths(view_id INTEGER NOT NULL,mapping_index INTEGER NOT NULL,target_index INTEGER NOT NULL,from_path TEXT NOT NULL,to_path TEXT NOT NULL,PRIMARY KEY(view_id,mapping_index,target_index)) WITHOUT ROWID;";
    bool ok = sqlite3_exec(db,schema,nullptr,nullptr,nullptr) == SQLITE_OK;
    std::string failure = ok ? "" : sqlite3_errmsg(db);
    Statement sourceSQL(db,"INSERT INTO component_view_sources VALUES(?,?,?)");
    Statement entrySQL(db,"INSERT INTO component_view_entries VALUES(?,?,?,?,?)");
    Statement viewSQL(db,"INSERT INTO component_views VALUES(?,?,?,?)");
    Statement nodeSQL(db,"INSERT INTO component_view_nodes VALUES(?,?,?,?)");
    Statement pathSQL(db,"INSERT INTO component_view_paths VALUES(?,?,?,?,?)");
    sqlite3_int64 entryId = 0,viewId = 0;
    std::unordered_map<std::string,sqlite3_int64> sources;
    for(const auto* axis: {&_preparedStructureCache->horizontal,&_preparedStructureCache->vertical}) {
        const auto direction = axis == &_preparedStructureCache->horizontal ? IDC_HORIZONAL_ARRANGE : IDC_VERTICAL_ARRANGE;
        for(const auto& pair: axis->expressions) {
            if(!ok) break;
            const auto& entry = *pair.second;
            std::string expression,metadata;
            int modes=0;
            if(!SplitSource(pair.first,expression,metadata,modes)) { ok=false; failure="Invalid exact source key"; break; }
            const std::string identity=std::to_string(expression.size())+":"+expression+metadata;
            auto found=sources.find(identity);
            if(found==sources.end()) {
                const auto id=static_cast<sqlite3_int64>(sources.size()+1);
                ok=sourceSQL.integer(1,id) && sourceSQL.text(2,expression) && sourceSQL.blob(3,metadata) && sourceSQL.insert();
                found=sources.emplace(identity,id).first;
            }
            ok = ok && entrySQL.integer(1,++entryId) && entrySQL.integer(2,direction) && entrySQL.integer(3,found->second) &&
                entrySQL.integer(4,modes) && entrySQL.integer(5,entry.complete) && entrySQL.insert();
            size_t ordinal = 0;
            for(const auto& view: entry.views) {
                if(!ok) break;
                ok = viewSQL.integer(1,++viewId) && viewSQL.integer(2,entryId) && viewSQL.integer(3,ordinal++) &&
                    viewSQL.text(4,view.tree->toString()) && viewSQL.insert();
                const auto nodes = Nodes(view.tree.get());
                for(size_t index = 0; index < nodes.size() && ok; ++index) {
                    const auto* node = nodes[index];
                    if(node->GetUniqueSeparator().empty() && !node->IsAlternativeDefinition()) continue;
                    ok = nodeSQL.integer(1,viewId) && nodeSQL.integer(2,index) &&
                        nodeSQL.text(3,node->GetUniqueSeparator()) && nodeSQL.integer(4,node->IsAlternativeDefinition()) && nodeSQL.insert();
                }
                for(size_t index = 0; index < view.mapping.size() && ok; ++index) {
                    const auto& mapping = view.mapping[index];
                    for(size_t target = 0; target < mapping.to.size() && ok; ++target)
                        ok = pathSQL.integer(1,viewId) && pathSQL.integer(2,index) && pathSQL.integer(3,target) &&
                            pathSQL.text(4,EncodeViewPath(mapping.from)) && pathSQL.text(5,EncodeViewPath(mapping.to[target])) && pathSQL.insert();
                }
            }
        }
    }
    if(!ok && failure.empty()) failure = sqlite3_errmsg(db);
    Statement metadata(db,"INSERT INTO component_view_metadata VALUES(1,?,?,?)");
    ok = ok && metadata.text(1,signature) && metadata.integer(2,entryId) && metadata.integer(3,viewId) && metadata.insert();
    if(!ok && failure.empty()) failure = sqlite3_errmsg(db);
    if(ok) ok = sqlite3_exec(db,"COMMIT",nullptr,nullptr,nullptr) == SQLITE_OK;
    if(!ok) {
        if(failure.empty()) failure = sqlite3_errmsg(db);
        _lastError = "Cannot persist structure views: "+failure;
        sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);
    } else _preparedStructureCache->persistedSignature = signature;
    if(profile) profile->preparedViewsSaveUs += Elapsed(started);
    return ok;
}

bool IDSdatabase::PreparePersistentComponentViewCache(const IDSqueryOptions& options,std::function<void(int)> progress) {
    if(!options.prepareStructureViews || !options.cacheComponentViews) return true;
    if(!CheckDatabaseWriteAllowed()) return false;
    const auto signature = StructureViewCacheSignature(options);
    {
        ComponentViewScope scope(*this,options);
        if(_preparedStructureCache && _preparedStructureCache->persistedSignature == signature) return true;
        if(LoadStructureViewCache(signature,options.profile)) return true;
        PrepareComponentViewCache(options,std::move(progress));
    }
    return SaveStructureViewCache(signature,options.profile);
}
