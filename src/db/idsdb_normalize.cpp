#include "ids4c/idsdb.h"
#include "ids4c/idsconst.h"

#include <algorithm>
#include <stdexcept>
#include <tuple>

namespace {
using Equivalence=IDSNormalizeEquivalence;
constexpr auto Strict=Equivalence::Strict;
IDSOwnerList Logical(SearchExpression* source,const std::function<IDSOwnerList(IDS*)>& transform) {
    IDSOwnerList terms,exceptTerms;
    const auto mode=source->GetMode();
    for(const auto& term: source->GetTerms()) {
        auto choices=transform(term.get());
        if(choices.empty()) {
            if(mode==SEARCH_EXPRESSION_ANY || mode==SEARCH_EXPRESSION_EXCEPT) continue;
            return {};
        }
        if(mode==SEARCH_EXPRESSION_ANY || mode==SEARCH_EXPRESSION_EXCEPT || choices.size()==1)
            for(auto& choice: choices) terms.push_back(std::move(choice));
        else terms.push_back(IDSOwner(new SearchExpression(std::move(choices),SEARCH_EXPRESSION_ANY)));
    }
    for(const auto& term: source->GetExceptTerms()) {
        auto choices=transform(term.get());
        for(auto& choice: choices) exceptTerms.push_back(std::move(choice));
    }
    IDSOwnerList result;
    if(terms.empty() && mode==SEARCH_EXPRESSION_ANY) return result;
    if(terms.empty() && mode==SEARCH_EXPRESSION_EXCEPT)
        result.push_back(IDSOwner(new SearchParam(SPARAM_QUESTIONMARK)));
    else {
        IDSOwner node(new SearchExpression(std::move(terms),mode,std::move(exceptTerms)));
        node->SetUniqueSeparator(source->GetUniqueSeparator());
        node->SetAlternativeDefinition(source->IsAlternativeDefinition());
        result.push_back(std::move(node));
    }
    return result;
}
bool Operation(IDS* node) {
    if(!node || node->GetType()!=IDS_PATTERN) return false;
    const auto idc=static_cast<Pattern*>(node)->GetIDC();
    return idc==IDC_REPLACE || idc==IDC_SUBTRACT;
}
bool ContainsOperation(IDS* node) {
    if(Operation(node)) return true;
    if(node->GetType()==IDS_PATTERN)
        for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) if(ContainsOperation(child.get())) return true;
    return false;
}
bool ContainsLogical(IDS* node) {
    if(node->GetType()==IDS_SEARCH) return true;
    if(node->GetType()==IDS_PATTERN)
        for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) if(ContainsLogical(child.get())) return true;
    return false;
}
IDCtype Axis(IDCtype type) {
    if(type==IDC_LEFT_RIGHT || type==IDC_LEFT_MIDDLE_RIGHT || type==IDC_HORIZONAL_ARRANGE) return IDC_HORIZONAL_ARRANGE;
    if(type==IDC_ABOVE_BELOW || type==IDC_ABOVE_MIDDLE_BELOW || type==IDC_VERTICAL_ARRANGE) return IDC_VERTICAL_ARRANGE;
    return IDC_UNKNOWN;
}
IDSOwner PatternWith(Pattern* source,IDCtype type,const IDSOwnerList& children) {
    std::vector<IDS*> pointers;
    for(const auto& child: children) pointers.push_back(child.get());
    IDSOwner result(new Pattern(type,pointers,source->GetOverlapMatrices(),SIZE_MAX,
        source->GetOptionalInt(),source->GetHVOriginRanges()));
    result->SetUniqueSeparator(source->GetUniqueSeparator());
    result->SetAlternativeDefinition(source->IsAlternativeDefinition());
    return result;
}
IDSOwner Canonical(IDS* node,Equivalence level) {
    if(Operation(node)) return node->Clone();
    if(node->GetType()==IDS_SEARCH) {
        auto result=Logical(static_cast<SearchExpression*>(node),[&](IDS* child) {
            IDSOwnerList out; out.push_back(Canonical(child,level)); return out;
        });
        return std::move(result.front());
    }
    if(node->GetType()==IDS_IDEOGRAPH && level>=Equivalence::IgnoreSuffix) {
        const auto* glyph=static_cast<Ideograph*>(node);
        IDSOwner result(glyph->inUnicode() ? new Ideograph(glyph->GetIdeo(),level>=Equivalence::IgnoreIVS ? 0 : glyph->GetVS()) : new Ideograph(glyph->GetAbstractName()));
        return result;
    }
    if(node->GetType()!=IDS_PATTERN) {
        auto result=node->Clone();
        if(level>=Equivalence::IgnoreUnique) result->SetUniqueSeparator("");
        return result;
    }
    auto* source=static_cast<Pattern*>(node);
    const auto axis=Axis(source->GetIDC());
    const auto type=axis==IDC_UNKNOWN ? source->GetIDC() : axis;
    IDSOwnerList children;
    for(const auto& child: source->GetpIDSRef()) {
        auto normalized=Canonical(child.get(),level);
        if(axis!=IDC_UNKNOWN && (level>=Equivalence::IgnoreUnique || source->GetHVOriginRanges().empty()) && normalized->GetType()==IDS_PATTERN &&
            normalized->GetUniqueSeparator().empty() &&
            static_cast<Pattern*>(normalized.get())->GetIDC()==axis &&
            static_cast<Pattern*>(normalized.get())->GetHVOriginRanges().empty()) {
            for(const auto& nested: static_cast<Pattern*>(normalized.get())->GetpIDSRef()) children.push_back(nested->Clone());
        } else children.push_back(std::move(normalized));
    }
    auto result=PatternWith(source,type,children);
    if(level>=Equivalence::IgnoreUnique) {
        result->SetUniqueSeparator("");
        static_cast<Pattern*>(result.get())->SetHVOriginRanges({});
    }
    return result;
}
std::string Key(IDS* node,Equivalence level) {
    auto canonical=Canonical(node,level);
    std::string key=canonical->toString();
    std::function<void(IDS*)> metadata=[&](IDS* value) {
        const auto& separator=value->GetUniqueSeparator();
        key+=":"+std::to_string(separator.size())+":"+separator;
        if(value->GetType()==IDS_PATTERN)
            for(const auto& child: static_cast<Pattern*>(value)->GetpIDSRef()) metadata(child.get());
        if(value->GetType()==IDS_SEARCH) {
            auto* search=static_cast<SearchExpression*>(value);
            for(const auto& child: search->GetTerms()) metadata(child.get());
            for(const auto& child: search->GetExceptTerms()) metadata(child.get());
        }
    };
    metadata(canonical.get());
    return key;
}
std::pair<size_t,size_t> Cost(IDS* node) {
    size_t count=1,depth=1;
    if(node->GetType()==IDS_PATTERN)
        for(const auto& child: static_cast<Pattern*>(node)->GetpIDSRef()) {
            const auto cost=Cost(child.get()); count+=cost.first; depth=std::max(depth,cost.second+1);
        }
    return {count,depth};
}
void Rank(IDSOwnerList& nodes,size_t limit,bool& complete) {
    std::sort(nodes.begin(),nodes.end(),[](const IDSOwner& a,const IDSOwner& b) {
        const auto ac=Cost(a.get()),bc=Cost(b.get());
        if(ac==bc && (a->GetType()==IDS_IDEOGRAPH)!=(b->GetType()==IDS_IDEOGRAPH)) return a->GetType()==IDS_IDEOGRAPH;
        return ac!=bc ? ac<bc : Key(a.get(),Strict)<Key(b.get(),Strict);
    });
    std::unordered_set<std::string> seen;
    nodes.erase(std::remove_if(nodes.begin(),nodes.end(),[&](const IDSOwner& node) {
        return !seen.insert(Key(node.get(),Strict)).second;
    }),nodes.end());
    if(nodes.size()>limit) { nodes.resize(limit); complete=false; }
}
IDSOwner Standard(IDS* node) {
    if(Operation(node)) return node->Clone();
    if(node->GetType()==IDS_SEARCH) {
        auto result=Logical(static_cast<SearchExpression*>(node),[&](IDS* child) {
            IDSOwnerList out; out.push_back(Standard(child)); return out;
        });
        return std::move(result.front());
    }
    if(node->GetType()!=IDS_PATTERN) return node->Clone();
    auto* source=static_cast<Pattern*>(node);
    IDSOwnerList children;
    for(const auto& child: source->GetpIDSRef()) children.push_back(Standard(child.get()));
    const auto axis=Axis(source->GetIDC());
    if(axis==IDC_UNKNOWN) return PatternWith(source,source->GetIDC(),children);
    if(!source->GetHVOriginRanges().empty())
        throw std::invalid_argument("Standard output cannot discard unresolved HV origin annotations; use output_hv_extracted=True.");
    if(children.size()==1) {
        auto result=children.front()->Clone();
        if(!source->GetUniqueSeparator().empty()) result->SetUniqueSeparator(source->GetUniqueSeparator());
        return result;
    }
    const auto binary=axis==IDC_HORIZONAL_ARRANGE ? IDC_LEFT_RIGHT : IDC_ABOVE_BELOW;
    const auto ternary=axis==IDC_HORIZONAL_ARRANGE ? IDC_LEFT_MIDDLE_RIGHT : IDC_ABOVE_MIDDLE_BELOW;
    // 固定右结合分组，三段优先，避免每次输出选择不同的同轴树。
    while(children.size()>3) {
        IDSOwnerList tail;
        for(size_t i=children.size()-3;i<children.size();++i) tail.push_back(children[i]->Clone());
        auto group=PatternWith(source,ternary,tail);
        group->SetUniqueSeparator("");
        children.resize(children.size()-3); children.push_back(std::move(group));
    }
    return PatternWith(source,children.size()==2 ? binary : ternary,children);
}

// 定向规则先生成带一个内部占位符的视图，再对完整输入做精确反向识别。
// 不调用模糊匹配器，也不复用其跨查询变量状态。
bool MatchTemplate(IDS* input,IDS* shape,Equivalence level,IDSOwner& binding) {
    if(shape->GetType()==IDS_VARIABLE) {
        if(binding) return Key(binding.get(),level)==Key(input,level);
        binding=input->Clone(); return true;
    }
    if(input->GetType()!=IDS_PATTERN || shape->GetType()!=IDS_PATTERN)
        return Key(input,level)==Key(shape,level);
    auto* actual=static_cast<Pattern*>(input);
    auto* wanted=static_cast<Pattern*>(shape);
    if(actual->GetIDC()!=wanted->GetIDC() || actual->GetOptionalInt()!=wanted->GetOptionalInt() ||
        (level==Strict && actual->GetUniqueSeparator()!=wanted->GetUniqueSeparator()) ||
        actual->GetOverlapMatrices()!=wanted->GetOverlapMatrices()) return false;
    const auto& ao=actual->GetHVOriginRanges(); const auto& wo=wanted->GetHVOriginRanges();
    if(level==Strict && ao.size()!=wo.size()) return false;
    for(size_t i=0;level==Strict && i<ao.size();++i)
        if(ao[i].glyph!=wo[i].glyph || ao[i].first!=wo[i].first || ao[i].last!=wo[i].last) return false;
    const auto& a=actual->GetpIDSRef(); const auto& w=wanted->GetpIDSRef();
    std::function<bool(size_t,size_t)> align=[&](size_t i,size_t j) {
        if(i==a.size() || j==w.size()) return i==a.size() && j==w.size();
        if(w[j]->GetType()==IDS_VARIABLE && Axis(actual->GetIDC())!=IDC_UNKNOWN) {
            for(size_t end=i+1;end<=a.size();++end) {
                IDSOwnerList segment;
                for(size_t k=i;k<end;++k) segment.push_back(a[k]->Clone());
                auto unit=end==i+1 ? a[i]->Clone() : PatternWith(actual,actual->GetIDC(),segment);
                auto saved=binding ? binding->Clone() : IDSOwner();
                if(MatchTemplate(unit.get(),w[j].get(),level,binding) && align(end,j+1)) return true;
                binding=std::move(saved);
            }
            return false;
        }
        return MatchTemplate(a[i].get(),w[j].get(),level,binding) && align(i+1,j+1);
    };
    return align(0,0);
}
} // namespace

IDSNormalizeResult IDSdatabase::NormalizeIDS(IDS* ids,const IDSNormalizeOptions& options) {
    if(!ids || options.maxResults==0 || options.maxResults>4096)
        throw std::invalid_argument("Normalization requires an IDS and max_results in [1,4096].");
    IDSNormalizeResult result;
    const size_t workLimit=std::max<size_t>(128,options.maxResults);
    // 先逐分支计算运算；无结果的运算节点保持原式，避免被后续部件合并吞掉。
    std::function<IDSOwnerList(IDS*,size_t)> evaluate=[&](IDS* node,size_t depth) {
        IDSOwnerList out;
        if(node->GetType()==IDS_SEARCH && depth<=128)
            return Logical(static_cast<SearchExpression*>(node),[&](IDS* child){return evaluate(child,depth+1);});
        if(node->GetType()!=IDS_PATTERN || depth>128) {
            if(depth>128) result.complete=false;
            out.push_back(node->Clone()); return out;
        }
        auto* pattern=static_cast<Pattern*>(node);
        std::vector<IDSOwnerList> combinations(1);
        for(const auto& child: pattern->GetpIDSRef()) {
            auto choices=evaluate(child.get(),depth+1);
            std::vector<IDSOwnerList> next;
            for(const auto& prefix: combinations) for(const auto& choice: choices) {
                if(next.size()>=workLimit) { result.complete=false; break; }
                IDSOwnerList joined;
                for(const auto& item: prefix) joined.push_back(item->Clone());
                joined.push_back(choice->Clone()); next.push_back(std::move(joined));
            }
            combinations=std::move(next);
        }
        for(const auto& children: combinations) {
            auto candidate=pattern->Clone();
            auto* tree=static_cast<Pattern*>(candidate.get());
            tree->GetpIDSRef().clear();
            for(const auto& child: children) tree->GetpIDSRef().push_back(child->Clone());
            IDSOwnerList computed;
            if(tree->GetIDC()==IDC_SUBTRACT) computed=BuildSubtractQueries(tree);
            else if(tree->GetIDC()==IDC_REPLACE) computed=BuildReplaceQueries(tree);
            if(computed.empty()) {
                if(!Operation(node) || options.unresolvedOperation==IDSUnresolvedOperation::Keep)
                    out.push_back(std::move(candidate));
            }
            else for(auto& item: computed) out.push_back(std::move(item));
        }
        Rank(out,workLimit,result.complete);
        return out;
    };
    auto evaluated=evaluate(ids,0);
    if(evaluated.empty()) return result;
    struct Rewrite { IDSOwner shape, enclosure; };
    std::vector<Rewrite> rewrites;
    std::unordered_set<std::string> seenTemplates;
    IDSqueryOptions viewOptions;
    ComponentViewScope viewScope(*this,viewOptions);
    const bool oldBuilding=_buildingPreparedViews;
    _buildingPreparedViews=true;
    struct RestoreBuilding { bool& flag; bool old; ~RestoreBuilding(){flag=old;} } restore{_buildingPreparedViews,oldBuilding};
    for(const auto& glyph: _rawIDSDB) for(const auto& definition: glyph.second) {
        if(definition->GetType()!=IDS_PATTERN) continue;
        auto* pattern=static_cast<Pattern*>(definition.get());
        const auto idc=pattern->GetIDC();
        if(Axis(idc)!=IDC_UNKNOWN || pattern->GetpIDSRef().size()!=2 || pattern->GetOptionalInt()!=0 ||
            !pattern->GetUniqueSeparator().empty()) continue;
        if(idc!=IDC_OVERLAY && idc!=IDC_SURROUND_FULL && idc!=IDC_SURROUND_ABOVE && idc!=IDC_SURROUND_BELOW &&
            idc!=IDC_SURROUND_LEFT && idc!=IDC_SURROUND_RIGHT && idc!=IDC_SURROUND_UPPERLEFT &&
            idc!=IDC_SURROUND_UPPERRIGHT && idc!=IDC_SURROUND_LOWERLEFT && idc!=IDC_SURROUND_LOWERRIGHT) continue;
        auto enclosure=definition->Clone();
        static_cast<Pattern*>(enclosure.get())->GetpIDSRef()[1]=ParseIDSOwned("<var=_normalize_hole>");
        if(!seenTemplates.insert(Key(enclosure.get(),Strict)).second) continue;
        for(auto axis: {IDC_HORIZONAL_ARRANGE,IDC_VERTICAL_ARRANGE}) {
            const auto collect=[&](Pattern* view,const std::vector<EnclosurePathMapping>&) {
                if(rewrites.size()>=65536) { result.complete=false; return true; }
                rewrites.push_back({Canonical(view,Strict),enclosure->Clone()});
                return false;
            };
            GenerateComponentLayouts(QueryLayoutKind::Structure,enclosure.get(),axis,true,"root",collect);
        }
    }
    std::unordered_map<std::string,std::vector<Ideograph>> index;
    // 两种精确表示均可反查；另类定义始终包含，不依赖 GUI 的匹配配置。
    for(const auto* storage: {&_rawIDSDB,&_idsDB})
        for(const auto& glyph: *storage) for(size_t ordinal=0;ordinal<glyph.second.size();++ordinal) {
            IDS* definition=glyph.second[ordinal].get();
            IDSOwner annotated;
            if(storage==&_rawIDSDB) {
                const auto prefixes=_rawIDSUniqueSeparators.find(glyph.first);
                if(prefixes!=_rawIDSUniqueSeparators.end() && ordinal<prefixes->second.size() &&
                    !prefixes->second[ordinal].empty()) {
                    annotated=definition->Clone();
                    annotated->SetUniqueSeparator(prefixes->second[ordinal]);
                    definition=annotated.get();
                }
            }
            const auto key=Key(definition,options.equivalence);
            auto& choices=index[key];
            if(std::find(choices.begin(),choices.end(),glyph.first)==choices.end()) choices.push_back(glyph.first);
        }
    const auto fold=[&](IDS* node,IDSOwnerList& out) {
        if(ContainsQueryOnlyOperator(node)) return;
        std::vector<std::string> pending{Key(node,options.equivalence)};
        std::unordered_set<std::string> visitedKeys, visitedGlyphs;
        for(size_t i=0;i<pending.size();++i) {
            if(!visitedKeys.insert(pending[i]).second) continue;
            const auto found=index.find(pending[i]);
            if(found==index.end()) continue;
            for(const auto& glyph: found->second) {
                if(!visitedGlyphs.insert(glyph.toString()).second) continue;
                IDSOwner alias(new Ideograph(glyph));
                pending.push_back(Key(alias.get(),options.equivalence));
                out.push_back(std::move(alias));
            }
        }
    };
    std::function<IDSOwnerList(IDS*,bool,size_t)> normalize=[&](IDS* node,bool root,size_t depth) {
        IDSOwnerList out;
        if(depth>128) { result.complete=false; out.push_back(node->Clone()); return out; }
        if(node->GetType()==IDS_SEARCH)
            return Logical(static_cast<SearchExpression*>(node),[&](IDS* child) {
                auto choices=normalize(child,true,depth+1);
                if(child->GetType()==IDS_PATTERN && !ContainsOperation(child) && !ContainsLogical(child)) {
                    bool truncated=false;
                    auto views=HVExtractOwned(child,true,false,workLimit,&truncated);
                    if(truncated) result.complete=false;
                    for(const auto& view: views) {
                        if(Key(view.get(),Strict)==Key(child,Strict)) continue;
                        auto extra=normalize(view.get(),true,depth+1);
                        for(auto& item: extra) choices.push_back(std::move(item));
                    }
                }
                Rank(choices,workLimit,result.complete);
                return choices;
            });
        if(node->GetType()!=IDS_PATTERN) {
            out.push_back(node->Clone());
            if((node->GetType()==IDS_STROKE || node->GetType()==IDS_IDEOGRAPH) && (!root || options.findRoot)) fold(node,out);
            Rank(out,workLimit,result.complete);
            return out;
        }
        auto* pattern=static_cast<Pattern*>(node);
        if(Operation(node)) { out.push_back(node->Clone()); return out; }
        std::vector<IDSOwnerList> combinations(1);
        for(const auto& child: pattern->GetpIDSRef()) {
            auto choices=normalize(child.get(),false,depth+1);
            std::vector<IDSOwnerList> next;
            for(const auto& prefix: combinations) for(const auto& choice: choices) {
                if(next.size()==workLimit) { result.complete=false; break; }
                IDSOwnerList combined;
                for(const auto& item: prefix) combined.push_back(item->Clone());
                combined.push_back(choice->Clone()); next.push_back(std::move(combined));
            }
            combinations=std::move(next);
        }
        for(const auto& children: combinations) {
            IDSOwnerList branchOut;
            auto assembled=PatternWith(pattern,pattern->GetIDC(),children);
            if(!root || options.findRoot) fold(assembled.get(),branchOut);
            auto flat=Canonical(assembled.get(),Strict);
            for(const auto& rewrite: rewrites) {
                IDSOwner binding;
                if(!MatchTemplate(flat.get(),rewrite.shape.get(),options.equivalence,binding) || !binding) continue;
                auto rewritten=rewrite.enclosure->Clone();
                auto childChoices=normalize(binding.get(),false,depth+1);
                for(const auto& child: childChoices) {
                    auto candidate=rewritten->Clone();
                    static_cast<Pattern*>(candidate.get())->GetpIDSRef()[1]=child->Clone();
                    if(!root || options.findRoot) fold(candidate.get(),branchOut);
                    branchOut.push_back(std::move(candidate));
                }
            }
            auto* sequence=static_cast<Pattern*>(flat.get());
            const auto axis=Axis(sequence->GetIDC());
            if(axis!=IDC_UNKNOWN && sequence->GetHVOriginRanges().empty() && sequence->GetpIDSRef().size()<=256) {
                const auto& parts=sequence->GetpIDSRef();
                std::vector<IDSOwnerList> suffix(parts.size()+1);
                suffix.back().push_back(IDSOwner(new Pattern(axis,{})));
                for(size_t begin=parts.size();begin-->0;) {
                    for(size_t end=begin+1;end<=parts.size();++end) {
                        IDSOwnerList segment;
                        for(size_t i=begin;i<end;++i) segment.push_back(parts[i]->Clone());
                        IDSOwnerList units;
                        if(end==begin+1) units.push_back(parts[begin]->Clone());
                        else if(!root || options.findRoot || begin!=0 || end!=parts.size()) {
                            auto group=PatternWith(sequence,axis,segment); group->SetUniqueSeparator(""); fold(group.get(),units);
                        }
                        for(const auto& unit: units) for(const auto& tail: suffix[end]) {
                            IDSOwnerList joined; joined.push_back(unit->Clone());
                            for(const auto& item: static_cast<Pattern*>(tail.get())->GetpIDSRef()) joined.push_back(item->Clone());
                            suffix[begin].push_back(PatternWith(sequence,axis,joined));
                        }
                    }
                    Rank(suffix[begin],workLimit,result.complete);
                }
                for(auto& candidate: suffix.front()) branchOut.push_back(std::move(candidate));
            } else {
                if(sequence->GetpIDSRef().size()>256) result.complete=false;
                branchOut.push_back(std::move(flat));
            }
            // 各替换分支分别取最简；一个分支能合成单字，不应吞掉其他分支。
            Rank(branchOut,workLimit,result.complete);
            if(!branchOut.empty()) {
                const auto best=Cost(branchOut.front().get());
                for(auto& candidate: branchOut)
                    if(Cost(candidate.get())==best) out.push_back(std::move(candidate));
            }
        }
        Rank(out,workLimit,result.complete);
        return out;
    };
    for(const auto& branch: evaluated) {
        auto canonical=Canonical(branch.get(),Strict);
        auto initial=normalize(canonical.get(),true,0);
        for(auto& candidate: initial) result.candidates.push_back(std::move(candidate));
        if(ContainsOperation(branch.get()) || ContainsLogical(branch.get())) continue;
        bool expandedTruncated=false;
        auto expanded=HVExtractOwned(branch.get(),true,false,workLimit,&expandedTruncated);
        if(expandedTruncated) result.complete=false;
        for(const auto& view: expanded) {
            if(Key(view.get(),Strict)==Key(canonical.get(),Strict)) continue;
            auto candidates=normalize(view.get(),true,0);
            for(auto& candidate: candidates) result.candidates.push_back(std::move(candidate));
        }
    }
    if(!options.outputHVExtracted) {
        IDSOwnerList ordinary;
        std::vector<std::pair<size_t,size_t>> omitted;
        for(auto& candidate: result.candidates) {
            try { ordinary.push_back(Standard(candidate.get())); }
            catch(const std::invalid_argument&) { omitted.push_back(Cost(candidate.get())); }
        }
        if(ordinary.empty() && !result.candidates.empty()) throw std::invalid_argument("No lossless ordinary IDC output; use output_hv_extracted=True.");
        if(ordinary.empty()) { result.candidates.clear(); return result; }
        auto best=Cost(ordinary.front().get());
        for(const auto& candidate: ordinary) best=std::min(best,Cost(candidate.get()));
        // 转换只会增加 HV 的结构节点；严格更长的不可输出候选不影响最优结果。
        for(const auto& lowerBound: omitted) if(lowerBound<=best) result.complete=false;
        result.candidates=std::move(ordinary);
    }
    Rank(result.candidates,workLimit,result.complete);
    if(result.candidates.size()>options.maxResults) result.candidates.resize(options.maxResults);
    return result;
}
