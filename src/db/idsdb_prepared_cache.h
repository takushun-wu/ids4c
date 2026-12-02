#ifndef IDS4C_PREPARED_CACHE_H
#define IDS4C_PREPARED_CACHE_H

#include "ids4c/idsdb.h"

// 仅供数据库实现共享；不属于公开 C++ / Python API。
struct IDSdatabase::PreparedStructureCache {
    struct Entry {
        std::vector<ComponentView> views;
        bool complete = false;
    };
    struct Axis {
        std::unordered_map<const IDS*,std::shared_ptr<Entry>> entries;
        std::unordered_map<std::string,std::shared_ptr<Entry>> expressions;
        bool ready = false;
    };
    Axis horizontal, vertical;
    bool loadAttempted = false;
    std::unordered_map<std::string,std::shared_ptr<PreparedStructureProgram>> queries;
    std::string persistedSignature;
    struct SearchIndex {
        std::string mode;
        std::unordered_map<std::string,IdeographSet> owners, postings;
        // 仅作宽松候选：精确来源信息仍在原定义/视图中，由正式匹配验证。
        std::unordered_map<std::string,IdeographSet> intervalPostings;
        size_t intervalPairs = 0, intervalKeyBytes = 0;
        IdeographSet fallback;
        size_t intervals = 0, unresolvedIntervals = 0;
    };
    std::shared_ptr<SearchIndex> searchIndex;
};

#endif
