#include "ids4c/idsdb.h"
#include "ids4c/idsconst.h"

#include <algorithm>

struct IDSdatabase::ComponentViewCache {
    struct Entry {
        std::vector<ComponentView> views;
        std::unordered_set<std::string> dependencies;
        size_t cost = 0;
        size_t depth = 0;
    };
    struct Recording {
        std::unordered_set<std::string> dependencies;
        size_t baseDepth = 0;
        size_t depth = 0;
    };
    std::unordered_map<std::string, Entry> entries;
    std::vector<Recording*> recordings;
    size_t invalidation = 0;
    size_t nodes = 0;
    size_t textBytes = 0;
    std::string signature;
    IDSQueryProfile* profile = nullptr;
    bool replaying = false;
};

IDSdatabase::ComponentViewScope::ComponentViewScope(IDSdatabase& value, const IDSqueryOptions& options):
    database(value), previous(value._componentViewCache) {
    if(!options.cacheComponentViews) database._componentViewCache.reset();
    else if(!database._componentViewCache) {
        std::string signature = "component-views-v2:";
        const auto append = [&](const std::string& text) {
            signature += std::to_string(text.size())+":"+text;
        };
        const auto& fuzzy = database.config.fuzzyMatch;
        const auto& misc = database.config.misc;
        append(std::to_string(database._format));
        append(std::to_string(fuzzy.unificationLevel));
        append(fuzzy.defaultRegion);
        for(const auto& suffix: fuzzy.localeSuffixFallbackOrder) append(suffix);
        signature += fuzzy.strokeNeutralComposition ? '1' : '0';
        signature += fuzzy.excludeNonEquivalentSameIDS ? '1' : '0';
        signature += misc.enableCache ? '1' : '0';
        signature += misc.symFallback ? '1' : '0';
        signature += misc.suffixRisAltForm ? '1' : '0';
        signature += options.strictEnclosureMatch ? '1' : '0';
        signature += options.overlapMatchMode == IDS_OVERLAP_MATCH_CONSTRAINED ? '1' : '0';
        signature += options.filter.ignoreOverlayStructure ? '1' : '0';
        if(!database._retainedComponentViews || database._retainedComponentViews->signature != signature) {
            database._preparedStructureCache.reset();
            database._retainedComponentViews = std::make_shared<ComponentViewCache>();
            database._retainedComponentViews->signature = std::move(signature);
        }
        database._componentViewCache = database._retainedComponentViews;
        database._componentViewCache->profile = options.profile;
    }
    ++database._queryReadDepth;
}

IDSdatabase::ComponentViewScope::~ComponentViewScope() {
    --database._queryReadDepth;
    if(database._componentViewCache && database._componentViewCache != previous)
        database._componentViewCache->profile = nullptr;
    database._componentViewCache = std::move(previous);
}

void IDSdatabase::ClearComponentViewCache() {
    _fixedGlyphMatches.clear();
    _structureViewDataSignature.clear();
    _componentViewCache.reset();
    _retainedComponentViews.reset();
    _preparedStructureCache.reset();
}

bool IDSdatabase::CanMemoizeFixedGlyphMatch() const {
    return !_compilingQueryPlan && !_buildingPreparedViews && _variableBindings.empty() && _iterStack.empty() &&
        _structureLayoutStack.empty() && _overlayLayoutStack.empty() &&
        (!_componentViewCache || (!_componentViewCache->replaying && _componentViewCache->recordings.empty()));
}

size_t IDSdatabase::ComponentViewEpoch() const {
    return _componentViewCache ? _componentViewCache->invalidation : 0;
}

void IDSdatabase::DiscardPreparationScratchViews() {
    if(!_componentViewCache || _componentViewCache->replaying || !_componentViewCache->recordings.empty()) return;
    // 批量预建时遇到的随机子树不能占满查询阶段的按需缓存。
    // 持久化候选视图拥有独立克隆，此处只释放生成器的临时工作集。
    _componentViewCache->entries.clear();
    _componentViewCache->nodes = 0;
    _componentViewCache->textBytes = 0;
}

std::string IDSdatabase::ComponentViewKey(IDS* node, IDCtype axis, bool inverse) const {
    const std::string expression = node->toString();
    std::string key = std::to_string(axis)+(inverse ? ":c:" : ":q:")+
        (_constrainOverlapForMatch ? "1" : "0")+(_strictEnclosureMatchForMatch ? "1" : "0")+
        (_ignoreOverlayStructureForMatch ? "1:" : "0:")+std::to_string(expression.size())+":"+expression;
    // toString 不包含唯一化元数据；逐节点编码，不能将不同来源的表达式共用一条记录。
    std::function<void(IDS*)> metadata = [&](IDS* value) {
        const auto& separator = value->GetUniqueSeparator();
        key += ":"+std::to_string(separator.size())+":"+separator;
        key += value->IsAlternativeDefinition() ? '1' : '0';
        if(value->GetType() == IDS_PATTERN) {
            auto* pattern = static_cast<Pattern*>(value);
            key += ":"+std::to_string(pattern->GetPreferSplitPoint())+";";
            for(const auto& child: pattern->GetpIDSRef()) metadata(child.get());
        }
    };
    metadata(node);
    return key;
}

bool IDSdatabase::HasCachedAtomicComponent(IDS* node, IDCtype axis, bool inverse) const {
    if(!_componentViewCache || !_structureLayoutStack.empty() || !_overlayLayoutStack.empty() ||
        node->GetType() != IDS_IDEOGRAPH) return false;
    const auto found = _componentViewCache->entries.find("0:"+ComponentViewKey(node, axis, inverse));
    if(found == _componentViewCache->entries.end() || !found->second.views.empty()) return false;
    if(_componentViewCache->profile) ++_componentViewCache->profile->componentViewHits;
    return true;
}

void IDSdatabase::PrepareComponentViews(IDS* query) {
    if(!_componentViewCache) return;
    if(query->GetType() == IDS_SEARCH) {
        const auto* search = static_cast<SearchExpression*>(query);
        for(const auto& term: search->GetTerms()) PrepareComponentViews(term.get());
        for(const auto& term: search->GetExceptTerms()) PrepareComponentViews(term.get());
    }
    if(query->GetType() != IDS_PATTERN) return;
    auto* pattern = static_cast<Pattern*>(query);
    const auto idc = pattern->GetIDC();
    const IDCtype axis = idc == IDC_LEFT_RIGHT || idc == IDC_LEFT_MIDDLE_RIGHT || idc == IDC_HORIZONAL_ARRANGE
        ? IDC_HORIZONAL_ARRANGE : idc == IDC_ABOVE_BELOW || idc == IDC_ABOVE_MIDDLE_BELOW || idc == IDC_VERTICAL_ARRANGE
        ? IDC_VERTICAL_ARRANGE : IDC_UNKNOWN;
    for(const auto& child: pattern->GetpIDSRef()) {
        if(axis != IDC_UNKNOWN && child->GetType() == IDS_IDEOGRAPH)
            CollectComponentViews(child.get(), axis, false, "root");
        PrepareComponentViews(child.get());
    }
}

void IDSdatabase::NoteComponentViewNode(const std::string& key) {
    if(!_componentViewCache) return;
    for(auto* recording: _componentViewCache->recordings) {
        recording->dependencies.insert(key);
        recording->depth = std::max(recording->depth, _structureLayoutStack.size()+1-recording->baseDepth);
    }
}

void IDSdatabase::InvalidateComponentViewRecording() {
    if(_buildingPreparedViews) _preparedViewIncomplete = true;
    if(_componentViewCache) ++_componentViewCache->invalidation;
}

IDS* IDSdatabase::ResolveComponentViewPath(IDS* node, const std::string& path) const {
    if(path.compare(0,4,"root") != 0) return nullptr;
    size_t position = 4;
    while(position < path.size()) {
        const bool child = path.compare(position,7,"/child[") == 0;
        const bool definition = path.compare(position,5,".ids[") == 0;
        if(!child && !definition) return nullptr;
        const size_t first = position+(child ? 7 : 5), close = path.find(']',first);
        if(close == std::string::npos || close == first) return nullptr;
        const std::string text = path.substr(first,close-first);
        if(text.find_first_not_of("0123456789") != std::string::npos) return nullptr;
        size_t index;
        try { index = std::stoull(text); } catch(const std::exception&) { return nullptr; }
        if(child) {
            if(node->GetType() != IDS_PATTERN) return nullptr;
            const auto& children = static_cast<Pattern*>(node)->GetpIDSRef();
            if(index >= children.size()) return nullptr;
            node = children[index].get();
        } else {
            if(node->GetType() != IDS_IDEOGRAPH) return nullptr;
            const auto definitions = FindIDS(*static_cast<Ideograph*>(node));
            if(index >= definitions.size()) return nullptr;
            node = definitions[index];
        }
        position = close+1;
    }
    return node;
}

bool IDSdatabase::GenerateComponentLayouts(QueryLayoutKind kind, IDS* node, IDCtype axis, bool inverse,
    const std::string& path, const EnclosureViewVisitor& visitor) {
    if(kind == QueryLayoutKind::Structure) return VisitStructureLayouts(node,axis,inverse,path,visitor);
    if(node->GetType() != IDS_PATTERN) return false;
    auto* pattern = static_cast<Pattern*>(node);
    switch(kind) {
    case QueryLayoutKind::Full: return VisitFullEnclosureLayouts(pattern,axis,inverse,path,visitor);
    case QueryLayoutKind::Corner: return VisitCornerEnclosureLayouts(pattern,axis,inverse,path,visitor);
    case QueryLayoutKind::Vertical: return VisitVerticalEnclosureLayouts(pattern,inverse,path,visitor);
    case QueryLayoutKind::ThreeSided: return VisitThreeSidedEnclosureLayouts(pattern,axis,inverse,path,visitor);
    case QueryLayoutKind::Overlay: return VisitOverlayLayouts(pattern,path,visitor);
    default: return false;
    }
}

bool IDSdatabase::VisitComponentLayouts(QueryLayoutKind kind, Pattern* node, IDCtype axis, bool inverse,
    const std::string& sourcePath, const EnclosureViewVisitor& visitor) {
    const IDCtype idc = node->GetIDC();
    if(kind == QueryLayoutKind::Overlay && (idc != IDC_OVERLAY || axis != IDC_VERTICAL_ARRANGE)) return false;
    if(kind == QueryLayoutKind::Full && idc != IDC_SURROUND_FULL) return false;
    if(kind == QueryLayoutKind::Corner && idc != IDC_SURROUND_UPPERLEFT && idc != IDC_SURROUND_UPPERRIGHT &&
        idc != IDC_SURROUND_LOWERLEFT && idc != IDC_SURROUND_LOWERRIGHT) return false;
    if(kind == QueryLayoutKind::Vertical && idc != IDC_SURROUND_ABOVE && idc != IDC_SURROUND_BELOW) return false;
    if(kind == QueryLayoutKind::ThreeSided && idc != IDC_SURROUND_ABOVE && idc != IDC_SURROUND_BELOW &&
        idc != IDC_SURROUND_LEFT && idc != IDC_SURROUND_RIGHT) return false;
    const auto original = [&]() { return GenerateComponentLayouts(kind,node,axis,inverse,sourcePath,visitor); };
    if(!_componentViewCache || _compilingQueryPlan || _componentViewCache->replaying ||
        !_structureLayoutStack.empty() || !_overlayLayoutStack.empty()) return original();
    std::function<bool(IDS*)> fixed = [&](IDS* value) {
        if(value->GetType() == IDS_PATTERN) {
            for(const auto& child: static_cast<Pattern*>(value)->GetpIDSRef())
                if(!fixed(child.get())) return false;
            return true;
        }
        return value->GetType() == IDS_IDEOGRAPH || value->GetType() == IDS_STROKE;
    };
    if(!fixed(node)) return original();
    auto& cache = *_componentViewCache;
    const std::string key = std::to_string(static_cast<int>(kind))+":"+ComponentViewKey(node,axis,inverse);
    const bool existed = cache.entries.count(key) != 0;
    if(!existed && (cache.entries.size() >= 16384 || cache.nodes >= 65536 || cache.textBytes >= 8*1024*1024))
        return original();
    bool complete = false;
    auto views = CollectComponentViews(node,axis,inverse,sourcePath,kind,&complete);
    if(!complete || std::any_of(views.begin(),views.end(),[](const ComponentView& view) { return !view.replayable; }))
        return original();
    // 临时派生节点可能没有稳定的来源路径；无法还原其递归上下文时仍按原生成器匹配。
    std::vector<std::unordered_map<const Pattern*,std::string>> overlays(views.size());
    for(size_t i = 0; i < views.size(); ++i)
        for(const auto& path: views[i].overlayContext) {
            IDS* source = ResolveComponentViewPath(node,path);
            if(!source || source->GetType() != IDS_PATTERN) return original();
            overlays[i].emplace(static_cast<Pattern*>(source),sourcePath+path.substr(4));
        }
    if(existed && cache.profile) ++cache.profile->componentViewRootHits;
    for(size_t i = 0; i < views.size(); ++i) {
        bool matched = false, unchangedBudget = false;
        {
            struct Replay {
                IDSdatabase& database;
                ComponentViewCache& cache;
                size_t budget;
                ~Replay() {
                    database._structureLayoutStack.clear();
                    database._overlayLayoutStack.clear();
                    database._overlayLayoutSources.clear();
                    database._structureLayoutBudget = budget;
                    cache.replaying = false;
                }
            } replay{*this,cache,_structureLayoutBudget};
            cache.replaying = true;
            _structureLayoutStack.insert(views[i].structureContext.begin(),views[i].structureContext.end());
            for(const auto& overlay: overlays[i]) _overlayLayoutStack.insert(overlay.first);
            _overlayLayoutSources = std::move(overlays[i]);
            _structureLayoutBudget = 512-views[i].costBeforeEmit;
            const size_t budget = _structureLayoutBudget;
            matched = visitor(static_cast<Pattern*>(views[i].tree.get()),views[i].mapping);
            unchangedBudget = _structureLayoutBudget == budget;
        }
        if(matched) return true;
        // 不把依赖回调改变展开预算的情况硬套成静态视图遍历。
        if(!unchangedBudget) return original();
    }
    return false;
}

std::vector<IDSdatabase::ComponentView> IDSdatabase::CollectComponentViews(
    IDS* node, IDCtype axis, bool inverse, const std::string& sourcePath, QueryLayoutKind kind, bool* complete) {
    if(complete) *complete = false;
    std::vector<ComponentView> result;
    const bool root = _structureLayoutStack.empty();
    const size_t previousBudget = _structureLayoutBudget;
    if(root) _structureLayoutBudget = 512;
    struct RestoreBudget {
        size_t& budget;
        size_t previous;
        bool restore;
        ~RestoreBudget() { if(restore) budget = previous; }
    } restoreBudget{_structureLayoutBudget, previousBudget, root};
    const size_t initialBudget = _structureLayoutBudget;
    ComponentViewCache::Recording* capturing = nullptr;
    const auto collect = [&](Pattern* view, const std::vector<EnclosurePathMapping>& mapping) {
        if(result.size() >= 64) { InvalidateComponentViewRecording(); return false; }
        ComponentView saved;
        saved.tree = view->Clone();
        saved.mapping = mapping;
        saved.costBeforeEmit = initialBudget-_structureLayoutBudget;
        if(capturing) {
            for(const auto& key: _structureLayoutStack)
                if(capturing->dependencies.count(key)) saved.structureContext.push_back(key);
            for(const auto* overlay: _overlayLayoutStack) {
                const auto found = _overlayLayoutSources.find(overlay);
                if(found == _overlayLayoutSources.end() || found->second.compare(0,sourcePath.size(),sourcePath) != 0) {
                    saved.replayable = false;
                    break;
                }
                const std::string relative = "root"+found->second.substr(sourcePath.size());
                if(ResolveComponentViewPath(node,relative) != overlay) { saved.replayable = false; break; }
                saved.overlayContext.push_back(relative);
            }
        } else saved.replayable = false;
        result.push_back(std::move(saved));
        return false;
    };
    // 只缓存收集阶段，不缓存带匹配副作用、可提前返回的 visitor。
    // 交叠活跃指针与查询预编译上下文不能用通用部件缓存替代。
    std::function<bool(IDS*)> fixed = [&](IDS* value) {
        if(value->GetType() == IDS_PATTERN) {
            for(const auto& child: static_cast<Pattern*>(value)->GetpIDSRef())
                if(!fixed(child.get())) return false;
            return true;
        }
        return value->GetType() == IDS_IDEOGRAPH || value->GetType() == IDS_STROKE;
    };
    if(!_componentViewCache || _compilingQueryPlan || !_overlayLayoutStack.empty() ||
        (node->GetType() != IDS_IDEOGRAPH && node->GetType() != IDS_PATTERN) || !fixed(node)) {
        GenerateComponentLayouts(kind, node, axis, inverse, sourcePath, collect);
        return result;
    }
    auto& cache = *_componentViewCache;
    const std::string key = std::to_string(static_cast<int>(kind))+":"+ComponentViewKey(node, axis, inverse);
    auto found = cache.entries.find(key);
    if(found != cache.entries.end()) {
        const auto& entry = found->second;
        bool safe = entry.cost <= _structureLayoutBudget &&
            _structureLayoutStack.size()+entry.depth <= 24;
        for(const auto& active: _structureLayoutStack)
            if(entry.dependencies.count(active)) { safe = false; break; }
        if(safe) {
            if(cache.profile) ++cache.profile->componentViewHits;
            // 命中也消耗原展开的预算，并把依赖传给外层正在收集的部件。
            _structureLayoutBudget -= entry.cost;
            for(auto* recording: cache.recordings) {
                recording->dependencies.insert(entry.dependencies.begin(), entry.dependencies.end());
                recording->depth = std::max(recording->depth,
                    _structureLayoutStack.size()+entry.depth-recording->baseDepth);
            }
            for(const auto& view: entry.views) {
                auto mapping = view.mapping;
                for(auto& item: mapping)
                    for(auto& target: item.to) target = sourcePath+target.substr(4);
                ComponentView copy;
                copy.tree = view.tree->Clone();
                copy.mapping = std::move(mapping);
                copy.structureContext = view.structureContext;
                copy.overlayContext = view.overlayContext;
                copy.costBeforeEmit = view.costBeforeEmit;
                copy.replayable = view.replayable;
                result.push_back(std::move(copy));
            }
            if(complete) *complete = true;
            return result;
        }
        if(cache.profile) ++cache.profile->componentViewFallbacks;
        GenerateComponentLayouts(kind, node, axis, inverse, sourcePath, collect);
        return result;
    }
    // 达到容量限制只停止收录新条目，不裁掉视图或候选。
    if(cache.entries.size() >= 16384 || cache.nodes >= 65536 || cache.textBytes >= 8*1024*1024) {
        if(cache.profile) ++cache.profile->componentViewFallbacks;
        GenerateComponentLayouts(kind, node, axis, inverse, sourcePath, collect);
        return result;
    }
    if(cache.profile) ++cache.profile->componentViewMisses;
    const size_t invalidation = cache.invalidation, budget = _structureLayoutBudget;
    ComponentViewCache::Recording recording;
    recording.baseDepth = _structureLayoutStack.size();
    capturing = &recording;
    cache.recordings.push_back(&recording);
    {
        struct Pop {
            std::vector<ComponentViewCache::Recording*>& recordings;
            ~Pop() { recordings.pop_back(); }
        } pop{cache.recordings};
        GenerateComponentLayouts(kind, node, axis, inverse, sourcePath, collect);
    }
    if(cache.invalidation != invalidation || result.size() >= 64) {
        if(cache.profile) ++cache.profile->componentViewFallbacks;
        return result;
    }
    if(complete) *complete = true;
    // 整式没有任何可改写视图时不占收录名额；具名子部件的完整空结果仍用于轴向剪枝。
    if(root && node->GetType() == IDS_PATTERN && result.empty()) return result;
    size_t nodes = 0, bytes = key.size();
    bool fixedViews = true;
    std::function<void(IDS*)> count = [&](IDS* value) {
        ++nodes;
        if(value->GetType() == IDS_PATTERN)
            for(const auto& child: static_cast<Pattern*>(value)->GetpIDSRef()) count(child.get());
        else if(value->GetType() != IDS_IDEOGRAPH && value->GetType() != IDS_STROKE) fixedViews = false;
    };
    for(const auto& dependency: recording.dependencies) bytes += dependency.size();
    for(const auto& view: result) {
        count(view.tree.get());
        bytes += view.tree->toString().size();
        for(const auto& context: view.structureContext) bytes += context.size();
        for(const auto& context: view.overlayContext) bytes += context.size();
        for(const auto& mapping: view.mapping) {
            bytes += mapping.from.size();
            for(const auto& path: mapping.to) bytes += path.size();
        }
    }
    if(!fixedViews) {
        if(complete) *complete = false;
        return result;
    }
    if(cache.entries.size() >= 16384 || cache.nodes+nodes > 65536 || cache.textBytes+bytes > 8*1024*1024)
        return result;
    ComponentViewCache::Entry entry;
    entry.cost = budget-_structureLayoutBudget;
    entry.depth = recording.depth;
    entry.dependencies = std::move(recording.dependencies);
    for(const auto& view: result) {
        auto mapping = view.mapping;
        for(auto& item: mapping)
            for(auto& target: item.to) {
                if(target.compare(0, sourcePath.size(), sourcePath) != 0) return result;
                target = "root"+target.substr(sourcePath.size());
            }
        ComponentView copy;
        copy.tree = view.tree->Clone();
        copy.mapping = std::move(mapping);
        copy.structureContext = view.structureContext;
        copy.overlayContext = view.overlayContext;
        copy.costBeforeEmit = view.costBeforeEmit;
        copy.replayable = view.replayable;
        entry.views.push_back(std::move(copy));
    }
    if(cache.profile) {
        ++cache.profile->componentViewEntries;
        cache.profile->componentViewViews += entry.views.size();
        if(root && node->GetType() == IDS_PATTERN && !entry.views.empty()) {
            ++cache.profile->componentViewRootEntries;
            cache.profile->componentViewRootViews += entry.views.size();
        }
    }
    cache.nodes += nodes;
    cache.textBytes += bytes;
    cache.entries.emplace(key, std::move(entry));
    return result;
}
