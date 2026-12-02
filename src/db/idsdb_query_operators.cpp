#include "ids4c/idsconst.h"
#include "idsdb_query_internal.h"

#include <functional>
#include <utility>

static size_t FindArrangementFragmentLength(
    const IDSOwnerList& children, size_t start, IDCtype arrangement, const IDSOwnerList& componentVariants) {
    size_t matchedLength = 0;
    for(const auto& variant: componentVariants) {
        if(!IsPattern(variant.get())) continue;

        Pattern* componentPattern = AsPattern(variant.get());
        if(componentPattern->GetIDC() != arrangement) continue;

        const IDSOwnerList& componentChildren = componentPattern->GetpIDSRef();
        if(componentChildren.empty() || componentChildren.size() > children.size() - start) continue;

        bool matches = true;
        for(size_t i = 0; i < componentChildren.size(); i++)
            if(!IDSequal(children[start + i].get(), componentChildren[i].get())) {
                matches = false;
                break;
            }
        if(matches && componentChildren.size() > matchedLength) matchedLength = componentChildren.size();
    }
    return matchedLength;
}

bool IDSdatabase::ContainsQueryOnlyOperator(IDS* ids) {
    if(IsSearchParam(ids) || IsSearchExpression(ids) || IsVariable(ids)) return true;
    if(IsStroke(ids)) return HasStrokeSequenceWildcard(AsStroke(ids));
    if(!IsPattern(ids)) return false;

    Pattern* pattern = AsPattern(ids);
    if(pattern->GetOptionalInt() == IDS_ANY_SURROUND_POSITION) return true;
    if(IsReplaceIDC(pattern->GetIDC()) || IsSubtractIDC(pattern->GetIDC())) return true;
    if(pattern->GetIDC() == IDC_OVERLAY)
        for(const OverlapMatrix& matrix: pattern->GetOverlapMatrices())
            if(matrix.HasQueryWildcard()) return true;

    for(const auto& child: pattern->GetpIDSRef())
        if(ContainsQueryOnlyOperator(child.get())) return true;
    return false;
}

IDSOwnerList IDSdatabase::BuildComponentVariants(Ideograph component) {
    IDSOwnerList variants;
    for(auto componentIDS: FindIDS(component)) {
        IDSOwnerList alternatives = HVExtractOwned(componentIDS);
        for(auto& normalizedVariant: alternatives) {
            bool duplicate = false;
            for(const auto& existing: variants)
                if(IDSequal(existing.get(), normalizedVariant.get())) {
                    duplicate = true;
                    break;
                }
            if(!duplicate) variants.push_back(std::move(normalizedVariant));
        }
    }
    return variants;
}

IDSOwner IDSdatabase::ReplaceArrangementComponents(Pattern* pattern, const Ideograph& sourceComponent,
    const IDSOwnerList& componentVariants, IDS* replacement, bool& replaced) {
    const IDSOwnerList& originalChildren = pattern->GetpIDSRef();
    IDSOwnerList        children;
    children.reserve(originalChildren.size());
    for(const auto& child: originalChildren)
        children.push_back(ReplaceComponent(child.get(), sourceComponent, componentVariants, replacement, replaced));

    IDSOwnerList replacedChildren;
    replacedChildren.reserve(children.size());
    const size_t originalSplit = pattern->GetPreferSplitPoint();
    size_t       newSplit      = SIZE_MAX;
    for(size_t index = 0; index < children.size();) {
        const size_t fragmentLength =
            FindArrangementFragmentLength(children, index, pattern->GetIDC(), componentVariants);
        if(fragmentLength != 0) {
            replacedChildren.push_back(replacement->Clone());
            if(originalSplit != SIZE_MAX && originalSplit >= index && originalSplit < index + fragmentLength)
                newSplit = replacedChildren.size() - 1;
            index   += fragmentLength;
            replaced = true;
        } else {
            replacedChildren.push_back(std::move(children[index]));
            if(originalSplit == index) newSplit = replacedChildren.size() - 1;
            index++;
        }
    }

    int overlayRange[2];
    pattern->GetOverlayRange(overlayRange);
    std::vector<IDS*> childPointers = BorrowIDSList(replacedChildren);
    return IDSOwner(new Pattern(pattern->GetIDC(), childPointers, newSplit, overlayRange, pattern->GetOverlayType(),
        pattern->GetOptionalInt(), {}, pattern->GetOverlayRangeFlags()));
}

IDSOwner IDSdatabase::ReplaceComponent(IDS* ids, const Ideograph& sourceComponent,
    const IDSOwnerList& componentVariants, IDS* replacement, bool& replaced) {
    if(IsIdeograph(ids)) {
        if(*AsIdeograph(ids) == sourceComponent) {
            replaced = true;
            return replacement->Clone();
        }
        return ids->Clone();
    }
    if(!IsPattern(ids)) return ids->Clone();

    for(const auto& variant: componentVariants)
        if(IDSequal(ids, variant.get())) {
            replaced = true;
            return replacement->Clone();
        }

    Pattern* pattern = AsPattern(ids);
    if(IsArrangeIDC(pattern->GetIDC()))
        return ReplaceArrangementComponents(pattern, sourceComponent, componentVariants, replacement, replaced);

    IDSOwnerList children;
    children.reserve(PatternChildCount(pattern));
    for(const auto& child: pattern->GetpIDSRef())
        children.push_back(ReplaceComponent(child.get(), sourceComponent, componentVariants, replacement, replaced));

    int overlayRange[2];
    pattern->GetOverlayRange(overlayRange);
    std::vector<IDS*> childPointers = BorrowIDSList(children);
    return IDSOwner(new Pattern(pattern->GetIDC(), childPointers, pattern->GetPreferSplitPoint(), overlayRange,
        pattern->GetOverlayType(), pattern->GetOptionalInt(), {}, pattern->GetOverlayRangeFlags()));
}

static IDSOwner RemoveComponent(
    IDS* ids, const Ideograph& sourceComponent, const IDSOwnerList& componentVariants,
    size_t targetIndex, size_t& occurrence, bool& removed);

static IDSOwner RemoveArrangementComponents(
    Pattern* pattern, const Ideograph& sourceComponent, const IDSOwnerList& componentVariants,
    size_t targetIndex, size_t& occurrence, bool& removed) {
    const IDSOwnerList& originalChildren = pattern->GetpIDSRef();
    IDSOwnerList        children;
    children.reserve(originalChildren.size());
    const size_t originalSplit = pattern->GetPreferSplitPoint();
    size_t       newSplit      = SIZE_MAX;
    for(size_t index = 0; index < originalChildren.size();) {
        const size_t fragmentLength = removed ? 0 :
            FindArrangementFragmentLength(originalChildren, index, pattern->GetIDC(), componentVariants);
        if(fragmentLength != 0) {
            if(occurrence++ == targetIndex) {
                removed = true;
                index += fragmentLength;
                continue;
            }
            for(size_t offset = 0; offset < fragmentLength; offset++) {
                if(index + offset == originalSplit) newSplit = children.size();
                children.push_back(originalChildren[index + offset]->Clone());
            }
            index += fragmentLength;
            continue;
        }
        IDSOwner reduced = removed ? originalChildren[index]->Clone() :
            RemoveComponent(originalChildren[index].get(), sourceComponent, componentVariants,
                targetIndex, occurrence, removed);
        if(index == originalSplit && reduced != nullptr) newSplit = children.size();
        if(reduced != nullptr) children.push_back(std::move(reduced));
        index++;
    }

    if(!removed) return pattern->Clone();
    if(children.empty()) return IDSOwner();
    if(children.size() == 1) return std::move(children.front());

    int overlayRange[2];
    pattern->GetOverlayRange(overlayRange);
    std::vector<IDS*> childPointers = BorrowIDSList(children);
    return IDSOwner(new Pattern(pattern->GetIDC(), childPointers, newSplit, overlayRange, pattern->GetOverlayType(),
        pattern->GetOptionalInt(), {}, pattern->GetOverlayRangeFlags()));
}

static IDSOwner RemoveComponent(
    IDS* ids, const Ideograph& sourceComponent, const IDSOwnerList& componentVariants,
    size_t targetIndex, size_t& occurrence, bool& removed) {
    if(IsIdeograph(ids)) {
        if(*AsIdeograph(ids) == sourceComponent) {
            if(occurrence++ == targetIndex) {
                removed = true;
                return IDSOwner();
            }
        }
        return ids->Clone();
    }
    // 笔画链是不可拆分的单元，不能将其内部笔画列为减法位置。
    if(!IsPattern(ids)) return ids->Clone();

    for(const auto& variant: componentVariants)
        if(IDSequal(ids, variant.get())) {
            if(occurrence++ == targetIndex) {
                removed = true;
                return IDSOwner();
            }
            return ids->Clone();
        }

    Pattern* pattern = AsPattern(ids);
    if(IsArrangeIDC(pattern->GetIDC()))
        return RemoveArrangementComponents(pattern, sourceComponent, componentVariants,
            targetIndex, occurrence, removed);

    const IDSOwnerList& originalChildren = pattern->GetpIDSRef();
    IDSOwnerList        children;
    children.reserve(originalChildren.size());
    const size_t originalSplit = pattern->GetPreferSplitPoint();
    size_t       newSplit      = SIZE_MAX;
    for(size_t index = 0; index < originalChildren.size(); index++) {
        IDSOwner reduced = removed ? originalChildren[index]->Clone() :
            RemoveComponent(originalChildren[index].get(), sourceComponent, componentVariants,
                targetIndex, occurrence, removed);
        if(reduced == nullptr) continue;
        if(index == originalSplit) newSplit = children.size();
        children.push_back(std::move(reduced));
    }

    if(!removed) return ids->Clone();
    if(children.empty()) return IDSOwner();
    if(children.size() == 1) return std::move(children.front());

    int overlayRange[2];
    pattern->GetOverlayRange(overlayRange);
    std::vector<IDS*> childPointers = BorrowIDSList(children);
    return IDSOwner(new Pattern(pattern->GetIDC(), childPointers, newSplit, overlayRange, pattern->GetOverlayType(),
        pattern->GetOptionalInt(), {}, pattern->GetOverlayRangeFlags()));
}

IDSOwnerList IDSdatabase::BuildReplaceQueries(Pattern* replaceQuery) {
    IDSOwnerList queries;
    if(PatternChildCount(replaceQuery) != 3) return queries;

    IDS* source          = PatternChild(replaceQuery, 0);
    IDS* sourceComponent = PatternChild(replaceQuery, 1);
    IDS* replacement     = PatternChild(replaceQuery, 2);
    if(!IsIdeograph(source) || !IsIdeograph(sourceComponent) ||
        (!IsWildcard(replacement) && ContainsQueryOnlyOperator(replacement)))
        return queries;

    const Ideograph component         = *AsIdeograph(sourceComponent);
    IDSOwnerList    componentVariants = BuildComponentVariants(component);
    for(auto sourceIDS: FindIDS(*AsIdeograph(source))) {
        IDSOwnerList sourceAlternatives = HVExtractOwned(sourceIDS);
        for(const auto& normalizedSource: sourceAlternatives) {
            bool     replaced = false;
            IDSOwner query =
                ReplaceComponent(normalizedSource.get(), component, componentVariants, replacement, replaced);
            if(!replaced) continue;

            bool duplicate = false;
            for(const auto& existing: queries)
                if(IDSequal(existing.get(), query.get())) {
                    duplicate = true;
                    break;
                }
            if(!duplicate) queries.push_back(std::move(query));
        }
    }
    return queries;
}

IDSOwnerList IDSdatabase::BuildSubtractQueries(Pattern* subtractQuery) {
    IDSOwnerList queries;
    if(PatternChildCount(subtractQuery) != 2) return queries;

    IDS* source          = PatternChild(subtractQuery, 0);
    IDS* sourceComponent = PatternChild(subtractQuery, 1);
    if(!IsIdeograph(source) || !IsIdeograph(sourceComponent)) return queries;

    const Ideograph component         = *AsIdeograph(sourceComponent);
    IDSOwnerList    componentVariants = BuildComponentVariants(component);
    auto countOccurrences = [&](IDS* value) {
        size_t count = 0;
        bool removed = false;
        RemoveComponent(value, component, componentVariants, SIZE_MAX, count, removed);
        return count;
    };
    std::unordered_set<std::string> visiting;
    std::function<IDSOwner(IDS*, size_t)> expandForSubtraction;
    expandForSubtraction = [&](IDS* value, size_t depth) -> IDSOwner {
        if(value == nullptr) return IDSOwner();
        if(IsIdeograph(value)) {
            const Ideograph glyph = *AsIdeograph(value);
            if(glyph == component || depth == 0 || !visiting.insert(glyph.toString()).second)
                return value->Clone();
            IDSOwner best = value->Clone();
            size_t bestCount = 0;
            for(IDS* candidate: FindIDS(glyph)) {
                IDSOwner expanded = expandForSubtraction(candidate, depth - 1);
                const size_t count = countOccurrences(expanded.get());
                if(count > bestCount) {
                    bestCount = count;
                    best = std::move(expanded);
                }
            }
            visiting.erase(glyph.toString());
            return best;
        }
        if(!IsPattern(value) || depth == 0) return value->Clone();
        for(const auto& variant: componentVariants)
            if(IDSequal(value, variant.get())) return value->Clone();
        Pattern* pattern = AsPattern(value);
        IDSOwnerList children;
        for(const auto& child: pattern->GetpIDSRef())
            children.push_back(expandForSubtraction(child.get(), depth));
        int range[2] = {0, 0};
        pattern->GetOverlayRange(range);
        std::vector<IDS*> childPointers = BorrowIDSList(children);
        return IDSOwner(new Pattern(pattern->GetIDC(), childPointers, pattern->GetPreferSplitPoint(), range,
            pattern->GetOverlayType(), pattern->GetOptionalInt(), {}, pattern->GetOverlayRangeFlags()));
    };
    IDSOwner canonicalSource;
    size_t maximumOccurrences = 0;
    for(auto sourceIDS: FindIDS(*AsIdeograph(source))) {
        IDSOwnerList sourceAlternatives = HVExtractOwned(sourceIDS);
        for(const auto& normalizedSource: sourceAlternatives) {
            IDSOwner expanded = expandForSubtraction(normalizedSource.get(), 4);
            const size_t count = countOccurrences(expanded.get());
            if(count > maximumOccurrences) {
                maximumOccurrences = count;
                // 不把不同来源式的第 n 个位置混为同一个编号。
                canonicalSource = std::move(expanded);
            }
        }
    }
    if(canonicalSource == nullptr) return queries;
    bool removed = false;
    size_t occurrence = 0;
    IDSOwner query = RemoveComponent(canonicalSource.get(), component, componentVariants,
        static_cast<size_t>(subtractQuery->GetOptionalInt()), occurrence, removed);
    if(removed && query != nullptr) {
        if(IsIdeograph(query.get())) {
            for(IDS* definition: FindIDS(*AsIdeograph(query.get()))) {
                if(definition->GetUniqueSeparator().empty()) continue;
                IDSOwner shape = definition->Clone();
                shape->SetUniqueSeparator("");
                bool duplicate = false;
                for(const auto& existing: queries)
                    if(IDSequal(existing.get(), shape.get())) {
                        duplicate = true;
                        break;
                    }
                if(!duplicate) queries.push_back(std::move(shape));
            }
        }
        queries.push_back(std::move(query));
    }
    return queries;
}

IDSOwner IDSdatabase::PreprocessReplaceSubtractQuery(IDS* ids, size_t maximum) {
    if(ids == nullptr || maximum == 0) return IDSOwner();

    auto makeAny = [&](const IDSOwnerList& choices) -> IDSOwner {
        if(choices.empty()) return IDSOwner();
        if(choices.size() == 1) return choices.front()->Clone();

        IDSOwnerList alternatives;
        for(const auto& choice: choices) {
            bool truncated = false;
            AppendUniqueOwned(alternatives, choice->Clone(), maximum, truncated);
            if(alternatives.size() >= maximum) break;
        }
        if(alternatives.empty()) return IDSOwner();
        if(alternatives.size() == 1) return alternatives.front()->Clone();
        return IDSOwner(new SearchExpression(std::move(alternatives), SEARCH_EXPRESSION_ANY));
    };

    auto appendClone = [maximum](IDSOwnerList& target, IDS* value) {
        if(value == nullptr) return;
        bool truncated = false;
        AppendUniqueOwned(target, value->Clone(), maximum, truncated);
    };

    std::function<IDSOwner(IDS*)> preprocessNode;
    auto appendChoice = [&](IDSOwnerList& target, const IDSOwner& choice, bool flattenAny) {
        if(choice == nullptr) return;
        if(flattenAny && IsSearchExpression(choice.get()) &&
            AsSearchExpression(choice.get())->GetMode() == SEARCH_EXPRESSION_ANY &&
            AsSearchExpression(choice.get())->GetExceptTerms().empty()) {
            for(const auto& nested: AsSearchExpression(choice.get())->GetTerms())
                appendClone(target, nested.get());
            return;
        }
        appendClone(target, choice.get());
    };

    preprocessNode = [&](IDS* value) -> IDSOwner {
        if(value == nullptr) return IDSOwner();

        if(IsReplaceQuery(value) || IsSubtractQuery(value))
            return makeAny(ExpandQueryOnlyTerm(value));

        if(IsSearchExpression(value)) {
            SearchExpression* search = AsSearchExpression(value);
            IDSOwnerList        terms;
            IDSOwnerList        exceptTerms;
            const bool          flattenTerms = search->GetMode() != SEARCH_EXPRESSION_ALL;

            for(const auto& term: search->GetTerms()) {
                IDSOwner choice = preprocessNode(term.get());
                if(choice == nullptr) return IDSOwner();
                appendChoice(terms, choice, flattenTerms);
            }
            for(const auto& term: search->GetExceptTerms()) {
                IDSOwner choice = preprocessNode(term.get());
                if(choice == nullptr) return IDSOwner();
                // Each exception term excludes independently, so generated
                // replacement/subtraction alternatives can be flattened.
                appendChoice(exceptTerms, choice, true);
            }
            return IDSOwner(new SearchExpression(
                std::move(terms), search->GetMode(), std::move(exceptTerms)));
        }

        if(!IsPattern(value)) return value->Clone();

        Pattern*    pattern = AsPattern(value);
        IDSOwnerList children;
        children.reserve(pattern->GetpIDSRef().size());
        for(const auto& child: pattern->GetpIDSRef()) {
            IDSOwner expanded = preprocessNode(child.get());
            if(expanded == nullptr) return IDSOwner();
            children.push_back(std::move(expanded));
        }

        std::vector<IDS*> childPointers;
        childPointers.reserve(children.size());
        for(const auto& child: children)
            childPointers.push_back(child.get());

        int overlayRange[2] = {0, 0};
        pattern->GetOverlayRange(overlayRange);
        return IDSOwner(new Pattern(pattern->GetIDC(), childPointers, pattern->GetPreferSplitPoint(),
            overlayRange, pattern->GetOverlayType(), pattern->GetOptionalInt(), {}, pattern->GetOverlayRangeFlags()));
    };

    return preprocessNode(ids);
}

IDSOwnerList IDSdatabase::ExpandQueryOnlyTerm(IDS* term) {
    if(term == nullptr) return IDSOwnerList();
    if(IsSubtractQuery(term)) return BuildSubtractQueries(AsPattern(term));
    if(IsReplaceQuery(term)) return BuildReplaceQueries(AsPattern(term));

    IDSOwnerList out;
    out.push_back(term->Clone());
    return out;
}

std::vector<IDSOwnerList> IDSdatabase::ExpandQueryOnlyTerms(const IDSOwnerList& terms) {
    std::vector<IDSOwnerList>   out;
    IDSOwnerList                current;
    std::function<void(size_t)> expand = [&](size_t index) {
        if(index == terms.size()) {
            IDSOwnerList expanded;
            expanded.reserve(current.size());
            for(const auto& term: current)
                expanded.push_back(term->Clone());
            out.push_back(std::move(expanded));
            return;
        }

        const IDSOwnerList alternatives = ExpandQueryOnlyTerm(terms[index].get());
        if(alternatives.empty()) return;

        for(const auto& alternative: alternatives) {
            current.push_back(alternative->Clone());
            expand(index + 1);
            current.pop_back();
        }
    };
    expand(0);
    return out;
}

