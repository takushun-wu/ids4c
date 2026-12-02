#include "ids4c/idsconst.h"
#include "ids4c/idsdb.h"

#include <algorithm>

namespace {
Pattern* PatternOf(IDS* node) {
    return node && node->GetType() == IDS_PATTERN ? static_cast<Pattern*>(node) : nullptr;
}
IDCtype Axis(Pattern* node) {
    if(!node || node->GetOptionalInt() != 0) return IDC_UNKNOWN;
    switch(node->GetIDC()) {
    case IDC_LEFT_RIGHT: case IDC_LEFT_MIDDLE_RIGHT: case IDC_HORIZONAL_ARRANGE: return IDC_HORIZONAL_ARRANGE;
    case IDC_ABOVE_BELOW: case IDC_ABOVE_MIDDLE_BELOW: case IDC_VERTICAL_ARRANGE: return IDC_VERTICAL_ARRANGE;
    default: return IDC_UNKNOWN;
    }
}
std::string Child(const std::string& path, size_t i) {
    return path+"/child["+std::to_string(i)+"]";
}
std::vector<IDS*> Borrow(const IDSOwnerList& nodes) {
    std::vector<IDS*> result;
    for(const auto& node: nodes) result.push_back(node.get());
    return result;
}
bool Corner(IDCtype idc) {
    return idc == IDC_SURROUND_UPPERLEFT || idc == IDC_SURROUND_UPPERRIGHT ||
        idc == IDC_SURROUND_LOWERLEFT || idc == IDC_SURROUND_LOWERRIGHT;
}
} // namespace

bool IDSdatabase::VisitStructureLayouts(IDS* node, IDCtype axis, bool inverse,
    const std::string& sourcePath, const EnclosureViewVisitor& visitor) {
    if(!node || (axis != IDC_VERTICAL_ARRANGE && axis != IDC_HORIZONAL_ARRANGE)) return false;
    const bool root = _structureLayoutStack.empty();
    if(root) _structureLayoutBudget = 512;
    const std::string key = std::to_string(axis)+(inverse ? ":c:" : ":q:")+node->toString();
    NoteComponentViewNode(key);
    if(_structureLayoutBudget == 0 || _structureLayoutStack.size() >= 24 ||
        !_structureLayoutStack.insert(key).second) {
        if(_compilingQueryPlan) _queryPlanIncomplete = true;
        InvalidateComponentViewRecording();
        return false;
    }
    --_structureLayoutBudget;
    struct Active {
        std::unordered_set<std::string>& stack;
        std::string key;
        ~Active() { stack.erase(key); }
    } active{_structureLayoutStack,key};
    constexpr size_t maximum = 64;
    size_t emitted = 0;
    std::unordered_set<std::string> seen;
    const auto publish = [&](Pattern* view, const std::vector<EnclosurePathMapping>& mapping) {
        if(emitted >= maximum || !seen.insert(view->toString()).second) return false;
        ++emitted;
        if(emitted == maximum) InvalidateComponentViewRecording();
        return visitor(view,mapping);
    };
    if(node->GetType() == IDS_IDEOGRAPH) {
        const auto glyph = *static_cast<Ideograph*>(node);
        const auto definitions = FindIDS(glyph);
        for(size_t i = 0; i < definitions.size() && emitted < maximum; ++i)
            if(VisitStructureLayouts(definitions[i],axis,inverse,sourcePath+".ids["+std::to_string(i)+"]",
                   [&](Pattern* view, const std::vector<EnclosurePathMapping>& mapping) {
                       if(!IsHVAmbiguousOrigin(glyph)) return publish(view,mapping);
                       auto origins = view->GetHVOriginRanges();
                       origins.push_back({glyph.toString(),0,view->GetpIDSRef().size()});
                       Pattern protectedView(axis,Borrow(view->GetpIDSRef()),SIZE_MAX,nullptr,{},0,std::move(origins));
                       return publish(&protectedView,mapping);
                   })) return true;
        return false;
    }
    Pattern* pattern = PatternOf(node);
    if(!pattern || !node->GetUniqueSeparator().empty()) return false;
    // 将同轴子视图组合成一条完整定义；来源范围内的节点不单独替换。
    const auto normalize = [&](Pattern* input, const std::string& path,
                               const std::vector<EnclosurePathMapping>* sourceMapping) {
        const size_t count = input->GetpIDSRef().size();
        std::vector<std::vector<ComponentView>> choices(count);
        for(size_t i = 0; i < count; ++i) {
            const bool protectedChild = std::any_of(input->GetHVOriginRanges().begin(),input->GetHVOriginRanges().end(),
                [i](const HVOriginRange& o) { return o.first <= i && i < o.last; });
            if(protectedChild) continue;
            choices[i] = CollectComponentViews(input->GetpIDSRef()[i].get(),axis,inverse,Child(path,i));
        }
        std::vector<IDS*> children;
        std::vector<HVOriginRange> origins;
        std::vector<EnclosurePathMapping> mapping;
        std::vector<size_t> offsets(count+1);
        std::function<bool(size_t)> combine = [&](size_t index) {
            if(emitted >= maximum) return false;
            offsets[index] = children.size();
            if(index == count) {
                auto ranges = origins;
                for(auto origin: input->GetHVOriginRanges()) {
                    if(origin.first >= origin.last || origin.last > count) return false;
                    origin.first = offsets[origin.first];
                    origin.last = offsets[origin.last];
                    ranges.push_back(std::move(origin));
                }
                Pattern view(axis,children,SIZE_MAX,nullptr,{},0,std::move(ranges));
                auto resultMapping = mapping;
                if(sourceMapping && !ComposeStructureMappings(resultMapping,*sourceMapping)) return false;
                return publish(&view,resultMapping);
            }
            const size_t n = children.size(), o = origins.size(), m = mapping.size();
            const auto restore = [&]() { children.resize(n); origins.resize(o); mapping.resize(m); };
            children.push_back(input->GetpIDSRef()[index].get());
            mapping.push_back({Child("root",n),{Child(path,index)}});
            if(combine(index+1)) return true;
            restore();
            for(const auto& choice: choices[index]) {
                Pattern* view = PatternOf(choice.tree.get());
                for(const auto& child: view->GetpIDSRef()) children.push_back(child.get());
                for(auto origin: view->GetHVOriginRanges()) {
                    origin.first += n; origin.last += n;
                    origins.push_back(std::move(origin));
                }
                for(auto entry: choice.mapping) {
                    const size_t open = entry.from.find('['), close = entry.from.find(']',open);
                    if(open == std::string::npos || close == std::string::npos) continue;
                    const size_t child = std::stoul(entry.from.substr(open+1,close-open-1));
                    entry.from = Child("root",n+child)+entry.from.substr(close+1);
                    mapping.push_back(std::move(entry));
                }
                if(combine(index+1)) return true;
                restore();
            }
            return false;
        };
        return combine(0);
    };
    if(Axis(pattern) == axis) return normalize(pattern,sourcePath,nullptr);

    // 一步规则仍各自拥有方向、定位、实例和来源检查；此处只负责组合和溯源。
    const auto step = [&](Pattern* input, const std::string& path, const EnclosureViewVisitor& receiver,
                          IDS* wrapperIdentity) {
        const IDCtype idc = input->GetIDC();
        if(idc == IDC_OVERLAY)
            return axis == IDC_VERTICAL_ARRANGE && VisitOverlayLayouts(input,path,receiver,wrapperIdentity);
        if(Corner(idc)) return VisitCornerEnclosureLayouts(input,axis,inverse,path,receiver);
        if(idc == IDC_SURROUND_FULL) return VisitFullEnclosureLayouts(input,axis,inverse,path,receiver);
        if(idc == IDC_SURROUND_ABOVE || idc == IDC_SURROUND_BELOW) {
            if(axis == IDC_VERTICAL_ARRANGE) return VisitVerticalEnclosureLayouts(input,inverse,path,receiver);
            return VisitThreeSidedEnclosureLayouts(input,axis,inverse,path,receiver);
        }
        if(idc == IDC_SURROUND_LEFT || idc == IDC_SURROUND_RIGHT)
            return VisitThreeSidedEnclosureLayouts(input,axis,inverse,path,receiver);
        return false;
    };
    const auto canComposeStep = [&](Pattern* input) {
        const IDCtype idc = input->GetIDC();
        const bool cross = axis == IDC_VERTICAL_ARRANGE
            ? idc == IDC_SURROUND_LEFT || idc == IDC_SURROUND_RIGHT
            : idc == IDC_SURROUND_ABOVE || idc == IDC_SURROUND_BELOW;
        if(!cross) return true;
        // 不能用“先拆一边、再拆另一边”绕过三段规则的外框条件或单向箭头。
        if(idc == IDC_SURROUND_BELOW) return !inverse;
        return HasEnclosureUnitCode(input->GetpIDSRef()[0].get(),
            idc == IDC_SURROUND_ABOVE ? 0x9B25U : 0x5DE5U);
    };
    const auto acceptStep = [&](Pattern* view, const std::vector<EnclosurePathMapping>& mapping) {
        if(!canComposeStep(pattern)) return publish(view,mapping);
        return normalize(view,"root",&mapping);
    };
    if(step(pattern,sourcePath,acceptStep,nullptr)) return true;
    // 外框自身也可先取得同轴视图，如交叠的第一部件是包围，或 HV 内还含交叠。
    if(pattern->GetpIDSRef().size() != 2 || !pattern->GetHVOriginRanges().empty() ||
        pattern->GetOptionalInt() != 0 || emitted >= maximum) return false;
    return VisitStructureLayouts(pattern->GetpIDSRef()[0].get(),axis,inverse,Child(sourcePath,0),
        [&](Pattern* wrapper, const std::vector<EnclosurePathMapping>& wrapperMapping) {
            IDSOwner replaced = pattern->Clone();
            Pattern* derived = PatternOf(replaced.get());
            derived->GetpIDSRef()[0] = wrapper->Clone();
            std::vector<EnclosurePathMapping> context;
            for(auto entry: wrapperMapping) {
                entry.from = Child("root",0)+entry.from.substr(4);
                context.push_back(std::move(entry));
            }
            std::vector<std::string> whole;
            for(const auto& entry: wrapperMapping)
                whole.insert(whole.end(),entry.to.begin(),entry.to.end());
            context.push_back({Child("root",0),std::move(whole)});
            context.push_back({Child("root",1),{Child(sourcePath,1)}});
            return step(derived,"root",[&](Pattern* view,const std::vector<EnclosurePathMapping>& mapping) {
                auto composed = mapping;
                if(!ComposeStructureMappings(composed,context)) return false;
                if(!canComposeStep(derived)) return publish(view,composed);
                return normalize(view,"root",&composed);
            },pattern->GetpIDSRef()[0].get());
        });
}
