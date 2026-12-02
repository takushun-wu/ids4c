#include "idsdb_query_internal.h"

#include <algorithm>
#include <functional>

// 仅固定字形和简单 any 可独立缓存；重复项的占用仍交给消费匹配。
static bool IsIndependentSearchTermMemoSafe(IDS* ids) {
    if(ids == nullptr) return false;
    if(!IsSearchExpression(ids)) return IsIdeograph(ids);

    SearchExpression* expression = AsSearchExpression(ids);
    if(expression->GetMode() != SEARCH_EXPRESSION_ANY || !expression->GetExceptTerms().empty() ||
        expression->GetTerms().empty())
        return false;
    for(const auto& term: expression->GetTerms())
        if(IsSearchExpression(term.get()) || !IsIdeograph(term.get()))
            return false;
    return true;
}

namespace {
constexpr size_t SearchCacheLimit = 8192;

void AppendSearchNodeKey(std::string& key, IDS* node) {
    if(!node) { key += "null;"; return; }
    const auto append = [&](const std::string& text) {
        key += std::to_string(text.size()) + ":" + text;
    };
    append(node->toString());
    append(node->GetUniqueSeparator());
    key += node->IsAlternativeDefinition() ? '1' : '0';
    if(IsPattern(node)) {
        key += std::to_string(AsPattern(node)->GetPreferSplitPoint()) + ";";
        for(const auto& child: AsPattern(node)->GetpIDSRef()) AppendSearchNodeKey(key, child.get());
    } else if(IsSearchExpression(node)) {
        for(const auto& child: AsSearchExpression(node)->GetTerms()) AppendSearchNodeKey(key, child.get());
        for(const auto& child: AsSearchExpression(node)->GetExceptTerms()) AppendSearchNodeKey(key, child.get());
    }
}
}

void IDSdatabase::ClearSearchStateCaches() {
    _searchPlans.clear();
    _searchPresence.clear();
    _searchFailures.clear();
    _searchTermPrevalence.clear();
    _searchStrokeMinimumCache.clear();
}

std::string IDSdatabase::SearchStateKey(IDS* candidate, const IDSOwnerList& terms) const {
    std::string key;
    for(bool flag: {_structuralPartMatch, _matchingHVEnclosureView, _ignoreOverlayStructureForMatch,
            _constrainOverlapForMatch, _strictEnclosureMatchForMatch}) key += flag ? '1' : '0';
    AppendSearchNodeKey(key, candidate);
    key += std::to_string(terms.size()) + ";";
    for(const auto& term: terms) AppendSearchNodeKey(key, term.get());
    return key;
}

bool IDSdatabase::MatchSearchTerms(IDS* candidate, const IDSOwnerList& terms) {
    bool safe = _cacheSearchStates && _iterStack.empty() && _variableBindings.empty() && !terms.empty() &&
        _structureLayoutStack.empty() && _overlayLayoutStack.empty() && _structureLayoutBudget == 0;
    for(const auto& term: terms) safe = safe && IsIndependentSearchTermMemoSafe(term.get());
    const std::string key = safe ? SearchStateKey(candidate, terms) : std::string();
    if(safe && _searchFailures.count(key)) return false;
    const bool matched = MatchSearchTermsUncached(candidate, terms);
    // 不缓存成功结果，不能据此恢复消费位置、变量绑定或剩余树。
    if(safe && !matched && _searchFailures.size() < SearchCacheLimit) _searchFailures.insert(key);
    return matched;
}

bool IDSdatabase::MatchSearchTermsUncached(IDS* idsInDB, const IDSOwnerList& terms) {
    if(idsInDB == nullptr || terms.empty()) return false;

    const bool planSafe = _cacheSearchStates && std::all_of(terms.begin(), terms.end(),
        [](const IDSOwner& term) { return IsIndependentSearchTermMemoSafe(term.get()); });
    const std::string planKey = planSafe ? SearchStateKey(nullptr, terms) : std::string();
    std::shared_ptr<std::vector<IDSOwnerList>> plan;
    const auto cachedPlan = _searchPlans.find(planKey);
    if(planSafe && cachedPlan != _searchPlans.end()) plan = cachedPlan->second;
    else {
        plan = std::make_shared<std::vector<IDSOwnerList>>(ExpandQueryOnlyTerms(terms));
        if(planSafe && _searchPlans.size() < SearchCacheLimit) _searchPlans.emplace(planKey, plan);
    }
    const auto& expandedTerms = *plan;
    if(expandedTerms.empty()) return false;

    for(const auto& expanded: expandedTerms) {
        size_t residueIndex = expanded.size();
        for(size_t index = 0; index < expanded.size(); index++)
            if(IsResidueCountQuery(expanded[index].get())) {
                if(residueIndex != expanded.size()) return false;
                residueIndex = index;
            }

        if(residueIndex == expanded.size()) {
            if(expanded.size() == 1 && (IsPattern(expanded.front().get()) || IsIdeograph(expanded.front().get())) &&
                IsSearchTermMemoSafe(expanded.front().get()) && _variableBindings.empty()) {
                if(MatchSearchTermCached(idsInDB, expanded.front().get())) return true;
                continue;
            }

            // 单项 <any> 的固定分支可先排除不可能命中的候选；可能命中时仍由下方消费匹配确认。
            if(expanded.size() == 1 && _variableBindings.empty() &&
                IsSearchExpression(expanded.front().get())) {
                SearchExpression* any = AsSearchExpression(expanded.front().get());
                if(any->GetMode() == SEARCH_EXPRESSION_ANY && any->GetExceptTerms().empty() &&
                    !any->GetTerms().empty()) {
                    bool prefilterSafe = true;
                    bool possibleMatch = false;
                    for(const auto& choice: any->GetTerms()) {
                        if(!IsSearchTermMemoSafe(choice.get())) {
                            prefilterSafe = false;
                            break;
                        }
                        if(MatchSearchTermCached(idsInDB, choice.get())) {
                            possibleMatch = true;
                            break;
                        }
                    }
                    if(prefilterSafe && !possibleMatch) continue;
                }
            }

            // 多项 search 的完整消费匹配很昂贵，尤其是 lv2 将一个条件
            // 展开为 <any=...> 后会在每个节点尝试多个等价分支。先做
            // 不改变语义的必要条件筛选，失败时无需克隆候选树并递归消费。
            bool canPrefilter = _useSearchPresencePrefilter && expanded.size() > 1 && _variableBindings.empty();
            if(canPrefilter) {
                if(_activePreparedProfile) ++_activePreparedProfile->searchTermPrefilterAttempts;
                // 固定字形用只读单项匹配缓存；复杂 any 仍在克隆树上做消费式检查。
                auto savedIterStack = std::move(_iterStack);
                _iterStack.clear();
                auto savedVariableBindings = std::move(_variableBindings);
                _variableBindings.clear();
                auto savedSearchTermMemo = std::move(_searchTermMemo);
                _searchTermMemo.clear();
                bool prefilterMatched = true;
                std::vector<IDS*> prefilterTerms;
                prefilterTerms.reserve(expanded.size());
                for(const auto& term: expanded) {
                    if(!IsIndependentSearchTermMemoSafe(term.get())) {
                        canPrefilter = false;
                        break;
                    }
                    prefilterTerms.push_back(term.get());
                }
                // 直接字形优先于 <any>；同类条件按倒排候选规模从小到大，
                // 先运行更有机会淘汰当前字形的条件。
                auto prevalence = [this](IDS* term) {
                    std::string key;
                    AppendSearchNodeKey(key, term);
                    const auto cached = _searchTermPrevalence.find(key);
                    if(cached != _searchTermPrevalence.end()) return cached->second;
                    const size_t estimate = EstimateSearchTermPrevalence(term);
                    _searchTermPrevalence.emplace(key, estimate);
                    if(_activePreparedProfile)
                        _activePreparedProfile->indexDiagnostics.push_back(
                            "search-prefilter estimate " + term->toString() + ": " + std::to_string(estimate));
                    return estimate;
                };
                std::stable_sort(prefilterTerms.begin(), prefilterTerms.end(), [&](IDS* left, IDS* right) {
                    const bool leftAny = IsSearchExpression(left);
                    const bool rightAny = IsSearchExpression(right);
                    if(leftAny != rightAny) return !leftAny;
                    return prevalence(left) < prevalence(right);
                });
                for(IDS* term: prefilterTerms) {
                    if(!canPrefilter) break;
                    _iterStack.clear();
                    // 活动视图递归有独立循环栈和剩余预算，不能当作根上下文复用。
                    const bool cachePresence = _cacheSearchStates && _structureLayoutStack.empty() &&
                        _overlayLayoutStack.empty() && _structureLayoutBudget == 0;
                    IDSOwnerList isolatedTerm;
                    if(cachePresence) isolatedTerm.push_back(term->Clone());
                    const std::string presenceKey = cachePresence ? SearchStateKey(idsInDB, isolatedTerm) : std::string();
                    const auto cachedPresence = _searchPresence.find(presenceKey);
                    if(cachePresence && cachedPresence != _searchPresence.end()) {
                        if(!cachedPresence->second) { prefilterMatched = false; break; }
                        continue;
                    }
                    if(_activePreparedProfile) ++_activePreparedProfile->searchTermPresenceChecks;
                    bool present = false;
                    if(IsIdeograph(term)) present = MatchSearchTermCached(idsInDB, term);
                    else {
                        IDSOwner prefilterCandidate = idsInDB->Clone();
                        std::vector<IDS*> oneTerm = {term};
                        present = IDSsearch(prefilterCandidate.get(), oneTerm) && oneTerm.empty();
                    }
                    if(cachePresence && _searchPresence.size() < SearchCacheLimit)
                        _searchPresence.emplace(presenceKey, present);
                    if(!present) {
                        prefilterMatched = false;
                        break;
                    }
                }
                _iterStack = std::move(savedIterStack);
                _variableBindings = std::move(savedVariableBindings);
                _searchTermMemo = std::move(savedSearchTermMemo);
                if(canPrefilter && !prefilterMatched) {
                    if(_activePreparedProfile) ++_activePreparedProfile->searchTermPrefilterRejects;
                    continue;
                }
            }

            std::vector<IDS*> pending;
            pending.reserve(expanded.size());
            for(const auto& term: expanded)
                pending.push_back(term.get());

            IDSOwner candidate = idsInDB->Clone();
            if(IDSsearch(candidate.get(), pending) && pending.empty()) return true;
            continue;
        }

        SearchParam*      residue = AsSearchParam(expanded[residueIndex].get());
        std::vector<IDS*> beforeTerms;
        std::vector<IDS*> afterTerms;
        beforeTerms.reserve(residueIndex);
        afterTerms.reserve(expanded.size() - residueIndex - 1);
        for(size_t index = 0; index < expanded.size(); index++) {
            if(index < residueIndex)
                beforeTerms.push_back(expanded[index].get());
            else if(index > residueIndex)
                afterTerms.push_back(expanded[index].get());
        }

        // A full match of one glyph consumes the entire candidate, so residue is zero.
        // Exact zero retains the same-glyph and identical-IDS search behavior.
        // ideograph+suffix is also treated as a single glyph, so residue is zero.
        bool wholeGlyphMatch = false;
        if(beforeTerms.size() == 1 && afterTerms.empty()) {
            IDS* beforeTerm = beforeTerms.front();
            if(IsIdeograph(beforeTerm))
                wholeGlyphMatch = MatchesSameIDS(idsInDB, *AsIdeograph(beforeTerm), true);
            else if(IsSearchExpression(beforeTerm) &&
                AsSearchExpression(beforeTerm)->GetMode() == SEARCH_EXPRESSION_ANY)
                // <any=A,B> 作为一个部件搜索项直接传递时，仍需保留 residue=0
                // 对“候选字形本身命中 A 或 B”的处理。
                wholeGlyphMatch = IDSmatch(idsInDB, beforeTerm);
        }
        if(wholeGlyphMatch) {
            if(residue->GetStrokeMinimum() == 0 && residue->GetStrokeMaximum() == 0) return true;
            continue;
        }

        IDSOwner remainder = idsInDB->Clone();
        if(!beforeTerms.empty()) {
            std::vector<IDS*> pending = beforeTerms;
            IDSOwner          reduced;
            if(!IDSsearch(remainder.get(), pending, &reduced) || !pending.empty()) continue;
            if(reduced != nullptr) remainder = std::move(reduced);
        }
        if(!afterTerms.empty()) {
            std::vector<IDS*> pending = afterTerms;
            IDSOwner          ignored;
            IDSOwner          validation = idsInDB->Clone();
            if(!IDSsearch(validation.get(), pending, &ignored) || !pending.empty()) continue;
        }
        if(MatchStrokeCount(remainder.get(), residue)) return true;
    }
    return false;
}
