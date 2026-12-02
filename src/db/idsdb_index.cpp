#include "ids4c/idsconst.h"
#include "idsdb_internal.h"
#include "idsdb_prepared_cache.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace {

using StrokeKeyBuilder = std::function<std::string(Stroke*)>;

std::string ComponentKey(const Ideograph& glyph) {
    if(!glyph.inUnicode()) return Ideograph(glyph.GetAbstractName()).toString();
    uint32_t cp = glyph.GetIdeo();
    const auto fallback = CJKsymFallbackTable.find(cp);
    if(fallback != CJKsymFallbackTable.end()) cp = fallback->second;
    return Ideograph(cp).toString();
}

void CollectDirectKeys(IDS* ids, std::unordered_set<std::string>& keys, const StrokeKeyBuilder& strokeKey = {}) {
    if(ids == nullptr) return;
    if(IsIdeograph(ids)) {
        keys.insert(ComponentKey(*AsIdeograph(ids)));
        return;
    }
    if(IsStroke(ids)) {
        if(strokeKey) keys.insert(strokeKey(AsStroke(ids)));
        for(const Stroke_Data& token: AsStroke(ids)->GetStroke()) {
            IDSOwner parsed = ParseIDSOwned(token.stroke);
            if(parsed != nullptr && IsIdeograph(parsed.get()))
                keys.insert(ComponentKey(*AsIdeograph(parsed.get())));
            else
                keys.insert(token.stroke);
        }
        return;
    }
    if(!IsPattern(ids)) return;

    Pattern* pattern = AsPattern(ids);
    for(const HVOriginRange& origin: pattern->GetHVOriginRanges()) {
        IDSOwner parsed = ParseIDSOwned(origin.glyph);
        if(parsed != nullptr && IsIdeograph(parsed.get()))
            keys.insert(ComponentKey(*AsIdeograph(parsed.get())));
    }
    for(const auto& child: pattern->GetpIDSRef()) CollectDirectKeys(child.get(), keys, strokeKey);
}

char SequenceAxis(IDCtype type) {
    if(type == IDC_HORIZONAL_ARRANGE || type == IDC_LEFT_RIGHT || type == IDC_LEFT_MIDDLE_RIGHT) return 'H';
    if(type == IDC_VERTICAL_ARRANGE || type == IDC_ABOVE_BELOW || type == IDC_ABOVE_MIDDLE_BELOW) return 'V';
    return 0;
}

// 字形键忽略后缀和 IVS，允许假阳性；复杂子树保留完整文本，不能单独证明覆盖。
std::string SequenceToken(IDS* node) {
    if(IsIdeograph(node)) return "g" + ComponentKey(*AsIdeograph(node));
    return "x" + node->toString();
}

std::string SequenceKey(char axis, const IDSOwnerList& children, size_t first, size_t last) {
    std::string key(1,axis);
    for(size_t i=first; i<last; ++i) {
        const std::string token=SequenceToken(children[i].get());
        key += std::to_string(token.size()) + ':' + token;
    }
    return key;
}

} // namespace

void IDSdatabase::BuildDirectComponentIndex() {
    for(auto& source: _directComponentIndex) source.clear();
    const IDSStorage* sources[] = {&_rawIDSDB, &_idsDB, &_strokeNeutralCompositionDB};
    const StrokeKeyBuilder strokeKey = [this](Stroke* stroke) {
        return "S:" + StrokeSimplify(*stroke).toString();
    };
    for(size_t sourceIndex = 0; sourceIndex < 3; sourceIndex++) {
        for(const auto& entry: *sources[sourceIndex]) {
            std::unordered_set<std::string> keys;
            for(const auto& ids: entry.second) CollectDirectKeys(ids.get(), keys, strokeKey);
            if(sourceIndex == 1) keys.insert(ComponentKey(entry.first));
            for(const std::string& key: keys) _directComponentIndex[sourceIndex][key].insert(entry.first);
        }
    }
    _directComponentIndexReady = true;
}

std::vector<Ideograph> IDSdatabase::ComponentSearchSeeds(const Ideograph& glyph) {
    std::vector<Ideograph> seeds{glyph};
    if(IsSingleStrokeIdeograph(glyph)) {
        const auto aliases = SingleStrokeAliases(glyph);
        seeds.insert(seeds.end(), aliases.begin(), aliases.end());
    }
    const auto& variants = GetSameIDSVariantIndex();
    const auto found = variants.find(glyph);
    if(found != variants.end()) seeds.insert(seeds.end(), found->second.begin(), found->second.end());
    return seeds;
}

size_t IDSdatabase::EstimateSearchTermPrevalence(IDS* term) {
    if(!_directComponentIndexReady) return _idsDB.size();

    IdeographSet owners;
    std::function<void(IDS*)> collect = [&](IDS* current) {
        if(IsIdeograph(current)) {
            const Ideograph& glyph = *AsIdeograph(current);
            std::unordered_set<std::string> keys;
            for(const Ideograph& seed: ComponentSearchSeeds(glyph)) keys.insert(ComponentKey(seed));
            for(const std::string& signature: SingleStrokeSignatures(glyph)) keys.insert(signature);
            for(size_t sourceIndex = 0; sourceIndex < _directComponentIndex.size(); ++sourceIndex) {
                if(sourceIndex == 2 && !config.fuzzyMatch.strokeNeutralComposition) continue;
                for(const std::string& key: keys) {
                    const auto found = _directComponentIndex[sourceIndex].find(key);
                    if(found != _directComponentIndex[sourceIndex].end())
                        owners.insert(found->second.begin(), found->second.end());
                }
            }
            return;
        }
        if(!IsSearchExpression(current)) return;
        const SearchExpression* expression = AsSearchExpression(current);
        if(expression->GetMode() != SEARCH_EXPRESSION_ANY || !expression->GetExceptTerms().empty()) return;
        for(const auto& choice: expression->GetTerms()) collect(choice.get());
    };
    collect(term);
    return owners.size();
}

bool IDSdatabase::FindRawLiteralSearchCandidates(IDS* query, IdeographSet& candidates) {
    candidates.clear();
    if(!_directComponentIndexReady || !IsSearchExpression(query)) return false;

    const auto& postings = _directComponentIndex[0];
    std::vector<std::string> pending;
    std::unordered_set<std::string> seen;
    std::function<void(IDS*)> collect = [&](IDS* node) {
        if(IsIdeograph(node)) {
            const Ideograph& glyph = *AsIdeograph(node);
            auto append = [&](const Ideograph& variant) {
                candidates.insert(variant);
                const std::string key = ComponentKey(variant);
                if(seen.insert(key).second) pending.push_back(key);
            };
            for(const Ideograph& seed: ComponentSearchSeeds(glyph)) append(seed);
            for(const auto& signature: SingleStrokeSignatures(glyph))
                if(seen.insert(signature).second) pending.push_back(signature);
        } else if(IsPattern(node)) {
            for(const auto& child: AsPattern(node)->GetpIDSRef()) collect(child.get());
        } else if(IsSearchExpression(node)) {
            for(const auto& term: AsSearchExpression(node)->GetTerms()) collect(term.get());
        }
    };
    collect(query);
    while(!pending.empty()) {
        const std::string key = std::move(pending.back());
        pending.pop_back();
        const auto found = postings.find(key);
        if(found == postings.end()) continue;
        for(const Ideograph& owner: found->second) {
            if(!candidates.insert(owner).second) continue;
            const std::string ownerKey = ComponentKey(owner);
            if(seen.insert(ownerKey).second) pending.push_back(ownerKey);
        }
        if(candidates.size() >= _idsDB.size() - _idsDB.size() / 4) return false;
    }
    return true;
}

bool IDSdatabase::FindViewSearchCandidates(IDS* query, IdeographSet& candidates, IDSQueryProfile* profile) {
    IDSqueryOptions modes;
    modes.strictEnclosureMatch = _strictEnclosureMatchForMatch;
    modes.filter.ignoreOverlayStructure = _ignoreOverlayStructureForMatch;
    modes.overlapMatchMode = _constrainOverlapForMatch ? IDS_OVERLAP_MATCH_CONSTRAINED : IDS_OVERLAP_MATCH_IGNORE;
    const std::string mode = StructureViewCacheSignature(modes);
    BuildPreparedStructureAxis(IDC_HORIZONAL_ARRANGE, profile);
    BuildPreparedStructureAxis(IDC_VERTICAL_ARRANGE, profile);
    auto& cached = _preparedStructureCache->searchIndex;
    if(!cached || cached->mode != mode) {
        auto built = std::make_shared<PreparedStructureCache::SearchIndex>();
        built->mode = mode;
        auto collectIntervals = [&](IDS* source,const Ideograph& owner) {
            if(!IsPattern(source)) return;
            Pattern* pattern=AsPattern(source);
            const char axis=SequenceAxis(pattern->GetIDC());
            if(!axis) return;
            const auto& children=pattern->GetpIDSRef();
            for(size_t first=0; first<children.size(); ++first)
                for(size_t last=first+2; last<=children.size(); ++last) {
                    auto key=SequenceKey(axis,children,first,last);
                    auto inserted=built->intervalPostings.emplace(std::move(key),IdeographSet{});
                    if(inserted.second) built->intervalKeyBytes += inserted.first->first.size();
                    if(inserted.first->second.insert(owner).second) ++built->intervalPairs;
                }
        };
        std::function<void(IDS*,const Ideograph&)> collect = [&](IDS* source,const Ideograph& owner) {
            std::unordered_set<std::string> keys;
            CollectDirectKeys(source, keys);
            for(const auto& key: keys) built->postings[key].insert(owner);
            if(!IsPattern(source)) return;
            Pattern* pattern = AsPattern(source);
            collectIntervals(source,owner);
            // 以精确源键记录共享视图的所有使用者，而不是依赖运行时指针。
            for(auto axis: {IDC_HORIZONAL_ARRANGE,IDC_VERTICAL_ARRANGE}) {
                const std::string key = ComponentViewKey(source,axis,true);
                built->owners[key].insert(owner);
                const auto& prepared = axis == IDC_HORIZONAL_ARRANGE
                    ? _preparedStructureCache->horizontal : _preparedStructureCache->vertical;
                const auto found = prepared.expressions.find(key);
                if(found == prepared.expressions.end() || !found->second->complete) {
                    built->fallback.insert(owner);
                    continue;
                }
                for(const auto& view: found->second->views) {
                    collectIntervals(view.tree.get(),owner);
                    std::unordered_set<std::string> viewKeys;
                    CollectDirectKeys(view.tree.get(),viewKeys);
                    for(const auto& component: viewKeys) built->postings[component].insert(owner);
                }
            }
            if(pattern->GetIDC() == IDC_HORIZONAL_ARRANGE || pattern->GetIDC() == IDC_VERTICAL_ARRANGE || pattern->GetIDC() == IDC_LEFT_RIGHT ||
                pattern->GetIDC() == IDC_ABOVE_BELOW || pattern->GetIDC() == IDC_LEFT_MIDDLE_RIGHT ||
                pattern->GetIDC() == IDC_ABOVE_MIDDLE_BELOW) {
                const size_t count = pattern->GetpIDSRef().size();
                for(size_t first=0; first<count; ++first)
                    for(size_t last=first+1; last<=count; ++last) {
                        ++built->intervals;
                        if(last-first == 1) continue;
                        // 来源注解不是区间的全部可匹配字形清单。尚未证明完整的
                        // 多节点组合必须保留回退，不能仅凭有注解就当作已覆盖。
                        ++built->unresolvedIntervals;
                        built->fallback.insert(owner);
                    }
            }
            for(const auto& child: pattern->GetpIDSRef()) collect(child.get(),owner);
        };
        for(const auto* storage: {&_rawIDSDB,&_idsDB,&_strokeNeutralCompositionDB}) {
            if(storage == &_strokeNeutralCompositionDB && !config.fuzzyMatch.strokeNeutralComposition) continue;
            for(const auto& entry: *storage)
                for(const auto& definition: entry.second) collect(definition.get(),entry.first);
        }
        // 部件键不保留地区后缀，反向传播会保守涵盖所有同 base 的引用者。
        std::vector<Ideograph> pending(built->fallback.begin(),built->fallback.end());
        for(size_t i=0; i<pending.size(); ++i) {
            const auto found = built->postings.find(ComponentKey(pending[i]));
            if(found == built->postings.end()) continue;
            for(const auto& owner: found->second)
                if(built->fallback.insert(owner).second) pending.push_back(owner);
        }
        cached = std::move(built);
    }
    if(profile) profile->indexDiagnostics.push_back("view-index sources=" + std::to_string(cached->owners.size()) +
        " intervals=" + std::to_string(cached->intervals) + " unresolved=" + std::to_string(cached->unresolvedIntervals) +
        " fallback=" + std::to_string(cached->fallback.size()) + "/" + std::to_string(_idsDB.size()));
    if(profile) {
        std::function<void(IDS*)> report = [&](IDS* term) {
            if(IsSearchExpression(term)) {
                for(const auto& child: AsSearchExpression(term)->GetTerms()) report(child.get());
                return;
            }
            if(!IsIdeograph(term)) return;
            IdeographSet hits;
            for(const auto& seed: ComponentSearchSeeds(*AsIdeograph(term)))
                for(IDS* definition: FindIDS(seed)) {
                    if(!IsPattern(definition)) continue;
                    Pattern* pattern=AsPattern(definition);
                    const char axis=SequenceAxis(pattern->GetIDC());
                    const auto& children=pattern->GetpIDSRef();
                    if(!axis || children.size()<2) continue;
                    const auto found=cached->intervalPostings.find(SequenceKey(axis,children,0,children.size()));
                    if(found!=cached->intervalPostings.end()) hits.insert(found->second.begin(),found->second.end());
                }
            IdeographSet combined=cached->fallback;
            combined.insert(hits.begin(),hits.end());
            profile->indexDiagnostics.push_back(term->toString() + ": interval-index direct_hits=" +
                std::to_string(hits.size()) + " with_fallback=" + std::to_string(combined.size()));
        };
        profile->indexDiagnostics.push_back("interval-index keys=" + std::to_string(cached->intervalPostings.size()) +
            " pairs=" + std::to_string(cached->intervalPairs) + " key_bytes=" + std::to_string(cached->intervalKeyBytes));
        report(query);
    }
    // 此阶段只验证覆盖账本；区间身份反查未闭合之前，不允许它独立排除字形。
    candidates.clear();
    (void)query;
    return false;
}

bool IDSdatabase::FindIndexedSearchCandidates(IDS* query, IdeographSet& candidates, IDSQueryProfile* profile, bool useViews) {
    candidates.clear();
    if(!_directComponentIndexReady || !IsSearchExpression(query) || _idsDB.empty() ||
        config.fuzzyMatch.unificationLevel != IWDS_UNIFICATION_NONE) return false;
    if(useViews) FindViewSearchCandidates(query,candidates,profile);
    const size_t broadThreshold = _idsDB.size() - _idsDB.size() / 4;
    auto allCandidates = std::make_shared<IdeographSet>();
    allCandidates->reserve(_idsDB.size());
    for(const auto& entry: _idsDB) allCandidates->insert(entry.first);
    using CandidateSet = std::shared_ptr<const IdeographSet>;
    const CandidateSet allCandidateSet = allCandidates;

    auto makeCandidateSet = [&](IdeographSet values) -> CandidateSet {
        if(values.size() >= broadThreshold) return allCandidateSet;
        return std::make_shared<IdeographSet>(std::move(values));
    };
    auto unionInto = [&](IdeographSet& target, const IdeographSet& source) {
        if(target.size() >= broadThreshold) return;
        target.insert(source.begin(), source.end());
        if(target.size() >= broadThreshold) target = *allCandidates;
    };

    auto directKeysCandidates = [&](const std::vector<std::string>& initialKeys, IdeographSet& output) {
        output.clear();
        std::vector<std::string> pending;
        std::unordered_set<std::string> seen;
        for(const std::string& key: initialKeys)
            if(seen.insert(key).second) pending.push_back(key);
        while(!pending.empty()) {
            const std::string key = std::move(pending.back());
            pending.pop_back();
            for(size_t sourceIndex = 0; sourceIndex < _directComponentIndex.size(); ++sourceIndex) {
                if(sourceIndex == 2 && !config.fuzzyMatch.strokeNeutralComposition) continue;
                const auto found = _directComponentIndex[sourceIndex].find(key);
                if(found == _directComponentIndex[sourceIndex].end()) continue;
                for(const Ideograph& owner: found->second) {
                    if(!output.insert(owner).second) continue;
                    const std::string ownerKey = ComponentKey(owner);
                    if(seen.insert(ownerKey).second) pending.push_back(ownerKey);
                }
            }
            if(output.size() >= broadThreshold) {
                output = *allCandidates;
                return;
            }
        }
    };

    auto directGlyphCandidates = [&](const Ideograph& glyph) {
        std::vector<std::string> keys;
        for(const std::string& signature: SingleStrokeSignatures(glyph)) keys.push_back(signature);
        for(const Ideograph& seed: ComponentSearchSeeds(glyph)) keys.push_back(ComponentKey(seed));
        IdeographSet values;
        directKeysCandidates(keys, values);
        return makeCandidateSet(std::move(values));
    };

    std::function<size_t(IDS*)> estimateNodePrevalence;
    estimateNodePrevalence = [&](IDS* node) -> size_t {
        if(IsIdeograph(node)) return EstimateSearchTermPrevalence(node);
        if(!IsPattern(node)) return _idsDB.size();
        const Pattern* pattern = AsPattern(node);
        const IDCtype idc = pattern->GetIDC();
        if(idc == IDC_UNKNOWN || idc == IDC_VARIANT || idc == IDC_SUBTRACT || idc == IDC_REPLACE)
            return _idsDB.size();
        size_t estimate = _idsDB.size();
        for(const auto& child: pattern->GetpIDSRef())
            estimate = std::min(estimate, estimateNodePrevalence(child.get()));
        return estimate;
    };

    std::unordered_map<Ideograph, CandidateSet, Ideograph_Hash> glyphCandidateMemo;
    std::unordered_set<Ideograph, Ideograph_Hash> glyphCandidateStack;
    IdeographSet topLevelGlyphs;
    std::function<void(IDS*)> collectTopLevelGlyphs = [&](IDS* term) {
        if(IsIdeograph(term)) {
            topLevelGlyphs.insert(*AsIdeograph(term));
        } else if(IsSearchExpression(term)) {
            for(const auto& child: AsSearchExpression(term)->GetTerms()) collectTopLevelGlyphs(child.get());
        }
    };
    for(const auto& term: AsSearchExpression(query)->GetTerms()) collectTopLevelGlyphs(term.get());
    std::function<CandidateSet(IDS*)> nodeCandidates;
    std::function<CandidateSet(const Ideograph&)> glyphCandidates;

    nodeCandidates = [&](IDS* node) -> CandidateSet {
        if(IsIdeograph(node)) return glyphCandidates(*AsIdeograph(node));
        if(IsStroke(node)) {
            for(const Stroke_Data& token: AsStroke(node)->GetStroke())
                if(token.stroke == "*" || token.stroke == "%") return allCandidateSet;
            const std::string key = "S:" + StrokeSimplify(*AsStroke(node)).toString();
            IdeographSet values;
            directKeysCandidates({key}, values);
            return makeCandidateSet(std::move(values));
        }
        if(!IsPattern(node)) return allCandidateSet;

        const Pattern* pattern = AsPattern(node);
        const IDCtype idc = pattern->GetIDC();
        if(idc == IDC_UNKNOWN || idc == IDC_VARIANT || idc == IDC_SUBTRACT || idc == IDC_REPLACE)
            return allCandidateSet;

        IdeographSet candidatesFromOrigins;
        for(const HVOriginRange& origin: pattern->GetHVOriginRanges()) {
            IDSOwner parsed = ParseIDSOwned(origin.glyph);
            if(parsed != nullptr && IsIdeograph(parsed.get())) {
                const CandidateSet source = directGlyphCandidates(*AsIdeograph(parsed.get()));
                unionInto(candidatesFromOrigins, *source);
            }
        }

        IDS* selectedChild = nullptr;
        size_t selectedEstimate = std::numeric_limits<size_t>::max();
        for(const auto& child: pattern->GetpIDSRef()) {
            const size_t estimate = estimateNodePrevalence(child.get());
            if(selectedChild == nullptr || estimate < selectedEstimate) {
                selectedChild = child.get();
                selectedEstimate = estimate;
            }
        }
        if(selectedChild == nullptr) return allCandidateSet;
        const CandidateSet selectedCandidates = nodeCandidates(selectedChild);
        unionInto(candidatesFromOrigins, *selectedCandidates);
        return makeCandidateSet(std::move(candidatesFromOrigins));
    };

    glyphCandidates = [&](const Ideograph& glyph) -> CandidateSet {
        const auto cached = glyphCandidateMemo.find(glyph);
        if(cached != glyphCandidateMemo.end()) return cached->second;
        if(!glyphCandidateStack.insert(glyph).second) return allCandidateSet;

        IdeographSet output = *directGlyphCandidates(glyph);
        std::unordered_set<IDS*> seenDefinitions;
        auto appendDefinition = [&](IDS* definition) {
            if(output.size() >= broadThreshold || definition == nullptr || !seenDefinitions.insert(definition).second) return;
            const CandidateSet branch = nodeCandidates(definition);
            if(profile && topLevelGlyphs.find(glyph) != topLevelGlyphs.end())
                profile->indexDiagnostics.push_back(glyph.toString() + ": definition " + definition->toString() +
                    " candidates=" + std::to_string(branch->size()));
            unionInto(output, *branch);
        };
        for(const Ideograph& seed: ComponentSearchSeeds(glyph)) {
            for(IDS* definition: FindIDS(seed)) appendDefinition(definition);
            const auto raw = _rawIDSDB.find(seed);
            if(raw != _rawIDSDB.end())
                for(const auto& definition: raw->second) appendDefinition(definition.get());
            if(output.size() >= broadThreshold) break;
        }

        glyphCandidateStack.erase(glyph);
        const CandidateSet result = makeCandidateSet(std::move(output));
        glyphCandidateMemo.emplace(glyph, result);
        return result;
    };

    auto termCandidates = [&](IDS* term, IdeographSet& output) {
        CandidateSet result;
        if(IsIdeograph(term)) result = glyphCandidates(*AsIdeograph(term));
        else if(IsSearchExpression(term)) {
            SearchExpression* any = AsSearchExpression(term);
            if(any->GetMode() != SEARCH_EXPRESSION_ANY || !any->GetExceptTerms().empty() || any->GetTerms().empty())
                return false;
            IdeographSet choices;
            for(const auto& choice: any->GetTerms()) {
                if(!IsIdeograph(choice.get())) return false;
                unionInto(choices, *glyphCandidates(*AsIdeograph(choice.get())));
            }
            result = makeCandidateSet(std::move(choices));
        } else return false;
        output = *result;
        return true;
    };

    SearchExpression* search = AsSearchExpression(query);
    if(search->GetMode() == SEARCH_EXPRESSION_EXCEPT || search->GetTerms().empty()) return false;
    bool haveRequiredTerm = false;
    for(const auto& term: search->GetTerms()) {
        IdeographSet termMatches;
        if(!termCandidates(term.get(), termMatches)) {
            if(profile) profile->indexDiagnostics.push_back(term->toString() + ": unsupported term");
            if(search->GetMode() == SEARCH_EXPRESSION_ANY) return false;
            continue;
        }
        if(profile) profile->indexDiagnostics.push_back(term->toString() + ": " + std::to_string(termMatches.size()) + " candidates");
        if(search->GetMode() == SEARCH_EXPRESSION_ANY) {
            candidates.insert(termMatches.begin(), termMatches.end());
        } else if(!haveRequiredTerm) {
            candidates = std::move(termMatches);
        } else if(search->GetMode() == SEARCH_EXPRESSION_ALL) {
            // 每项都是完整的保守候选集；同时满足的条件可以取交集。
            for(auto it = candidates.begin(); it != candidates.end();) {
                if(termMatches.find(*it) == termMatches.end()) it = candidates.erase(it);
                else ++it;
            }
        } else if(termMatches.size() < candidates.size()) {
            candidates = std::move(termMatches);
        }
        haveRequiredTerm = true;
    }
    if(!haveRequiredTerm || candidates.size() >= broadThreshold) return false;
    if(profile) profile->indexDiagnostics.push_back("recursive component candidates=" + std::to_string(candidates.size()));
    return true;
}
