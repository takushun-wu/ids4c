#include "ids4c/idsconst.h"
#include "idsdb_internal.h"

#include <algorithm>
#include <limits>
#include <utility>

void IDSdatabase::ClearSingleStrokeCaches() {
    _singleStrokeSignatures.clear();
    _singleStrokeAliases.clear();
}

void IDSdatabase::MakeStrokeDB() {
    ClearSingleStrokeCaches();
    _strokeDB.clear();
    for(const auto& i: _rawIDSDB) {
        std::vector<std::string> strokeVec;
        const auto& pIDSVec = i.second;
        if(i.first.GetSuffix() == "" && pIDSVec.size() == 1 && IsStroke(pIDSVec[0].get()) &&
            AsStroke(pIDSVec[0].get())->isBasicStroke()) {
            for(auto j: AsStroke(pIDSVec[0].get())->GetStroke())
                strokeVec.push_back((j.neg ? "-" : "") + j.stroke);
            _strokeDB.insert({i.first.toString(), strokeVec});
        }
    }
}

void IDSdatabase::MakeStrokeRevDB() {
    _strokeRevDB.clear();
    for(auto i: _strokeDB) {
        std::string combinedStr, combinedStr2;
        for(auto j: i.second)
            combinedStr += j, combinedStr2 = "-" + j + combinedStr2;
        if(_strokeRevDB.find(combinedStr) == _strokeRevDB.end()) {
            _strokeRevDB.insert({combinedStr, i.first});
            _strokeRevDB.insert({combinedStr2, "-" + i.first});
        } else if(_strokeRevDB[combinedStr] > i.first)
            _strokeRevDB[combinedStr] = i.first, _strokeRevDB[combinedStr2] = "-" + i.first;
    }
}
static bool IsAsciiLetter(char character) {
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z');
}

static bool IsPureLetterStroke(Stroke* stroke) {
    const std::vector<Stroke_Data> strokes = stroke->GetStroke();
    if(strokes.empty() || !stroke->GetBreakPos().empty() || !stroke->GetCrossData().empty() || stroke->isEnclosed())
        return false;

    for(const Stroke_Data& item: strokes) {
        if(item.neg || item.stroke.empty()) return false;
        for(const char character: item.stroke)
            if(!IsAsciiLetter(character)) return false;
    }
    return true;
}

static StrokeCountSet AddStrokeCountSets(const StrokeCountSet& left, const StrokeCountSet& right) {
    StrokeCountSet out;
    for(const uint32_t leftCount: left)
        for(const uint32_t rightCount: right)
            if(leftCount <= std::numeric_limits<uint32_t>::max() - rightCount) out.insert(leftCount + rightCount);
    return out;
}

void IDSdatabase::MakeStrokeCountCache() {
    for(const auto& entry: _rawIDSDB) {
        if(_strokeCountCache.find(entry.first) != _strokeCountCache.end()) continue;
        std::unordered_set<Ideograph, Ideograph_Hash> recursionStack;
        IDSOwner                                      root(new Ideograph(entry.first));
        CalculateStrokeCounts(root.get(), recursionStack);
    }
}

StrokeCountSet IDSdatabase::CalculateStrokeCounts(
    IDS* ids, std::unordered_set<Ideograph, Ideograph_Hash>& recursionStack) {
    if(ids == nullptr) return StrokeCountSet();

    if(IsStroke(ids)) {
        Stroke*                        stroke  = AsStroke(ids);
        const std::vector<Stroke_Data> strokes = stroke->GetStroke();
        if(IsPureLetterStroke(stroke)) return StrokeCountSet({1});

        const std::vector<size_t> breaks           = stroke->GetBreakPos();
        uint32_t                  count            = 0;
        bool                      previousWasCurve = false;
        for(size_t index = 0; index < strokes.size(); index++) {
            bool breakBeforeCurrent = false;
            for(const size_t breakPosition: breaks)
                if(breakPosition + 1 == index) {
                    breakBeforeCurrent = true;
                    break;
                }

            const bool isCurve = IsCurveStrokeFragment(strokes[index].stroke);

            const bool connectedByCurve = index != 0 && !breakBeforeCurrent && (previousWasCurve || isCurve);
            if(!connectedByCurve) {
                if(count == std::numeric_limits<uint32_t>::max()) return StrokeCountSet();
                count++;
            }
            previousWasCurve = isCurve;
        }
        return StrokeCountSet({count});
    }

    if(IsPattern(ids)) {
        StrokeCountSet totals({0});
        for(const auto& child: AsPattern(ids)->GetpIDSRef()) {
            const StrokeCountSet childCounts = CalculateStrokeCounts(child.get(), recursionStack);
            if(childCounts.empty()) return StrokeCountSet();
            totals = AddStrokeCountSets(totals, childCounts);
            if(totals.empty()) return StrokeCountSet();
        }
        return totals;
    }

    if(!IsIdeograph(ids)) return StrokeCountSet();
    const Ideograph ideograph = *AsIdeograph(ids);
    const auto      cached    = _strokeCountCache.find(ideograph);
    if(cached != _strokeCountCache.end()) return cached->second;
    if(recursionStack.find(ideograph) != recursionStack.end()) return StrokeCountSet();

    const auto entries = _rawIDSDB.find(ideograph);
    if(entries == _rawIDSDB.end()) return StrokeCountSet();

    recursionStack.insert(ideograph);
    StrokeCountSet counts;
    for(const auto& entry: entries->second) {
        const StrokeCountSet entryCounts = CalculateStrokeCounts(entry.get(), recursionStack);
        counts.insert(entryCounts.begin(), entryCounts.end());
    }
    recursionStack.erase(ideograph);

    if(!counts.empty()) {
        _strokeCountCache[ideograph] = counts;
        _pendingStrokeCountCache.insert(ideograph);
    }
    return counts;
}

StrokeCountSet IDSdatabase::GetStrokeCounts(IDS* ids) {
    std::unordered_set<Ideograph, Ideograph_Hash> recursionStack;
    return CalculateStrokeCounts(ids, recursionStack);
}

IDSdatabase::StrokeCountRange IDSdatabase::GetStrokeRange(IDS* ids) {
    StrokeCountRange unknown;
    if(ids == nullptr) return unknown;

    const std::string cacheKey = ids->toString();
    const auto        cached   = _strokeRangeCache.find(cacheKey);
    if(cached != _strokeRangeCache.end()) return cached->second;

    const uint32_t maximumValue = std::numeric_limits<uint32_t>::max();
    auto           fromCounts   = [](const StrokeCountSet& counts) {
        StrokeCountRange range;
        if(counts.empty()) return range;

        range.minimum = *std::min_element(counts.begin(), counts.end());
        range.maximum = *std::max_element(counts.begin(), counts.end());
        range.bounded = true;
        return range;
    };
    auto addRanges = [maximumValue](StrokeCountRange& total, const StrokeCountRange& child) {
        if(total.minimum > maximumValue - child.minimum)
            total.minimum = maximumValue;
        else
            total.minimum += child.minimum;

        if(!total.bounded || !child.bounded || total.maximum > maximumValue - child.maximum) {
            total.maximum = maximumValue;
            total.bounded = false;
        } else {
            total.maximum += child.maximum;
        }
    };

    StrokeCountRange range;
    if(IsWildcard(ids) || IsVariable(ids)) {
        // 通配符和变量的实际部件未知：最少可以贡献 0 画，不能假定上界。
    } else if(IsStroke(ids) && HasStrokeSequenceWildcard(AsStroke(ids))) {
        // 通配链的笔画数不确定，不能用固定笔画数剪枝。
    } else if(IsStroke(ids) || IsIdeograph(ids)) {
        range = fromCounts(GetStrokeCounts(ids));
    } else if(IsSearchParam(ids)) {
        SearchParam* param = AsSearchParam(ids);
        if(param->GetParam() == SPARAM_STROKE_COUNT) {
            range.minimum = param->GetStrokeMinimum();
            range.maximum = param->GetStrokeMaximum();
            range.bounded = true;
        }
    } else if(IsSearchExpression(ids)) {
        SearchExpression* search = AsSearchExpression(ids);
        if(search->GetMode() == SEARCH_EXPRESSION_ANY) {
            bool haveAlternative = false;
            for(const auto& term: search->GetTerms()) {
                const StrokeCountRange child = GetStrokeRange(term.get());
                if(!haveAlternative) {
                    range           = child;
                    haveAlternative = true;
                    continue;
                }

                range.minimum = std::min(range.minimum, child.minimum);
                if(!range.bounded || !child.bounded)
                    range.bounded = false, range.maximum = maximumValue;
                else
                    range.maximum = std::max(range.maximum, child.maximum);
            }
            // <any> 可以在更大的候选树中命中一个部件，不能使用上界剪枝。
            if(haveAlternative) range.bounded = false, range.maximum = maximumValue;
        } else if(search->GetMode() == SEARCH_EXPRESSION_ALL) {
            range.minimum   = 0;
            range.maximum   = 0;
            range.bounded   = true;
            bool hasResidue = false;
            for(const auto& term: search->GetTerms()) {
                StrokeCountRange child;
                if(IsResidueCountQuery(term.get())) {
                    if(hasResidue) {
                        range.bounded = false;
                        range.maximum = maximumValue;
                        continue;
                    }
                    SearchParam* residue = AsSearchParam(term.get());
                    child.minimum        = residue->GetStrokeMinimum();
                    child.maximum        = residue->GetStrokeMaximum();
                    child.bounded        = true;
                    hasResidue           = true;
                } else {
                    child = GetStrokeRange(term.get());
                }
                addRanges(range, child);
            }

            // 没有 residue 时，search 只约束部件，候选字形仍可有额外笔画。
            if(!hasResidue) {
                range.bounded = false;
                range.maximum = maximumValue;
            }
        }
    } else if(IsPattern(ids)) {
        range.minimum = 0;
        range.maximum = 0;
        range.bounded = true;
        for(const auto& child: AsPattern(ids)->GetpIDSRef())
            addRanges(range, GetStrokeRange(child.get()));
    }

    _strokeRangeCache.insert({cacheKey, range});
    return range;
}

bool IDSdatabase::HasDisjointStrokeRange(IDS* candidate, IDS* query) {
    if(candidate == nullptr || query == nullptr) return false;
    // 两者的范围都是 [0,+inf)，不必为候选树计算笔画范围。
    if(IsWildcard(query) || IsVariable(query)) return false;

    // 字形节点还可能通过后缀互认、同 IDS 或 CJK 符号回退命中，
    // 这些等价关系不要求两个字形的笔画缓存相同。
    if(IsIdeograph(candidate) && IsIdeograph(query)) return false;

    const StrokeCountRange candidateRange = GetStrokeRange(candidate);
    const StrokeCountRange queryRange     = GetStrokeRange(query);

    if(candidateRange.bounded && queryRange.minimum > candidateRange.maximum) return true;
    if(queryRange.bounded && candidateRange.minimum > queryRange.maximum) return true;
    return false;
}

uint32_t IDSdatabase::GetSearchMatchStrokeMinimum(IDS* ids) {
    if(ids == nullptr) return 0;
    const std::string key = ids->toString();
    const auto cached = _searchStrokeMinimumCache.find(key);
    if(cached != _searchStrokeMinimumCache.end()) return cached->second;

    uint32_t minimum = 0;
    if(IsIdeograph(ids)) {
        const StrokeCountSet exactCounts = GetStrokeCounts(ids);
        if(exactCounts.empty()) {
            _searchStrokeMinimumCache.emplace(key, 0);
            return 0;
        }
        minimum = *std::min_element(exactCounts.begin(), exactCounts.end());
        const Ideograph query = *AsIdeograph(ids);
        const Ideograph pure = query.inUnicode() ? Ideograph(query.GetIdeo()) : Ideograph(query.GetAbstractName());
        const auto variants = _cache_IdeoSuffixLookup.find(pure);
        if(variants != _cache_IdeoSuffixLookup.end()) {
            for(const VSandSuffix& variant: variants->second) {
                Ideograph glyph = query.inUnicode()
                    ? Ideograph(query.GetIdeo(), variant.vs, variant.suffix)
                    : Ideograph(query.GetAbstractName() + "." + variant.suffix);
                const StrokeCountSet counts = GetStrokeCounts(&glyph);
                if(counts.empty()) {
                    minimum = 0;
                    break;
                }
                minimum = std::min(minimum, *std::min_element(counts.begin(), counts.end()));
            }
        }
    } else if(IsSearchExpression(ids) &&
        AsSearchExpression(ids)->GetMode() == SEARCH_EXPRESSION_ANY &&
        !AsSearchExpression(ids)->GetTerms().empty()) {
        minimum = std::numeric_limits<uint32_t>::max();
        for(const auto& choice: AsSearchExpression(ids)->GetTerms())
            minimum = std::min(minimum, GetSearchMatchStrokeMinimum(choice.get()));
        if(minimum == std::numeric_limits<uint32_t>::max()) minimum = 0;
    } else {
        minimum = GetStrokeRange(ids).minimum;
    }

    _searchStrokeMinimumCache.emplace(key, minimum);
    return minimum;
}

bool IDSdatabase::MatchStrokeCount(IDS* ids, SearchParam* query) {
    if(query == nullptr ||
        (query->GetParam() != SPARAM_STROKE_COUNT && query->GetParam() != SPARAM_RESIDUE_STROKE_COUNT))
        return false;
    const StrokeCountSet counts = GetStrokeCounts(ids);
    for(const uint32_t count: counts)
        if(count >= query->GetStrokeMinimum() && count <= query->GetStrokeMaximum()) return true;
    return false;
}

bool IDSdatabase::IsSingleStrokeIdeograph(const Ideograph& ideograph) {
    if(IsCJKSingleStroke(ideograph.GetIdeo())) return true;

    auto hasOneStroke = [this](const Ideograph& value) {
        const auto cached = _strokeCountCache.find(value);
        if(cached != _strokeCountCache.end())
            return cached->second.size() == 1 && cached->second.find(1) != cached->second.end();

        if(_rawIDSDB.find(value) == _rawIDSDB.end()) return false;

        Ideograph            copy   = value;
        const StrokeCountSet counts = GetStrokeCounts(&copy);
        return counts.size() == 1 && counts.find(1) != counts.end();
    };

    // 带后缀的字形通常没有独立 IDS，继承无后缀基字形的笔画数。
    return hasOneStroke(ideograph) || (!ideograph.GetSuffix().empty() && hasOneStroke(ideograph.GetPured()));
}
std::unordered_set<std::string> IDSdatabase::SingleStrokeSignatures(const Ideograph& glyph) {
    const auto cached=_singleStrokeSignatures.find(glyph);
    if(cached!=_singleStrokeSignatures.end()) return cached->second;
    // 先登记空集防止自循环；只读取精确字形，不借用基字或其他后缀定义。
    _singleStrokeSignatures.emplace(glyph,std::unordered_set<std::string>{});
    std::unordered_set<std::string> result;
    const auto found=_rawIDSDB.find(glyph);
    if(found!=_rawIDSDB.end()) for(const auto& definition: found->second)
        if(IsStroke(definition.get())) {
            auto signatures=StrokeSignatures(AsStroke(definition.get()));
            result.insert(signatures.begin(),signatures.end());
        }
    _singleStrokeSignatures[glyph]=result;
    return result;
}

std::unordered_set<std::string> IDSdatabase::StrokeSignatures(Stroke* stroke) {
    if(GetStrokeCounts(stroke)!=StrokeCountSet{1} || !stroke->GetBreakPos().empty()) return {};
    std::unordered_set<std::string> signatures{""};
    for(const auto& token: stroke->GetStroke()) {
        std::unordered_set<std::string> parts;
        if(!token.stroke.empty() && static_cast<unsigned char>(token.stroke[0])<128) parts.insert(token.stroke);
        else if(IsCurveStrokeFragment(token.stroke)) {
            if(token.stroke==u8"◝") parts.insert("Qa");
            else if(token.stroke==u8"◞") parts.insert("Qb");
            else if(token.stroke==u8"◟") parts.insert("Qc");
            else parts.insert("Qd");
        }
        else {
            auto node=ParseIDSOwned(token.stroke);
            if(node && IsIdeograph(node.get())) parts=SingleStrokeSignatures(*AsIdeograph(node.get()));
        }
        if(parts.empty()) return {};
        std::unordered_set<std::string> next;
        for(const auto& prefix: signatures) for(const auto& part: parts) {
            if(next.size()>=64) return {}; // 无法完整展开时不能据此认同笔形。
            next.insert(prefix+part);
        }
        signatures=std::move(next);
    }
    return signatures;
}

std::vector<Ideograph> IDSdatabase::SingleStrokeAliases(const Ideograph& glyph) {
    const auto cached=_singleStrokeAliases.find(glyph);
    if(cached!=_singleStrokeAliases.end()) return cached->second;
    std::vector<Ideograph> result;
    const auto wanted=SingleStrokeSignatures(glyph);
    if(!wanted.empty()) for(const auto& entry: _rawIDSDB) {
        if(!std::any_of(entry.second.begin(),entry.second.end(),[](const IDSOwner& node){return IsStroke(node.get());})) continue;
        const auto signatures=SingleStrokeSignatures(entry.first);
        for(const auto& signature: signatures) if(wanted.count(signature)) { result.push_back(entry.first); break; }
    }
    _singleStrokeAliases.emplace(glyph,result);
    return result;
}

bool IDSdatabase::MatchSingleStrokeToken(const Stroke_Data& token, const Ideograph& query) {
    const std::string queryText = query.toString();
    // 负号只属于笔画序列标记；匹配单笔画时使用无符号 token。
    if(token.stroke == queryText) return true;
    const auto wantedSignatures=SingleStrokeSignatures(query);
    if(!token.stroke.empty() && static_cast<unsigned char>(token.stroke[0])<128 && wantedSignatures.count(token.stroke)) return true;
    IDSOwner tokenIDS = ParseIDSOwned(token.stroke);
    if(tokenIDS && IsIdeograph(tokenIDS.get())) {
        const auto signatures=SingleStrokeSignatures(*AsIdeograph(tokenIDS.get()));
        const auto wanted=SingleStrokeSignatures(query);
        for(const auto& signature: signatures) if(wanted.count(signature)) return true;
    }
    return tokenIDS != nullptr && IsIdeograph(tokenIDS.get()) &&
        IdeoEqual(*AsIdeograph(tokenIDS.get()), query, true);
}

bool IDSdatabase::MatchSingleStrokeSearchTerm(Stroke* stroke, const Ideograph& query) {
    if(stroke == nullptr) return false;
    const auto signatures=StrokeSignatures(stroke),wanted=SingleStrokeSignatures(query);
    for(const auto& signature: signatures) if(wanted.count(signature)) return true;
    if(!signatures.empty() || stroke->isBasicStroke()) return false;
    for(const Stroke_Data& token: stroke->GetStroke())
        if(MatchSingleStrokeToken(token, query)) return true;
    return false;
}

