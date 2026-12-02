#include "ids4c/idsconst.h"
#include "ids4c/idsdb.h"

#include <chrono>

struct IDSdatabase::QueryPlan {
    struct View {
        IDSOwner tree;
        std::vector<EnclosurePathMapping> mapping;
    };
    struct Entry {
        std::vector<View> views;
        bool complete = false;
    };
    std::unordered_map<std::string,Entry> entries;
    size_t viewCount = 0;
    bool useful = false;
    IDSQueryProfile* profile = nullptr;
};

IDSdatabase::QueryPlanScope::QueryPlanScope(IDSdatabase& value, bool enabled):
    database(value), previous(value._queryPlan) {
    if(!enabled) database._queryPlan.reset();
    else if(!database._queryPlan) database._queryPlan = std::make_shared<QueryPlan>();
}
IDSdatabase::QueryPlanScope::~QueryPlanScope() { database._queryPlan = std::move(previous); }

std::string IDSdatabase::QueryLayoutKey(QueryLayoutKind kind, Pattern* query, IDCtype axis) const {
    return std::to_string(static_cast<int>(kind))+":"+std::to_string(axis)+":"+
        (_constrainOverlapForMatch ? "1" : "0")+(_strictEnclosureMatchForMatch ? "1" : "0")+
        (_ignoreOverlayStructureForMatch ? "1" : "0")+":"+query->GetUniqueSeparator()+query->toString();
}

bool IDSdatabase::GenerateQueryLayouts(QueryLayoutKind kind, Pattern* query, IDCtype axis,
    const std::string& path, const EnclosureViewVisitor& visitor) {
    switch(kind) {
    case QueryLayoutKind::Structure: return VisitStructureLayouts(query,axis,false,path,visitor);
    case QueryLayoutKind::Full: return VisitFullEnclosureLayouts(query,axis,false,path,visitor);
    case QueryLayoutKind::Corner: return VisitCornerEnclosureLayouts(query,axis,false,path,visitor);
    case QueryLayoutKind::Vertical: return VisitVerticalEnclosureLayouts(query,false,path,visitor);
    case QueryLayoutKind::ThreeSided: return VisitThreeSidedEnclosureLayouts(query,axis,false,path,visitor);
    case QueryLayoutKind::Overlay: return VisitOverlayLayouts(query,path,visitor);
    }
    return false;
}

void IDSdatabase::PrepareQueryPlan(IDS* query, const IDSqueryOptions& options) {
    if(!_queryPlan || _compilingQueryPlan || !options.precompileQueryPlan) return;
    auto& plan = *_queryPlan;
    plan.profile = options.profile;
    const auto started = plan.profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    std::unordered_set<std::string> visited;
    IdeographSet definitions;
    std::function<bool(IDS*)> hasVariable = [&](IDS* node) {
        if(node->GetType() == IDS_VARIABLE) return true;
        if(node->GetType() == IDS_PATTERN)
            for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef())
                if(hasVariable(child.get())) return true;
        if(node->GetType() == IDS_SEARCH) {
            auto* search = static_cast<SearchExpression*>(node);
            for(const auto& term: search->GetTerms()) if(hasVariable(term.get())) return true;
            for(const auto& term: search->GetExceptTerms()) if(hasVariable(term.get())) return true;
        }
        return false;
    };
    const auto compile = [&](QueryLayoutKind kind, Pattern* pattern, IDCtype axis) {
        const std::string key = QueryLayoutKey(kind,pattern,axis);
        if(plan.entries.count(key) || plan.entries.size() >= 512 || hasVariable(pattern)) return;
        QueryPlan::Entry entry;
        _queryPlanIncomplete = false;
        _compilingQueryPlan = true;
        struct CompileScope {
            bool& flag;
            ~CompileScope() { flag = false; }
        } scope{_compilingQueryPlan};
        GenerateQueryLayouts(kind,pattern,axis,"root",
            [&](Pattern* view,const std::vector<EnclosurePathMapping>& mapping) {
                if(hasVariable(view)) { _queryPlanIncomplete = true; return true; }
                if(entry.views.size() == 64) { _queryPlanIncomplete = true; return true; }
                entry.views.push_back({view->Clone(),mapping});
                return false;
            });
        entry.complete = !_queryPlanIncomplete && entry.views.size() < 64 &&
            plan.viewCount+entry.views.size() <= 2048;
        if(!entry.complete) entry.views.clear();
        plan.viewCount += entry.views.size();
        if(entry.complete) {
            bool rewritten = false;
            for(const auto& view: entry.views)
                for(const auto& mapping: view.mapping)
                    if(mapping.to.size() != 1 || mapping.to.front() != mapping.from) rewritten = true;
            // 只规范化了 HV 外壳而未重写子结构的计划通常更便宜直接执行。
            plan.useful = plan.useful || kind != QueryLayoutKind::Structure || rewritten;
        }
        if(plan.profile) {
            ++plan.profile->queryPlanEntries;
            plan.profile->queryPlanViews += entry.views.size();
        }
        plan.entries.emplace(key,std::move(entry));
    };
    std::function<void(IDS*)> visit = [&](IDS* node) {
        if(!node || visited.size() >= 512 || !visited.insert(node->GetUniqueSeparator()+node->toString()).second) return;
        if(node->GetType() == IDS_IDEOGRAPH) {
            const auto glyph = *static_cast<Ideograph*>(node);
            if(definitions.insert(glyph).second)
                for(IDS* definition: FindIDS(glyph)) visit(definition);
            return;
        }
        if(node->GetType() == IDS_SEARCH) {
            auto* search = static_cast<SearchExpression*>(node);
            for(const auto& term: search->GetTerms()) visit(term.get());
            for(const auto& term: search->GetExceptTerms()) visit(term.get());
            return;
        }
        if(node->GetType() != IDS_PATTERN) return;
        auto* pattern = static_cast<Pattern*>(node);
        for(IDCtype axis: {IDC_HORIZONAL_ARRANGE,IDC_VERTICAL_ARRANGE}) {
            compile(QueryLayoutKind::Structure,pattern,axis);
            const IDCtype idc = pattern->GetIDC();
            if(idc == IDC_SURROUND_FULL) compile(QueryLayoutKind::Full,pattern,axis);
            if(idc == IDC_SURROUND_UPPERLEFT || idc == IDC_SURROUND_UPPERRIGHT ||
                idc == IDC_SURROUND_LOWERLEFT || idc == IDC_SURROUND_LOWERRIGHT)
                compile(QueryLayoutKind::Corner,pattern,axis);
            if(idc == IDC_SURROUND_ABOVE || idc == IDC_SURROUND_BELOW) {
                if(axis == IDC_VERTICAL_ARRANGE) compile(QueryLayoutKind::Vertical,pattern,axis);
                else compile(QueryLayoutKind::ThreeSided,pattern,axis);
            }
            if((idc == IDC_SURROUND_LEFT || idc == IDC_SURROUND_RIGHT) && axis == IDC_VERTICAL_ARRANGE)
                compile(QueryLayoutKind::ThreeSided,pattern,axis);
        }
        for(const auto& child: pattern->GetpIDSRef()) visit(child.get());
    };
    visit(query);
    if(plan.profile) plan.profile->queryPlanBuildUs += static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-started).count());
}

bool IDSdatabase::VisitQueryLayouts(QueryLayoutKind kind, Pattern* query, IDCtype axis,
    const std::string& sourcePath, const EnclosureViewVisitor& visitor) {
    const IDCtype idc = query->GetIDC();
    // 这些情况原生成器也立即拒绝，无需序列化查询再查计划表。
    if(kind == QueryLayoutKind::Full && idc != IDC_SURROUND_FULL) return false;
    if(kind == QueryLayoutKind::Corner && idc != IDC_SURROUND_UPPERLEFT && idc != IDC_SURROUND_UPPERRIGHT &&
        idc != IDC_SURROUND_LOWERLEFT && idc != IDC_SURROUND_LOWERRIGHT) return false;
    if(kind == QueryLayoutKind::Vertical && idc != IDC_SURROUND_ABOVE && idc != IDC_SURROUND_BELOW) return false;
    if(kind == QueryLayoutKind::ThreeSided && idc != IDC_SURROUND_ABOVE && idc != IDC_SURROUND_BELOW &&
        idc != IDC_SURROUND_LEFT && idc != IDC_SURROUND_RIGHT) return false;
    // 活跃生成器具有自己的递归保护上下文，不能用在空上下文编译的结果替代它。
    if(_queryPlan && _queryPlan->useful && !_compilingQueryPlan &&
        _structureLayoutStack.empty() && _overlayLayoutStack.empty()) {
        const auto found = _queryPlan->entries.find(QueryLayoutKey(kind,query,axis));
        if(found != _queryPlan->entries.end() && found->second.complete) {
            if(_queryPlan->profile) ++_queryPlan->profile->queryPlanHits;
            if(_queryPlan->profile && _queryPlan->profile->verbose)
                ++_queryPlan->profile->queryLayoutHits[static_cast<size_t>(kind)];
            for(const auto& cached: found->second.views) {
                IDSOwner view = cached.tree->Clone();
                if(sourcePath == "root") {
                    if(visitor(static_cast<Pattern*>(view.get()),cached.mapping)) return true;
                } else {
                    auto mapping = cached.mapping;
                    for(auto& entry: mapping)
                        for(auto& target: entry.to) target = sourcePath+target.substr(4);
                    if(visitor(static_cast<Pattern*>(view.get()),mapping)) return true;
                }
            }
            return false;
        }
    }
    if(_queryPlan && _queryPlan->profile) {
        auto& profile = *_queryPlan->profile;
        ++profile.queryPlanFallbacks;
        if(profile.verbose) {
            ++profile.queryLayoutFallbacks[static_cast<size_t>(kind)];
            if(!_queryPlan->useful || _compilingQueryPlan) ++profile.queryPlanNoUseful;
            else if(!_structureLayoutStack.empty() || !_overlayLayoutStack.empty()) ++profile.queryPlanContext;
            else {
                const auto found = _queryPlan->entries.find(QueryLayoutKey(kind,query,axis));
                if(found == _queryPlan->entries.end()) ++profile.queryPlanMissing;
                else ++profile.queryPlanIncomplete;
            }
        }
    }
    return VisitComponentLayouts(kind,query,axis,false,sourcePath,visitor);
}
