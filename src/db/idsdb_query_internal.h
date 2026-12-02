#ifndef IDS4C_DB_QUERY_INTERNAL_H
#define IDS4C_DB_QUERY_INTERNAL_H

#include "idsdb_internal.h"

inline bool AppendUniqueOwned(IDSOwnerList& out, IDSOwner ids, size_t maximum, bool& truncated) {
    if(ids == nullptr) return false;
    for(const auto& existing: out)
        if(IDSequal(existing.get(), ids.get())) return false;
    if(out.size() >= maximum) {
        truncated = true;
        return false;
    }
    out.push_back(std::move(ids));
    return true;
}

inline bool IsHorizontalArrangeIDC(IDCtype idc) {
    return idc == IDC_HORIZONAL_ARRANGE;
}

inline bool IsVerticalArrangeIDC(IDCtype idc) {
    return idc == IDC_VERTICAL_ARRANGE;
}

inline bool IsArrangeIDC(IDCtype idc) {
    return IsHorizontalArrangeIDC(idc) || IsVerticalArrangeIDC(idc);
}

inline bool IsReplaceIDC(IDCtype idc) {
    return idc == IDC_REPLACE;
}

inline bool IsSubtractIDC(IDCtype idc) {
    return idc == IDC_SUBTRACT;
}

inline bool IsReplaceQuery(IDS* ids) {
    return IsPattern(ids) && IsReplaceIDC(AsPattern(ids)->GetIDC());
}

inline bool IsSubtractQuery(IDS* ids) {
    return IsPattern(ids) && IsSubtractIDC(AsPattern(ids)->GetIDC());
}

inline std::vector<IDS*> BorrowIDSList(const IDSOwnerList& ids) {
    std::vector<IDS*> out;
    out.reserve(ids.size());
    for(const auto& i: ids)
        out.push_back(i.get());
    return out;
}

inline IDS* PatternChild(const Pattern* pattern, size_t index) {
    return pattern->GetpIDSRef()[index].get();
}

inline size_t PatternChildCount(const Pattern* pattern) {
    return pattern->GetpIDSRef().size();
}

inline bool IsSearchTermMemoSafe(IDS* ids) {
    if(ids == nullptr) return false;
    if(IsVariable(ids) || IsSearchExpression(ids) || IsSearchParam(ids)) return false;
    if(!IsPattern(ids)) return true;
    for(const auto& child: AsPattern(ids)->GetpIDSRef())
        if(!IsSearchTermMemoSafe(child.get())) return false;
    return true;
}

#endif
