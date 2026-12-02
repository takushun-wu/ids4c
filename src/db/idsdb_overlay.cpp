#include "ids4c/idsconst.h"
#include "ids4c/idsdb.h"

#include <algorithm>
#include <map>

namespace {
Pattern* PatternOf(IDS* node) {
    return node != nullptr && node->GetType() == IDS_PATTERN ? static_cast<Pattern*>(node) : nullptr;
}
bool Vertical(IDS* node) {
    Pattern* pattern = PatternOf(node);
    return pattern != nullptr && pattern->GetOptionalInt() == 0 &&
        (pattern->GetIDC() == IDC_ABOVE_BELOW || pattern->GetIDC() == IDC_ABOVE_MIDDLE_BELOW ||
            pattern->GetIDC() == IDC_VERTICAL_ARRANGE);
}
bool Code(IDS* node, const char* glyph, bool exact = false) {
    if(node == nullptr || node->GetType() != IDS_IDEOGRAPH) return false;
    const Ideograph& actual = *static_cast<Ideograph*>(node);
    const Ideograph wanted(glyph);
    return exact ? actual == wanted : actual.inUnicode() && actual.GetIdeo() == wanted.GetIdeo();
}
std::vector<IDS*> Borrow(const IDSOwnerList& nodes) {
    std::vector<IDS*> result;
    for(const auto& node: nodes) result.push_back(node.get());
    return result;
}
std::string Child(const std::string& path, size_t index) {
    return path + "/child[" + std::to_string(index) + "]";
}
bool CurvedStroke(IDS* node) {
    if(node->GetType() == IDS_STROKE) {
        const std::string text = node->toString();
        for(const auto* curve: {u8"◜", u8"◝", u8"◟", u8"◞"})
            if(text.find(curve) != std::string::npos) return true;
    }
    if(Pattern* pattern = PatternOf(node))
        for(const auto& child: pattern->GetpIDSRef())
            if(CurvedStroke(child.get())) return true;
    return false;
}
} // namespace

bool IDSdatabase::VisitOverlayLayouts(Pattern* overlay, const std::string& sourcePath,
    const EnclosureViewVisitor& visitor, IDS* wrapperIdentity) {
    // 交叠生成器的活跃指针保护参与回调匹配；首版计划对此保留原执行上下文。
    if(_compilingQueryPlan) _queryPlanIncomplete = true;
    // 矩阵投影和曲线的 r/l 语义尚未验证，不能用普通上下视图绕过严格限定。
    if(_constrainOverlapForMatch || _ignoreOverlayStructureForMatch || overlay->GetIDC() != IDC_OVERLAY ||
        overlay->GetpIDSRef().size() != 2 || !overlay->GetHVOriginRanges().empty() ||
        !overlay->GetUniqueSeparator().empty()) return false;
    if(_overlayLayoutStack.size() >= 64 || !_overlayLayoutStack.insert(overlay).second) {
        InvalidateComponentViewRecording();
        return false;
    }
    _overlayLayoutSources.emplace(overlay,sourcePath);
    struct ActiveOverlay {
        std::unordered_set<const Pattern*>& stack;
        std::unordered_map<const Pattern*,std::string>& sources;
        const Pattern* node;
        ~ActiveOverlay() { sources.erase(node); stack.erase(node); }
    } activeOverlay{_overlayLayoutStack,_overlayLayoutSources,overlay};
    IDS* wrapper = overlay->GetpIDSRef()[0].get();
    IDS* identity = wrapperIdentity ? wrapperIdentity : wrapper;
    IDS* content = overlay->GetpIDSRef()[1].get();
    const std::string contentPath = Child(sourcePath, 1);
    if(CurvedStroke(content)) {
        // 仅承认工的 r/r/l/l 曲线形式；矩阵和曲线原样留在中间交叠，不套普通投影规则。
        if(!HasEnclosureUnitCode(identity,0x5DE5U) || content->toString() != u8"#(◝◞-◜-◟)" ||
            overlay->toString().rfind(u8"⿻[r,r,l,l]",0) != 0) return false;
        const auto definitions = PatternOf(wrapper) ? std::vector<IDS*>{wrapper}
            : wrapper->GetType() == IDS_IDEOGRAPH ? FindIDS(*static_cast<Ideograph*>(wrapper)) : std::vector<IDS*>{};
        for(size_t i = 0; i < definitions.size(); ++i) {
            Pattern* frame = PatternOf(definitions[i]);
            if(!Vertical(frame) || frame->GetpIDSRef().size() != 3 ||
                !Code(frame->GetpIDSRef()[0].get(),u8"一",true) ||
                !Code(frame->GetpIDSRef()[1].get(),u8"丨",true) ||
                !Code(frame->GetpIDSRef()[2].get(),u8"一",true)) continue;
            bool valid = true;
            for(const auto& origin: frame->GetHVOriginRanges())
                if(origin.last != origin.first+1 || origin.first >= 3 ||
                    origin.glyph != frame->GetpIDSRef()[origin.first]->toString()) valid = false;
            if(!valid) continue;
            std::string base = Child(sourcePath,0);
            if(wrapper->GetType() == IDS_IDEOGRAPH) base += ".ids["+std::to_string(i)+"]";
            Pattern middle(IDC_OVERLAY,{frame->GetpIDSRef()[1].get(),content},overlay->GetOverlapMatrices());
            Pattern view(IDC_VERTICAL_ARRANGE,{frame->GetpIDSRef()[0].get(),&middle,frame->GetpIDSRef()[2].get()});
            std::vector<EnclosurePathMapping> mapping = {
                {Child("root",0),{Child(base,0)}},
                {Child(Child("root",1),0),{Child(base,1)}},
                {Child(Child("root",1),1),{contentPath}},
                {Child("root",1),{Child(base,1),contentPath}},
                {Child("root",2),{Child(base,2)}}};
            if(visitor(&view,mapping)) return true;
        }
        return false;
    }
    constexpr size_t maximum = 64;
    struct Source {
        std::vector<IDS*> atoms;
        std::vector<std::string> paths;
        std::vector<HVOriginRange> origins;
    };
    struct Layout {
        IDSOwnerList children;
        std::vector<HVOriginRange> origins;
        std::vector<EnclosurePathMapping> mapping;
        bool changed = false;
    };
    // 显式 HV 和命名部件共用同轴展开；每个 Source 都来自一个完整定义组合。
    IdeographSet active;
    std::function<std::vector<Source>(IDS*, const std::string&)> flatten;
    flatten = [&](IDS* node, const std::string& path) -> std::vector<Source> {
        if(node->GetType() == IDS_IDEOGRAPH) {
            const Ideograph glyph = *static_cast<Ideograph*>(node);
            std::vector<Source> expanded;
            if(active.insert(glyph).second) {
                const auto definitions = FindIDS(glyph);
                for(size_t i = 0; i < definitions.size() && expanded.size() < maximum; ++i) {
                    if(!Vertical(definitions[i])) continue;
                    auto choices = flatten(definitions[i], path + ".ids[" + std::to_string(i) + "]");
                    for(auto& choice: choices) {
                        if(IsHVAmbiguousOrigin(glyph))
                            choice.origins.push_back({glyph.toString(), 0, choice.atoms.size()});
                        expanded.push_back(std::move(choice));
                        if(expanded.size() == maximum) { InvalidateComponentViewRecording(); break; }
                    }
                }
                active.erase(glyph);
            } else InvalidateComponentViewRecording();
            if(!expanded.empty()) return expanded;
        }
        if(!Vertical(node)) return {{{node}, {path}, {}}};
        Pattern* pattern = PatternOf(node);
        if(!node->GetUniqueSeparator().empty()) return {};
        std::vector<Source> states(1);
        std::vector<std::vector<size_t>> offsets(1, std::vector<size_t>{0});
        for(size_t index = 0; index < pattern->GetpIDSRef().size(); ++index) {
            auto choices = flatten(pattern->GetpIDSRef()[index].get(), Child(path, index));
            std::vector<Source> next;
            std::vector<std::vector<size_t>> nextOffsets;
            for(size_t i = 0; i < states.size() && next.size() < maximum; ++i)
                for(const auto& choice: choices) {
                    Source combined = states[i];
                    const size_t offset = combined.atoms.size();
                    combined.atoms.insert(combined.atoms.end(), choice.atoms.begin(), choice.atoms.end());
                    combined.paths.insert(combined.paths.end(), choice.paths.begin(), choice.paths.end());
                    for(auto origin: choice.origins) {
                        origin.first += offset;
                        origin.last += offset;
                        combined.origins.push_back(std::move(origin));
                    }
                    auto boundaries = offsets[i];
                    boundaries.push_back(combined.atoms.size());
                    next.push_back(std::move(combined));
                    nextOffsets.push_back(std::move(boundaries));
                    if(next.size() == maximum) { InvalidateComponentViewRecording(); break; }
                }
            states = std::move(next);
            offsets = std::move(nextOffsets);
        }
        for(size_t i = 0; i < states.size(); ++i)
            for(auto origin: pattern->GetHVOriginRanges()) {
                if(origin.first >= origin.last || origin.last >= offsets[i].size()) continue;
                origin.first = offsets[i][origin.first];
                origin.last = offsets[i][origin.last];
                states[i].origins.push_back(std::move(origin));
            }
        return states;
    };

    const std::string virtualBase = "__overlay_operand__";
    const auto visitVertical = [&](Pattern* inner, const std::string& base,
                                   const std::vector<EnclosurePathMapping>* innerMapping) {
        for(const Source& source: flatten(inner, base)) {
            const size_t count = source.atoms.size();
            if(count < 2) continue;
            // 来源表示部件身份，并非一律禁止几何切分。只有无唯一化前缀的原式
            // 明确给出同轴、相同子项的拆分时，才允许越过该来源范围（例如土=⿱十一）。
            std::vector<bool> splittable;
            for(const auto& origin: source.origins) {
                bool allowed = false;
                const Ideograph glyph(origin.glyph);
                const auto raw = _rawIDSDB.find(glyph);
                const auto separators = _rawIDSUniqueSeparators.find(glyph);
                if(origin.first < origin.last && origin.last <= count && raw != _rawIDSDB.end())
                    for(size_t i = 0; i < raw->second.size(); ++i) {
                        Pattern* original = PatternOf(raw->second[i].get());
                        if(!Vertical(original) || !original->GetUniqueSeparator().empty() ||
                            !original->GetHVOriginRanges().empty() ||
                            original->GetpIDSRef().size() != origin.last-origin.first ||
                            (separators != _rawIDSUniqueSeparators.end() && i < separators->second.size() &&
                                !separators->second[i].empty())) continue;
                        bool equal = true;
                        for(size_t j = 0; j < original->GetpIDSRef().size(); ++j)
                            if(!IDSequal(original->GetpIDSRef()[j].get(),source.atoms[origin.first+j])) {
                                equal = false;
                                break;
                            }
                        if(equal) { allowed = true; break; }
                    }
                splittable.push_back(allowed);
            }
            const auto boundary = [&](size_t split) {
                for(size_t i = 0; i < source.origins.size(); ++i) {
                    const auto& origin = source.origins[i];
                    if(origin.first < split && split < origin.last && !splittable[i]) return false;
                }
                return true;
            };
            const auto origins = [&](size_t first, size_t last) {
                std::vector<HVOriginRange> result;
                for(auto origin: source.origins)
                    if(first <= origin.first && origin.last <= last) {
                        origin.first -= first;
                        origin.last -= first;
                        result.push_back(std::move(origin));
                    }
                return result;
            };
            const auto group = [&](size_t first, size_t last) -> IDSOwner {
                auto ranges = origins(first, last);
                if(last-first == 1) {
                    const bool foreign = std::any_of(ranges.begin(), ranges.end(), [&](const HVOriginRange& o) {
                        return o.glyph != source.atoms[first]->toString();
                    });
                    if(!foreign) return source.atoms[first]->Clone();
                }
                return IDSOwner(new Pattern(IDC_VERTICAL_ARRANGE,
                    std::vector<IDS*>(source.atoms.begin()+first, source.atoms.begin()+last), SIZE_MAX, nullptr, {}, 0,
                    std::move(ranges)));
            };
            const auto horizontal = [&](size_t first, size_t last, bool two) {
                if(last-first == 1)
                    return Code(source.atoms[first], u8"一") || Code(source.atoms[first], u8"㇀") ||
                        (two && Code(source.atoms[first], u8"二"));
                return two && last-first == 2 && Code(source.atoms[first], u8"一") && Code(source.atoms[first+1], u8"一");
            };
            const auto middle = [&](size_t first, size_t last) {
                if(last-first != 1) return false;
                IDS* node = source.atoms[first];
                for(const auto* glyph: {u8"丨",u8"㇚",u8"⺊",u8"十",u8"𰀁",u8"屮",u8"了"})
                    if(Code(node, glyph)) return true;
                Pattern* p = PatternOf(node);
                return p && (p->GetIDC() == IDC_LEFT_RIGHT || p->GetIDC() == IDC_HORIZONAL_ARRANGE) &&
                    p->GetpIDSRef().size() == 2 && p->GetHVOriginRanges().empty() &&
                    p->GetpIDSRef()[0]->toString() == u8"#(丨-一𠃑)" &&
                    p->GetpIDSRef()[1]->toString() == u8"#(𠃑-一丨)";
            };
            const auto addAtoms = [&](Layout& layout, size_t first, size_t last) {
                const size_t offset = layout.children.size();
                for(size_t i = first; i < last; ++i) {
                    layout.mapping.push_back({Child("root", layout.children.size()), {source.paths[i]}});
                    layout.children.push_back(source.atoms[i]->Clone());
                }
                for(auto origin: origins(first, last)) {
                    origin.first += offset;
                    origin.last += offset;
                    layout.origins.push_back(std::move(origin));
                }
            };
            const auto append = [&](Layout& target, const Layout& part) {
                const size_t offset = target.children.size();
                for(const auto& child: part.children) target.children.push_back(child->Clone());
                for(auto origin: part.origins) {
                    origin.first += offset;
                    origin.last += offset;
                    target.origins.push_back(std::move(origin));
                }
                for(auto entry: part.mapping) {
                    const size_t close = entry.from.find(']');
                    const size_t index = static_cast<size_t>(std::stoul(entry.from.substr(11, close-11)));
                    entry.from = Child("root", offset+index) + entry.from.substr(close+1);
                    target.mapping.push_back(std::move(entry));
                }
            };
            using Choice = std::shared_ptr<Layout>;
            std::map<std::pair<size_t,size_t>, std::vector<Choice>> memo;
            std::function<const std::vector<Choice>&(size_t,size_t)> build;
            build = [&](size_t first, size_t last) -> const std::vector<Choice>& {
                const auto key = std::make_pair(first,last);
                auto found = memo.find(key);
                if(found != memo.end()) return found->second;
                auto& result = memo[key];
                const auto terminal = [&]() {
                    auto layout = std::make_shared<Layout>();
                    IDSOwner unit = group(first,last);
                    const bool grouped = PatternOf(unit.get()) && Vertical(unit.get());
                    layout->children.emplace_back(new Pattern(IDC_OVERLAY, {unit.get(),content}, overlay->GetOverlapMatrices()));
                    std::vector<std::string> all;
                    for(size_t i = first; i < last; ++i) {
                        all.push_back(source.paths[i]);
                        if(grouped) layout->mapping.push_back({Child(Child(Child("root",0),0),i-first), {source.paths[i]}});
                    }
                    layout->mapping.push_back({Child(Child("root",0),0), all});
                    layout->mapping.push_back({Child(Child("root",0),1), {contentPath}});
                    all.push_back(contentPath);
                    layout->mapping.push_back({Child("root",0), std::move(all)});
                    result.push_back(std::move(layout));
                };
                const auto compose = [&](size_t bFirst, size_t bLast) {
                    for(const auto& child: build(bFirst,bLast)) {
                        auto layout = std::make_shared<Layout>();
                        addAtoms(*layout,first,bFirst);
                        append(*layout,*child);
                        addAtoms(*layout,bLast,last);
                        layout->changed = true;
                        result.push_back(std::move(layout));
                        if(result.size() == maximum) { InvalidateComponentViewRecording(); break; }
                    }
                };
                if(last-first < 2) { terminal(); return result; }

                // 止的底横外提：只采用精确的 ⿺丄⺊ / 丄=⿱丨一 定义，路径指向实际定义链。
                const bool markedStop = std::any_of(source.origins.begin(),source.origins.end(),[&](const HVOriginRange& o) {
                    return o.first <= last-1 && last-1 < o.last;
                });
                if(overlay->GetOverlapMatrices().empty() && Code(source.atoms[last-1],u8"止",true) &&
                    boundary(last-1) && !markedStop) {
                    const auto stops = FindIDS(Ideograph(u8"止"),false,true);
                    for(size_t si = 0; si < stops.size(); ++si) {
                        Pattern* stop = PatternOf(stops[si]);
                        if(!stop || stop->GetIDC() != IDC_SURROUND_LOWERLEFT || stop->GetpIDSRef().size() != 2 ||
                            !stop->GetHVOriginRanges().empty() || !Code(stop->GetpIDSRef()[0].get(),u8"丄",true) ||
                            !Code(stop->GetpIDSRef()[1].get(),u8"⺊",true)) continue;
                        const auto lowers = FindIDS(Ideograph(u8"丄"),false,true);
                        for(size_t li = 0; li < lowers.size(); ++li) {
                            Pattern* lower = PatternOf(lowers[li]);
                            if(!Vertical(lower) || lower->GetpIDSRef().size() != 2 ||
                                !Code(lower->GetpIDSRef()[0].get(),u8"丨",true) ||
                                !Code(lower->GetpIDSRef()[1].get(),u8"一",true)) continue;
                            const bool foreign = std::any_of(lower->GetHVOriginRanges().begin(),lower->GetHVOriginRanges().end(),
                                [&](const HVOriginRange& o) {
                                    return o.last != o.first+1 || o.first >= 2 ||
                                        o.glyph != lower->GetpIDSRef()[o.first]->toString();
                                });
                            // 丄本身有明确原式时可采用该原式，而非把缓存上推断的整段身份切成两半。
                            bool directRaw = false;
                            const Ideograph lowerGlyph(u8"丄");
                            const auto raw = _rawIDSDB.find(lowerGlyph);
                            const auto separators = _rawIDSUniqueSeparators.find(lowerGlyph);
                            if(raw != _rawIDSDB.end())
                                for(size_t ri = 0; ri < raw->second.size(); ++ri) {
                                    Pattern* original = PatternOf(raw->second[ri].get());
                                    if(!Vertical(original) || original->GetpIDSRef().size() != 2 ||
                                        !original->GetHVOriginRanges().empty() ||
                                        (separators != _rawIDSUniqueSeparators.end() && ri < separators->second.size() &&
                                            !separators->second[ri].empty())) continue;
                                    if(Code(original->GetpIDSRef()[0].get(),u8"丨",true) &&
                                        Code(original->GetpIDSRef()[1].get(),u8"一",true)) directRaw = true;
                                }
                            if(foreign && !directRaw) continue;
                            const auto sides = FindIDS(Ideograph(u8"⺊"),false,true);
                            std::vector<std::pair<Pattern*,size_t>> horizontalSides;
                            for(size_t qi = 0; qi < sides.size(); ++qi) {
                                Pattern* side = PatternOf(sides[qi]);
                                if(side && (side->GetIDC() == IDC_LEFT_RIGHT || side->GetIDC() == IDC_HORIZONAL_ARRANGE))
                                    horizontalSides.push_back({side,qi});
                            }
                            if(horizontalSides.empty()) horizontalSides.push_back({nullptr,0});
                            for(const auto& sideDefinition: horizontalSides) {
                                const std::string stopPath = source.paths[last-1]+".ids["+std::to_string(si)+"]";
                                const std::string lowerPath = Child(stopPath,0)+".ids["+std::to_string(li)+"]";
                                const std::string tail = Child(lowerPath,1);
                                std::vector<IDS*> joinedNodes{lower->GetpIDSRef()[0].get()};
                                std::vector<std::string> joinedPaths{Child(lowerPath,0)};
                                std::vector<HVOriginRange> joinedOrigins;
                                if(Pattern* side = sideDefinition.first) {
                                    const std::string sidePath = Child(stopPath,1)+".ids["+std::to_string(sideDefinition.second)+"]";
                                    for(size_t i = 0; i < side->GetpIDSRef().size(); ++i) {
                                        joinedNodes.push_back(side->GetpIDSRef()[i].get());
                                        joinedPaths.push_back(Child(sidePath,i));
                                    }
                                    for(auto origin: side->GetHVOriginRanges()) {
                                        ++origin.first;
                                        ++origin.last;
                                        joinedOrigins.push_back(std::move(origin));
                                    }
                                } else {
                                    joinedNodes.push_back(stop->GetpIDSRef()[1].get());
                                    joinedPaths.push_back(Child(stopPath,1));
                                }
                                auto layout = std::make_shared<Layout>();
                                addAtoms(*layout,first,last-1);
                                const size_t index = layout->children.size();
                                Pattern joined(IDC_HORIZONAL_ARRANGE,joinedNodes,SIZE_MAX,nullptr,{},0,joinedOrigins);
                                layout->children.emplace_back(new Pattern(IDC_OVERLAY,{&joined,content},overlay->GetOverlapMatrices()));
                                layout->children.push_back(lower->GetpIDSRef()[1]->Clone());
                                const std::string prefix = Child("root",index);
                                for(size_t i = 0; i < joinedPaths.size(); ++i)
                                    layout->mapping.push_back({Child(Child(prefix,0),i),{joinedPaths[i]}});
                                layout->mapping.push_back({Child(prefix,0),joinedPaths});
                                layout->mapping.push_back({Child(prefix,1),{contentPath}});
                                joinedPaths.push_back(contentPath);
                                layout->mapping.push_back({prefix,std::move(joinedPaths)});
                                layout->mapping.push_back({Child("root",index+1),{tail}});
                                layout->changed = true;
                                result.push_back(std::move(layout));
                            }
                        }
                    }
                    if(!result.empty()) return result;
                }

                // 精确命名特例优先；仍检查来源边界，不能借特例拆掉唯一化身份。
                if(first == 0 && last == count && overlay->GetOverlapMatrices().empty()) {
                    if(Code(identity,u8"𣉱",true) && count >= 3 && boundary(count-2) && boundary(count-1) &&
                        Code(source.atoms[count-2],u8"大") && Code(source.atoms[count-1],u8"十")) {
                        IDSOwner prefix = group(0,count-2);
                        if(HasEnclosureUnitCode(prefix.get(),Ideograph(u8"𣅽").GetIdeo())) {
                            compose(count-1,count);
                            return result;
                        }
                    }
                    if(Code(identity,u8"叄",true) && count >= 5 && boundary(count-4) && boundary(count-3) &&
                        Code(source.atoms[count-4],u8"人") && Code(source.atoms[count-3],u8"一") &&
                        Code(source.atoms[count-2],u8"一") && Code(source.atoms[count-1],u8"一")) {
                        IDSOwner prefix = group(0,count-4);
                        if(HasEnclosureUnitCode(prefix.get(),Ideograph(u8"厽").GetIdeo())) {
                            compose(count-4,count-3);
                            return result;
                        }
                    }
                }
                // C 先取最长，随后 A 最长；已选 C 导致 A 为空时不能回退缩短 C。
                size_t selectedA = SIZE_MAX, selectedC = SIZE_MAX;
                for(size_t j = first+1; j < last && selectedC == SIZE_MAX; ++j) {
                    if(!boundary(j)) continue;
                    for(size_t i = j; i-- > first;) {
                        if(!boundary(i)) continue;
                        if(horizontal(j,last,true) || middle(i,j)) { selectedA=i; selectedC=j; break; }
                    }
                }
                if(selectedC != SIZE_MAX && selectedA > first) {
                    compose(selectedA,selectedC);
                    return result;
                }
                // 二段上方重叠的 A 贪婪；二已展开为一、一时也能参与分类。
                for(size_t split = last; --split > first;)
                    if(boundary(split) && horizontal(split,last,true)) {
                        compose(first,split);
                        return result;
                    }
                for(size_t split = first+1; split < last && result.size() < maximum; ++split)
                    if(boundary(split)) compose(split,last);
                if(result.empty()) terminal();
                return result;
            };
            for(const auto& layout: build(0,count)) {
                if(!layout->changed) continue;
                Pattern view(IDC_VERTICAL_ARRANGE,Borrow(layout->children),SIZE_MAX,nullptr,{},0,layout->origins);
                if(innerMapping == nullptr) {
                    if(visitor(&view,layout->mapping)) return true;
                    continue;
                }
                // 内层视图只在回调期间存活；将路径逐层还原，不向调用者暴露临时节点。
                std::vector<EnclosurePathMapping> composed = layout->mapping;
                bool valid = true;
                for(auto& entry: composed) {
                    std::vector<std::string> targets;
                    for(const auto& target: entry.to) {
                        if(target.compare(0,virtualBase.size(),virtualBase) != 0) {
                            targets.push_back(target);
                            continue;
                        }
                        const std::string path = "root"+target.substr(virtualBase.size());
                        const EnclosurePathMapping* selected = nullptr;
                        for(const auto& mapping: *innerMapping)
                            if(path == mapping.from || path.compare(0,mapping.from.size()+1,mapping.from+"/") == 0 ||
                                path.compare(0,mapping.from.size()+1,mapping.from+".") == 0)
                                if(selected == nullptr || mapping.from.size() > selected->from.size()) selected = &mapping;
                        if(selected == nullptr) { valid = false; break; }
                        for(const auto& original: selected->to)
                            targets.push_back(original+path.substr(selected->from.size()));
                    }
                    if(!valid) break;
                    entry.to = std::move(targets);
                }
                if(valid && visitor(&view,composed)) return true;
            }
        }
        return false;
    };
    const auto definitions = PatternOf(wrapper) ? std::vector<IDS*>{wrapper}
        : wrapper->GetType() == IDS_IDEOGRAPH ? FindIDS(*static_cast<Ideograph*>(wrapper)) : std::vector<IDS*>{};
    for(size_t definition = 0; definition < definitions.size(); ++definition) {
        Pattern* inner = PatternOf(definitions[definition]);
        if(inner == nullptr) continue;
        std::string base = Child(sourcePath,0);
        if(wrapper->GetType() == IDS_IDEOGRAPH) base += ".ids["+std::to_string(definition)+"]";
        if(Vertical(inner)) {
            IDSOwner own = UnwrapOwnEnclosureOrigin(wrapper,inner,IDC_VERTICAL_ARRANGE);
            if(own) inner = PatternOf(own.get());
            if(visitVertical(inner,base,nullptr)) return true;
        } else if(inner->GetIDC() == IDC_OVERLAY) {
            // 例如 ⿻𰉗丷：先取得𰉗=⿻丄䒑的上下视图，再对外层交叠应用同一规则。
            if(VisitOverlayLayouts(inner,base,
                   [&](Pattern* view, const std::vector<EnclosurePathMapping>& mapping) {
                       return visitVertical(view,virtualBase,&mapping);
                   })) return true;
        }
    }
    return false;
}
