#include "ids4c/idsconst.h"
#include "ids4c/idsdb.h"
#include "idsdb_prepared_cache.h"

#include <algorithm>
#include <chrono>

namespace {
bool PreparedWildcard(IDS* node) {
    return node->GetType() == IDS_SEARCHPARAM && static_cast<SearchParam*>(node)->GetParam() == SPARAM_QUESTIONMARK;
}
IDCtype PreparedAxis(Pattern* pattern) {
    if(pattern->GetOptionalInt() != 0) return IDC_UNKNOWN;
    const auto idc = pattern->GetIDC();
    return idc == IDC_HORIZONAL_ARRANGE || idc == IDC_VERTICAL_ARRANGE ? idc : IDC_UNKNOWN;
}
IDCtype PreparedAnyAxis(Pattern* pattern) {
    if(pattern->GetOptionalInt() != 0) return IDC_UNKNOWN;
    switch(pattern->GetIDC()) {
    case IDC_LEFT_RIGHT: case IDC_LEFT_MIDDLE_RIGHT: return IDC_HORIZONAL_ARRANGE;
    case IDC_ABOVE_BELOW: case IDC_ABOVE_MIDDLE_BELOW: return IDC_VERTICAL_ARRANGE;
    default: return PreparedAxis(pattern);
    }
}
} // namespace

struct IDSdatabase::PreparedStructureProgram {
    enum class Kind { Unsupported, TerminalHV, NestedHV, FullEnclosure } kind = Kind::Unsupported;
    IDCtype axis = IDC_UNKNOWN;
    IDSOwnerList horizontal;
    IDSOwnerList vertical;
    size_t horizontalDirectCount = 0;
    size_t verticalDirectCount = 0;
    bool fixed = false;
    size_t id = 0;
    std::string key;
    std::string strokeKey;
    std::string diagnostic;
};

IDSdatabase::PreparedStructureScope::PreparedStructureScope(
    IDSdatabase& value, IDS* query, const IDSqueryOptions& options): database(value),
    previousQuery(value._activePreparedQuery), previousProfile(value._activePreparedProfile),
    previousProgram(value._activePreparedProgram), previousNodes(std::move(value._activePreparedNodes)) {
    value._activePreparedQuery = nullptr;
    value._activePreparedProgram.reset();
    value._activePreparedNodes.clear();
    value._activePreparedProfile = options.profile;
    if(!options.prepareStructureViews || !options.cacheComponentViews || !value._componentViewCache ||
        !query) return;
    try {
        std::function<void(IDS*)> compile = [&](IDS* node) {
            if(node->GetType() == IDS_SEARCH) {
                for(const auto& child: static_cast<SearchExpression*>(node)->GetTerms()) compile(child.get());
                return;
            }
            if(node->GetType() != IDS_PATTERN) return;
            auto* pattern = static_cast<Pattern*>(node);
            auto program = value.CompilePreparedStructureQuery(node);
            if(program->kind != PreparedStructureProgram::Kind::Unsupported) {
                if(program->kind == PreparedStructureProgram::Kind::TerminalHV ||
                    program->kind == PreparedStructureProgram::Kind::NestedHV)
                    value.BuildPreparedStructureAxis(program->axis,options.profile);
            }
            if(program->fixed) value._activePreparedNodes.emplace(pattern,std::move(program));
            for(const auto& child: pattern->GetpIDSRef()) compile(child.get());
        };
        compile(query);
        if(query->GetType() == IDS_PATTERN)
            value._activePreparedProgram = value.CompilePreparedStructureQuery(query);
        if(options.profile && options.profile->verbose && value._activePreparedProgram &&
            options.profile->preparedProgramDiagnostics.size() < 32) {
            const auto& program = *value._activePreparedProgram;
            const char* kinds[] = {"unsupported", "terminal-hv", "nested-hv", "full-enclosure"};
            const std::string text = query->toString() + ": " + kinds[static_cast<size_t>(program.kind)] +
                "; " + program.diagnostic;
            auto& diagnostics = options.profile->preparedProgramDiagnostics;
            if(std::find(diagnostics.begin(),diagnostics.end(),text) == diagnostics.end()) diagnostics.push_back(text);
        }
        value._activePreparedQuery = query;
    } catch(...) {
        value._activePreparedQuery = previousQuery;
        value._activePreparedProfile = previousProfile;
        value._activePreparedProgram = std::move(previousProgram);
        value._activePreparedNodes = std::move(previousNodes);
        throw;
    }
}

IDSdatabase::PreparedStructureScope::~PreparedStructureScope() {
    database._activePreparedQuery = previousQuery;
    database._activePreparedProfile = previousProfile;
    database._activePreparedProgram = std::move(previousProgram);
    database._activePreparedNodes = std::move(previousNodes);
}

std::shared_ptr<IDSdatabase::PreparedStructureProgram> IDSdatabase::CompilePreparedStructureQuery(IDS* query) {
    if(!_preparedStructureCache) _preparedStructureCache = std::make_shared<PreparedStructureCache>();
    auto& programs = _preparedStructureCache->queries;
    const std::string key = ComponentViewKey(query,IDC_UNKNOWN,false);
    const auto found = programs.find(key);
    if(found != programs.end()) return found->second;
    auto result = std::make_shared<PreparedStructureProgram>();
    result->id = _nextFixedQueryId++;
    result->key = key;
    result->strokeKey = query->toString();
    std::function<bool(IDS*)> fixed = [&](IDS* node) {
        if(PreparedWildcard(node) || node->GetType() == IDS_IDEOGRAPH || node->GetType() == IDS_STROKE) return true;
        if(node->GetType() != IDS_PATTERN) return false;
        for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) if(!fixed(child.get())) return false;
        return true;
    };
    result->fixed = fixed(query);
    auto* pattern = static_cast<Pattern*>(query);
    const auto atomic = [&](IDS* node) {
        if(node->GetType() == IDS_STROKE) return true;
        if(node->GetType() != IDS_IDEOGRAPH) return false;
        const auto definitions = FindIDS(*static_cast<Ideograph*>(node));
        // 一画但含减法／结构的定义仍须走原逻辑，不能仅凭笔画数认作终端。
        return !definitions.empty() && std::all_of(definitions.begin(),definitions.end(),
            [](IDS* definition) { return definition->GetType() == IDS_STROKE; });
    };
    const IDCtype axis = PreparedAxis(pattern);
    const auto& children = pattern->GetpIDSRef();
    // 终端 HV 不要求两端封闭；前缀、后缀和多段通配都可消费同一套完整候选视图。
    if(axis != IDC_UNKNOWN && children.size() >= 2 && query->GetUniqueSeparator().empty() &&
        std::all_of(children.begin(),children.end(),[&](const IDSOwner& child) {
            return PreparedWildcard(child.get()) || atomic(child.get());
        })) {
        result->kind = PreparedStructureProgram::Kind::TerminalHV;
        result->axis = axis;
    } else if(pattern->GetIDC() == IDC_SURROUND_FULL && pattern->GetOptionalInt() == 0 &&
        children.size() == 2 && children[0]->GetType() == IDS_IDEOGRAPH &&
        PreparedWildcard(children[1].get()) && query->GetUniqueSeparator().empty()) {
        bool complete = true;
        bool unsafeView = false, nestedOverlay = false, tooManyViews = false, incompleteGenerator = false;
        std::string firstUnsafe;
        std::function<bool(IDS*)> safe = [&](IDS* node) {
            // 固定字形仍交给匹配器递归展开，不要求其定义是笔画序列。
            if(PreparedWildcard(node) || node->GetType() == IDS_IDEOGRAPH || atomic(node)) return true;
            if(node->GetType() != IDS_PATTERN) return false;
            auto* nested = static_cast<Pattern*>(node);
            const auto idc = nested->GetIDC();
            const bool enclosure = idc == IDC_SURROUND_FULL || idc == IDC_SURROUND_ABOVE || idc == IDC_SURROUND_BELOW ||
                idc == IDC_SURROUND_LEFT || idc == IDC_SURROUND_RIGHT || idc == IDC_SURROUND_UPPERLEFT ||
                idc == IDC_SURROUND_UPPERRIGHT || idc == IDC_SURROUND_LOWERLEFT || idc == IDC_SURROUND_LOWERRIGHT;
            if(!enclosure || nested->GetOptionalInt() != 0 ||
                nested->GetpIDSRef().size() != 2) return false;
            return (nested->GetpIDSRef()[0]->GetType() == IDS_IDEOGRAPH || atomic(nested->GetpIDSRef()[0].get())) &&
                PreparedWildcard(nested->GetpIDSRef()[1].get());
        };
        // 查询侧先编译所有定向视图；不把“候选也改写、查询也改写”误当成双向闭包。
        for(const auto current: {IDC_HORIZONAL_ARRANGE,IDC_VERTICAL_ARRANGE}) {
            const bool previousBuilding = _buildingPreparedViews, previousIncomplete = _preparedViewIncomplete;
            _buildingPreparedViews = true;
            _preparedViewIncomplete = false;
            struct Restore {
                bool& building; bool& incomplete; bool oldBuilding; bool oldIncomplete;
                ~Restore() { building = oldBuilding; incomplete = oldIncomplete; }
            } restore{_buildingPreparedViews,_preparedViewIncomplete,previousBuilding,previousIncomplete};
            auto& views = current == IDC_HORIZONAL_ARRANGE ? result->horizontal : result->vertical;
            std::unordered_set<std::string> seen;
            const EnclosureViewVisitor collect = [&](Pattern* view,const std::vector<EnclosurePathMapping>&) {
                    if(!seen.insert(ComponentViewKey(view,current,false)).second) return false;
                    if(views.size() >= 64) { complete = false; tooManyViews = true; return true; }
                    if(!_overlayLayoutStack.empty()) { complete = false; nestedOverlay = true; }
                    for(const auto& child: view->GetpIDSRef()) if(!safe(child.get())) {
                        complete = false; unsafeView = true;
                        if(firstUnsafe.empty()) firstUnsafe = child->toString();
                    }
                    views.push_back(view->Clone());
                    return false;
                };
            GenerateComponentLayouts(QueryLayoutKind::Full,query,current,false,"root",collect);
            (current == IDC_HORIZONAL_ARRANGE ? result->horizontalDirectCount : result->verticalDirectCount) = views.size();
            GenerateComponentLayouts(QueryLayoutKind::Structure,query,current,false,"root",collect);
            if(_preparedViewIncomplete || views.size() >= 64) { complete = false; incompleteGenerator = true; }
        }
        result->diagnostic = "horizontal=" + std::to_string(result->horizontal.size()) +
            ", vertical=" + std::to_string(result->vertical.size());
        if(unsafeView) result->diagnostic += "; unsupported view child=" + firstUnsafe;
        if(nestedOverlay) result->diagnostic += "; active overlay recursion";
        if(tooManyViews) result->diagnostic += "; view limit";
        if(incompleteGenerator) result->diagnostic += "; generator incomplete";
        if(complete) result->kind = PreparedStructureProgram::Kind::FullEnclosure;
    }
    if(result->kind == PreparedStructureProgram::Kind::Unsupported && axis != IDC_UNKNOWN &&
        query->GetUniqueSeparator().empty() && children.size() >= 2) {
        bool hasNested = false;
        bool allPreserveBoundary = true;
        for(const auto& child: children) {
            if(PreparedWildcard(child.get())) continue;
            if(child->GetType() != IDS_PATTERN) { allPreserveBoundary = false; break; }
            hasNested = true;
            const auto nested = CompilePreparedStructureQuery(child.get());
        // 内层可改写成与外层同轴的多段 HV 时，查询侧还可能跨父边界展平，不能直接否定。
        const bool preservesBoundary = nested->kind == PreparedStructureProgram::Kind::TerminalHV
            ? nested->axis != axis
            : nested->kind == PreparedStructureProgram::Kind::FullEnclosure &&
                (axis == IDC_HORIZONAL_ARRANGE ? nested->horizontal.empty() : nested->vertical.empty());
            if(!preservesBoundary) { allPreserveBoundary = false; break; }
        }
        if(hasNested && allPreserveBoundary) {
            result->kind = PreparedStructureProgram::Kind::NestedHV;
            result->axis = axis;
        }
    }
    if(key.size() <= 8192) {
        if(programs.size() >= 512) programs.erase(programs.begin());
        programs.emplace(key,result);
    }
    return result;
}

bool IDSdatabase::MatchSharedStructureQueries(const IDSOwnerList& alternatives,
    const IDSqueryOptions& options, std::vector<Ideograph>& matches) {
    if(!options.precompileQueryPlan || !options.cacheComponentViews || alternatives.size() < 2) return false;
    // 变量、search 和排除的语义不能用固定结构分支替代。
    std::function<bool(IDS*)> fixed = [&](IDS* node) {
        if(PreparedWildcard(node) || node->GetType() == IDS_IDEOGRAPH || node->GetType() == IDS_STROKE) return true;
        if(node->GetType() != IDS_PATTERN) return false;
        for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) if(!fixed(child.get())) return false;
        return true;
    };
    for(const auto& query: alternatives)
        if(query->GetType() != IDS_PATTERN || !fixed(query.get())) return false;
    IDSOwnerList roots;
    for(const auto& query: alternatives) roots.push_back(query->Clone());
    IDSOwner graph(new SearchExpression(std::move(roots),SEARCH_EXPRESSION_ANY));
    auto& queries = static_cast<SearchExpression*>(graph.get())->GetTerms();
    const bool oldOverlay = _ignoreOverlayStructureForMatch, oldOverlap = _constrainOverlapForMatch,
        oldStrict = _strictEnclosureMatchForMatch;
    struct Restore {
        IDSdatabase& db; bool overlay, overlap, strict;
        ~Restore() { db._ignoreOverlayStructureForMatch=overlay; db._constrainOverlapForMatch=overlap;
            db._strictEnclosureMatchForMatch=strict; }
    } restore{*this,oldOverlay,oldOverlap,oldStrict};
    _ignoreOverlayStructureForMatch=options.filter.ignoreOverlayStructure;
    _constrainOverlapForMatch=options.overlapMatchMode == IDS_OVERLAP_MATCH_CONSTRAINED;
    _strictEnclosureMatchForMatch=options.strictEnclosureMatch;
    _searchTermMemo.clear();
    _variableBindings.clear();
    for(const auto& query: queries) { PrepareQueryPlan(query.get(),options); PrepareComponentViews(query.get()); }
    PreparedStructureScope prepared(*this,graph.get(),options);
    // 所有分支都受同一轴向约束时，将已有的精确否定提升到共享入口。
    // Unsupported 分支不参与此优化，不能凭根符号猜测其等效视图。
    IDCtype commonAxis = IDC_UNKNOWN;
    for(const auto& query: queries) {
        const auto program=CompilePreparedStructureQuery(query.get());
        if(program->kind == PreparedStructureProgram::Kind::Unsupported || program->axis == IDC_UNKNOWN ||
            (commonAxis != IDC_UNKNOWN && commonAxis != program->axis)) { commonAxis=IDC_UNKNOWN; break; }
        commonAxis=program->axis;
    }
    std::vector<std::vector<Ideograph>> buckets(queries.size());
    for(size_t index=0; index<queries.size(); ++index) AppendSameIDSMatches(queries[index].get(),options,buckets[index]);
    const auto started=std::chrono::steady_clock::now();
    // 一次遍历；每个字形命中最早分支后即可停止，其详情仍由原始等价式生成。
    size_t progressCount=0;
    int previousPercent=-1;
    for(const auto& glyph: _idsDB) {
        if(options.progress) {
            const int percent=static_cast<int>(100*progressCount/_idsDB.size());
            if(percent!=previousPercent) {
                options.progress("Scanning",progressCount,_idsDB.size());
                previousPercent=percent;
            }
            ++progressCount;
        }
        if(options.profile) ++options.profile->visitedGlyphs;
        if(!ShouldIncludeResult(glyph.first,options)) continue;
        if(options.profile) ++options.profile->evaluatedGlyphs;
        const auto composed=_strokeNeutralCompositionDB.find(glyph.first);
        for(size_t index=0; index<queries.size(); ++index) {
            const auto evaluate=[&](const IDSOwnerList& entries,bool derived) {
                const bool previous=_matchingHVEnclosureView;
                _matchingHVEnclosureView=previous || derived;
                struct ViewRestore { bool& flag; bool value; ~ViewRestore(){flag=value;} } view{_matchingHVEnclosureView,previous};
                for(const auto& entry: entries) {
                    _variableBindings.clear();
                    if(options.filter.ignoreOverlayStructure && ContainsOverlay(entry.get())) continue;
                    if(commonAxis != IDC_UNKNOWN && entry->GetType() == IDS_PATTERN) {
                        const auto axis=PreparedAnyAxis(static_cast<Pattern*>(entry.get()));
                        if(axis != IDC_UNKNOWN && axis != commonAxis) continue;
                    }
                    if(options.profile) ++options.profile->entryMatchAttempts;
                    if(IDSmatch(entry.get(),queries[index].get())) return true;
                }
                return false;
            };
            if(evaluate(glyph.second,false) || (config.fuzzyMatch.strokeNeutralComposition &&
                composed != _strokeNeutralCompositionDB.end() && evaluate(composed->second,true))) {
                buckets[index].push_back(glyph.first); break;
            }
        }
    }
    if(options.profile) options.profile->candidateScanUs += static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-started).count());
    if(options.progress) options.progress("Scanning",_idsDB.size(),_idsDB.size());
    IdeographSet seen(matches.begin(),matches.end());
    for(const auto& bucket: buckets) for(const auto& glyph: bucket)
        if(seen.insert(glyph).second) matches.push_back(glyph);
    return true;
}

void IDSdatabase::BuildPreparedStructureAxis(IDCtype axis, IDSQueryProfile* profile,
    const std::function<void(int)>& progress) {
    if(!_preparedStructureCache) _preparedStructureCache = std::make_shared<PreparedStructureCache>();
    if(!_preparedStructureCache->loadAttempted) {
        _preparedStructureCache->loadAttempted = true;
        IDSqueryOptions options;
        options.strictEnclosureMatch = _strictEnclosureMatchForMatch;
        options.overlapMatchMode = _constrainOverlapForMatch ? IDS_OVERLAP_MATCH_CONSTRAINED : IDS_OVERLAP_MATCH_IGNORE;
        options.filter.ignoreOverlayStructure = _ignoreOverlayStructureForMatch;
        LoadStructureViewCache(StructureViewCacheSignature(options),profile);
        _preparedStructureCache->loadAttempted = true;
    }
    auto& output = axis == IDC_HORIZONAL_ARRANGE ? _preparedStructureCache->horizontal : _preparedStructureCache->vertical;
    if(output.ready) return;
    output.entries.clear();
    const auto started = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    output.expressions.clear();
    auto& shared = output.expressions;
    size_t storedNodes = 0, visited = 0;
    int reported = -1;
    const bool previousBuilding = _buildingPreparedViews, previousIncomplete = _preparedViewIncomplete;
    _buildingPreparedViews = true;
    struct Restore {
        bool& building; bool& incomplete; bool oldBuilding; bool oldIncomplete;
        ~Restore() { building = oldBuilding; incomplete = oldIncomplete; }
    } restore{_buildingPreparedViews,_preparedViewIncomplete,previousBuilding,previousIncomplete};
    std::vector<IDS*> sources;
    std::unordered_set<const IDS*> visitedNodes;
    std::function<void(IDS*)> collectSources = [&](IDS* node) {
        if(node->GetType() != IDS_PATTERN || !visitedNodes.insert(node).second) return;
        sources.push_back(node);
        for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) collectSources(child.get());
    };
    for(const auto* storage: {&_idsDB,&_rawIDSDB,&_strokeNeutralCompositionDB})
        for(const auto& glyph: *storage)
            for(const auto& source: glyph.second) collectSources(source.get());
    for(IDS* source: sources) {
        [&]() {
            auto* pattern = static_cast<Pattern*>(source);
            const auto idc = pattern->GetIDC();
            const std::string key = ComponentViewKey(source,axis,true);
            const auto existing = shared.find(key);
            if(existing != shared.end()) { output.entries.emplace(source,existing->second); return; }
            // 根部的另一轴 HV 不会由这些定向规则变成当前轴；不必展开整棵树来证明空集合。
            if((axis == IDC_VERTICAL_ARRANGE && idc == IDC_HORIZONAL_ARRANGE) ||
                (axis == IDC_HORIZONAL_ARRANGE && idc == IDC_VERTICAL_ARRANGE)) {
                return;
            }
            // 未规范化的原式和左右包围的同侧旧规则未纳入这条快速路径。
            if(idc == IDC_LEFT_RIGHT || idc == IDC_LEFT_MIDDLE_RIGHT || idc == IDC_ABOVE_BELOW ||
                idc == IDC_ABOVE_MIDDLE_BELOW ||
                ((idc == IDC_HORIZONAL_ARRANGE || idc == IDC_VERTICAL_ARRANGE) &&
                    !source->GetUniqueSeparator().empty()) ||
                (axis == IDC_HORIZONAL_ARRANGE && (idc == IDC_SURROUND_LEFT || idc == IDC_SURROUND_RIGHT))) return;
            if(storedNodes >= 2097152) return;
            auto entry = std::make_shared<PreparedStructureCache::Entry>();
            _preparedViewIncomplete = false;
            std::unordered_set<std::string> seen;
            const EnclosureViewVisitor collect = [&](Pattern* view,const std::vector<EnclosurePathMapping>& mapping) {
                    if(!seen.insert(ComponentViewKey(view,axis,true)).second) return false;
                    if(entry->views.size() >= 64) { _preparedViewIncomplete = true; return true; }
                    ComponentView saved;
                    saved.tree = view->Clone();
                    saved.mapping = mapping;
                    entry->views.push_back(std::move(saved));
                    return false;
                };
            // 通用组合器与直接规则的前缀检查不完全相同；取所有已有入口的并集，不能只取其一。
            for(const auto kind: {QueryLayoutKind::Overlay,QueryLayoutKind::Corner,QueryLayoutKind::Vertical,
                    QueryLayoutKind::ThreeSided,QueryLayoutKind::Full,QueryLayoutKind::Structure}) {
                if((kind == QueryLayoutKind::Overlay || kind == QueryLayoutKind::Vertical) && axis != IDC_VERTICAL_ARRANGE)
                    continue;
                GenerateComponentLayouts(kind,source,axis,true,"root",collect);
            }
            entry->complete = !_preparedViewIncomplete && entry->views.size() < 64;
            size_t entryNodes = 0;
            std::function<void(IDS*)> count = [&](IDS* node) {
                ++entryNodes;
                if(node->GetType() == IDS_PATTERN)
                    for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) count(child.get());
            };
            for(const auto& view: entry->views) count(view.tree.get());
            if(storedNodes+entryNodes > 2097152) { storedNodes = 2097152; return; }
            storedNodes += entryNodes;
            if(profile) {
                ++profile->preparedViewEntries;
                if(!entry->complete) ++profile->preparedViewIncomplete;
            }
            shared.emplace(key,entry);
            output.entries.emplace(source,std::move(entry));
        }();
        ++visited;
        const int percent = sources.empty() ? 100 : static_cast<int>(100*visited/sources.size());
        if(progress && percent != reported) { progress(percent); reported = percent; }
    }
    output.ready = true;
    if(profile) profile->preparedViewsBuildUs += static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-started).count());
    DiscardPreparationScratchViews();
}

bool IDSdatabase::MatchPreparedStructure(Pattern* candidate, Pattern* query, bool& handled) {
    handled = false;
    const auto selected = _activePreparedNodes.find(query);
    if(selected == _activePreparedNodes.end() || !_preparedStructureCache) return false;
    const auto& program = *selected->second;
    if(program.kind == PreparedStructureProgram::Kind::Unsupported) return false;
    if(!_structureLayoutStack.empty() || !_overlayLayoutStack.empty()) {
        if(_activePreparedProfile) ++_activePreparedProfile->preparedContextSkips;
        return false;
    }
    const auto matched = [&](Pattern* actual, Pattern* wanted) {
        const bool previous = _matchingHVEnclosureView;
        _matchingHVEnclosureView = true;
        struct Restore { bool& flag; bool old; ~Restore() { flag = old; } } restore{_matchingHVEnclosureView,previous};
        return MatchNormalizedPatterns(actual,wanted);
    };
    // 与已使用的“相反轴完整空集”相同，但无需查表，也覆盖未统一的原始四结构。
    const auto sourceAxis = PreparedAnyAxis(candidate);
    if(program.axis != IDC_UNKNOWN && sourceAxis != IDC_UNKNOWN && sourceAxis != program.axis) {
        handled = true;
        if(_activePreparedProfile) ++_activePreparedProfile->preparedMatches;
        return false;
    }
    if(program.kind == PreparedStructureProgram::Kind::FullEnclosure) {
        const auto axis = PreparedAnyAxis(candidate);
        if(axis == IDC_UNKNOWN) {
            // 现有全包围入口只接受同类全包围，或 H/V 排列；这些根类型不可能命中。
            switch(candidate->GetIDC()) {
            case IDC_OVERLAY:
            case IDC_SURROUND_UPPERLEFT: case IDC_SURROUND_UPPERRIGHT:
            case IDC_SURROUND_LOWERLEFT: case IDC_SURROUND_LOWERRIGHT:
            case IDC_SURROUND_ABOVE: case IDC_SURROUND_BELOW:
            case IDC_SURROUND_LEFT: case IDC_SURROUND_RIGHT:
                handled = true;
                if(_activePreparedProfile) ++_activePreparedProfile->preparedMatches;
                return false;
            default: return false;
            }
        }
        handled = true;
        if(_activePreparedProfile) ++_activePreparedProfile->preparedMatches;
        const auto& views = axis == IDC_HORIZONAL_ARRANGE ? program.horizontal : program.vertical;
        const bool rawArrangement = candidate->GetIDC() != axis;
        const size_t limit = !(_matchingHVEnclosureView || rawArrangement) ? views.size() : axis == IDC_HORIZONAL_ARRANGE
            ? program.horizontalDirectCount : program.verticalDirectCount;
        IDSOwner normalized;
        if(rawArrangement) {
            normalized.reset(new Pattern(axis,candidate->GetpIDS(),candidate->GetPreferSplitPoint(),nullptr,{},0,
                candidate->GetHVOriginRanges()));
            candidate = static_cast<Pattern*>(normalized.get());
        }
        for(size_t index = 0; index < limit; ++index)
            if(matched(candidate,static_cast<Pattern*>(views[index].get()))) return true;
        return false;
    }
    if(_matchingHVEnclosureView) {
        // 已派生的普通 HV 不允许再次改写父层；这两类查询的其他旧入口均不适用。
        // 全包围查询则只使用上面的直接规则，不能借用通用组合视图扩大闭包。
        const auto candidateAxis = PreparedAnyAxis(candidate);
        if(candidateAxis == IDC_UNKNOWN) return false;
        handled = true;
        if(_activePreparedProfile) ++_activePreparedProfile->preparedMatches;
        return candidateAxis == program.axis && MatchNormalizedPatterns(candidate,query);
    }
    auto& axis = program.axis == IDC_HORIZONAL_ARRANGE
        ? _preparedStructureCache->horizontal : _preparedStructureCache->vertical;
    auto found = axis.entries.find(candidate);
    std::shared_ptr<PreparedStructureCache::Entry> entry;
    if(found != axis.entries.end()) entry = found->second;
    else {
        const auto expression = axis.expressions.find(ComponentViewKey(candidate,program.axis,true));
        if(expression != axis.expressions.end()) entry = expression->second;
    }
    if(!entry || !entry->complete) {
        if(_activePreparedProfile) {
            auto& profile = *_activePreparedProfile;
            ++profile.preparedFallbacks;
            if(entry) ++profile.preparedIncompleteFallbacks;
            else {
                ++profile.preparedMissingEntries;
                const auto idc = candidate->GetIDC();
                if(idc == IDC_LEFT_RIGHT || idc == IDC_LEFT_MIDDLE_RIGHT || idc == IDC_ABOVE_BELOW ||
                    idc == IDC_ABOVE_MIDDLE_BELOW) ++profile.preparedMissingRaw;
                else if((idc == IDC_HORIZONAL_ARRANGE || idc == IDC_VERTICAL_ARRANGE) &&
                    !candidate->GetUniqueSeparator().empty()) ++profile.preparedMissingOrigin;
                else if(program.axis == IDC_HORIZONAL_ARRANGE &&
                    (idc == IDC_SURROUND_LEFT || idc == IDC_SURROUND_RIGHT)) ++profile.preparedMissingSide;
                else ++profile.preparedMissingOther;
            }
        }
        return false;
    }
    // 原树直接匹配和定向候选视图分开保留，避免改变原始 HV 来源限制。
    // 原树的直接匹配保留父层权限；只有派生视图才禁止再次重写父层。
    const bool direct = candidate->GetIDC() == query->GetIDC() &&
        (program.kind == PreparedStructureProgram::Kind::NestedHV
            ? MatchNormalizedPatterns(candidate,query) : matched(candidate,query));
    if(direct) {
        handled = true;
        if(_activePreparedProfile) ++_activePreparedProfile->preparedMatches;
        return true;
    }
    for(const auto& view: entry->views)
        if(matched(static_cast<Pattern*>(view.tree.get()),query)) {
            handled = true;
            if(_activePreparedProfile) ++_activePreparedProfile->preparedMatches;
            return true;
        }
    handled = entry->complete;
    if(_activePreparedProfile) {
        if(handled) ++_activePreparedProfile->preparedMatches;
        else ++_activePreparedProfile->preparedFallbacks;
    }
    return false;
}

std::optional<IDSdatabase::FixedGlyphKey> IDSdatabase::FixedGlyphMatchKey(IDS* candidate,IDS* query) const {
    if(!CanMemoizeFixedGlyphMatch() || query->GetType() != IDS_PATTERN) return {};
    const auto selected = _activePreparedNodes.find(static_cast<Pattern*>(query));
    if(selected == _activePreparedNodes.end() || !selected->second->fixed) return {};
    // 仅复用已经完成过笔画范围初始化的判定，避免跳过首次计算的副作用。
    if(_strokeRangeCache.find(candidate->toString()) == _strokeRangeCache.end() ||
        _strokeRangeCache.find(selected->second->strokeKey) == _strokeRangeCache.end()) return {};
    FixedGlyphKey key{*static_cast<Ideograph*>(candidate),{},0,0,false,false,false};
    key.origin = candidate->GetUniqueSeparator();
    key.query = selected->second->id;
    key.budget = _structureLayoutBudget;
    key.alternative = candidate->IsAlternativeDefinition();
    key.derived = _matchingHVEnclosureView;
    key.structural = _structuralPartMatch;
    return key;
}

bool IDSdatabase::PreparePersistentComponentViewCache(IDS* query,const IDSqueryOptions& options,
    std::function<void(int)> progress) {
    if(!query || !options.cacheComponentViews || !options.prepareStructureViews) return true;
    bool needed = false;
    {
        ComponentViewScope scope(*this,options);
        struct Modes {
            IDSdatabase& database;
            bool overlay, overlap, enclosure;
            ~Modes() {
                database._ignoreOverlayStructureForMatch = overlay;
                database._constrainOverlapForMatch = overlap;
                database._strictEnclosureMatchForMatch = enclosure;
            }
        } restore{*this,_ignoreOverlayStructureForMatch,_constrainOverlapForMatch,_strictEnclosureMatchForMatch};
        _ignoreOverlayStructureForMatch = options.filter.ignoreOverlayStructure;
        _constrainOverlapForMatch = options.overlapMatchMode == IDS_OVERLAP_MATCH_CONSTRAINED;
        _strictEnclosureMatchForMatch = options.strictEnclosureMatch;
        // 与运行时使用同一编译器，不在 GUI/CLI 复制一套语法猜测。
        std::function<void(IDS*)> inspect = [&](IDS* node) {
            if(needed || node->GetType() != IDS_PATTERN) return;
            auto program = CompilePreparedStructureQuery(node);
            if(program->kind == PreparedStructureProgram::Kind::TerminalHV ||
                program->kind == PreparedStructureProgram::Kind::NestedHV) { needed = true; return; }
            for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) inspect(child.get());
        };
        const auto alternatives = BuildEquivalentQueryOwners(query);
        for(const auto& alternative: alternatives) inspect(alternative.get());
    }
    return !needed || PreparePersistentComponentViewCache(options,std::move(progress));
}
