#include "ids4c/ids4c.h"
#include "ids4c/idsdb.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sqlite3.h>

namespace {
bool Match(IDSdatabase& db, const char* query, const char* glyph, const IDSqueryOptions& options = {}) {
    IDSOwner expression = ParseIDSOwned(query);
    if(!expression) return false;
    const auto matches = db.MatchQuery(expression.get(), options);
    return std::find(matches.begin(),matches.end(),Ideograph(glyph)) != matches.end();
}
int Fail(const char* message) {
    std::cerr << message << '\n';
    return 1;
}
bool ValidPath(IDSdatabase& db, const std::string& expression, const std::string& path) {
    IDSOwner current = ParseIDSOwned(expression);
    if(!current || path.empty() || path.front() != '/') return false;
    if(path == "/") return true;
    size_t position = 0;
    while(position < path.size()) {
        const bool child = path.compare(position,7,"/child[") == 0;
        const bool definition = path.compare(position,5,".ids[") == 0;
        if(!child && !definition) return false;
        const size_t first = position+(child ? 7 : 5), close = path.find(']',first);
        if(close == std::string::npos) return false;
        const std::string value = path.substr(first,close-first);
        const size_t colon = value.find(':');
        const size_t index = std::stoul(value.substr(0,colon));
        if(child) {
            if(current->GetType() != IDS_PATTERN) return false;
            const auto& children = static_cast<Pattern*>(current.get())->GetpIDSRef();
            const size_t last = colon == std::string::npos ? index+1 : std::stoul(value.substr(colon+1));
            if(index >= last || last > children.size()) return false;
            if(last-index > 1) return close+1 == path.size();
            current = children[index]->Clone();
        } else {
            if(current->GetType() != IDS_IDEOGRAPH) return false;
            auto entries = db.GetIDSOwned(*static_cast<Ideograph*>(current.get()));
            if(index >= entries.size()) return false;
            current = std::move(entries[index]);
        }
        position = close+1;
    }
    return true;
}
} // namespace

int main() {
    std::remove("db/overlay-layout.sqlite");
    {
        // DEFAULT 格式的测试库用独立字形名声明 g/y 后缀，保证实际引用了精确变体。
        std::ofstream source("db/overlay-layout.dat");
        source << u8"一\t#(H)\n丨\t#(S)\n㇀\t#(T)\n丷\t⿰丶丿\n"
            u8"十\t⿻丨一\n𬂛\t{𬂛}⿻丨一\n二\t⿱一一\n三\t⿱一二\t⿱二一\n"
            u8"丄\t⿱丨一\n丄t\t⿱丨一t\n丅\t⿱一丨\n"
            u8"土\t⿱十一\n士\t{士}⿱十一\n王\t⿱一土\t⿱干一\n干\t⿱一十\n"
            u8"人\t⿰丿㇏\n大\t⿻人一\n全\t⿱人王\n金\t⿻全丷\n"
            u8"亠\t⿱丶一\n乇\t⿱丿七\n七\t⿻乚一\n毛\t⿻乇一\n"
            u8"亳\t⿳亠口⿱冖乇\n毫\t⿻亳一\n了\t#(乛亅)\n亨\t⿳亠口了\n子\t⿻了一\n享\t⿻亨一\n"
            u8"𢆉\t⿱丷干\n𫯟\t⿳大丷丅\n㚔\t⿻𫯟一\n羍\t⿻𫯟二\n"
            u8"𬺩\t⿱⺊日\n卓\t⿱𬺩十\n木\t⿻十人\n桌\t⿻卓人\n"
            u8"𣅽\t⿱日出\n出\t⿱屮凵\n夲\t⿱大十\n𣉱\t⿱𣅽夲\n𣊻\t⿻𣉱人d\n"
            u8"屯\t⿻七凵\n𰁕\t⿱七二\n𠄤\t⿻𰁕凵\n"
            u8"厽\t⿱厶厸\n𠫯\t⿱厽人\n叄\t⿱𠫯三\n𠬅\t⿻叄一\n"
            u8"⺊\t⿰丨一\n止\t⿺丄⺊\n正\t⿱一止\n芷\t⿱艹止\n𦱥\t⿻芷⿱一⺕\n"
            u8"企\t⿱人止\n㱏\t⿱二止\n佱\t⿱人㱏\n䒑\t⿱丷一\n𰉗\t⿻丄䒑\n𠉓\t⿱人⿻𰉗丷\n"
            u8"合\t⿳人一口\n圡\t⿷土丶\n玉\t⿱一圡\n"
            u8"爾\t⿱一⿻小s⿵冂㸚P\n璽\t⿱爾玉\n𤥓\t⿱合玉\n𤫆\t⿱人璽\n"
            u8"工\t⿱一丄\n"
            u8"\uE610\t⿻[1:]全丷\n\uE611\t⿻[r,r,l,l]工#(◝◞-◜-◟)\n"
            u8"\uE612\t⿱冖⿻亨一\n\uE613\t⿻⿱甲⿱乙甲丁\n\uE614\t⿻⿱甲⿱乙丙丁\n"
            u8"\uE615\t⿻⿱一士丷\n\uE616\t⿻丄t一\n"
            u8"\uE618\t⿻⿳甲⿰#(丨-一𠃑)#(𠃑-一丨)丙乙\n"
            u8"\uE619\t⿻口十\n\uE620\t⿱人⿻王丷\n"
            u8"厂\t#(-一丿)\n丁\t⿱一亅\n𡕒\t⿱一丩xx\n𡕒g\t⿻丁𠃊\n"
            u8"牙\t⿹𡕒g丿\n牙y\t⿱厂s才\n厊\t⿸厂牙\n"
            u8"夾\t⿻大从d\n夾y\t⿱⿻十从人\n𠩘\t⿸厂夾\n"
            u8"\uE622\t⿹⿻▤[士=0:2](一亅)𠃊丿\n"
            u8"\uE623\t⿹⿻工#(◝◞-◜-◟)丿\n"
            u8"\uE630\t⿱人⿷[1]土丶\n\uE631\t⿱人⿷▤[士=0:2](十一)丶\n"
            u8"\uE632\t⿱人⿷⿱十乙丶\n\uE633\t⿱人⿼土丶\n"
            u8"\uE634\t⿰人⿵⿰十丨丶\n\uE635\t⿰人⿶⿰十丨丶\n"
            u8"玉t\t⿱一圡t\n圡t\t⿰土丶\n\uE636\t⿱人玉t\n"
            u8"彳\t⿱丿亻\n亍\t⿱一丁\n行\t⿰彳亍\n\uE6F0\t⿴行口\n"
            u8"\uE6F1\t⿲彳口亍\n\uE6F2\t⿲彳日亍\n";
        source << u8"亙\t⿷工⿹𠃍⺀\n𠀥\t⿷工日\n𠄣\t⿷工⿹𠃍𰀪\n"
            u8"𢀑\t⿷工𠃍\n𢀚\t⿷工三\n𢒄\t⿷工彡\n𢒅\t{?3𢒅}⿷工彡\n"
            u8"彑\t⿱⿰𠃊𠃍一\n互\t⿱一彑\n𠀕\t⿴互丶\n"
            u8"吅\t⿰口口\n𡋑\t⿻丄⿱吅一\n𪡅\t⿱一𡋑\n噩\t⿻𪡅吅\n"
            u8"𮯰\t⿷工丨\t⿼工丨\n𠀜\t⿻𮯰八d\n丆\t⿱一丿\n旡\t⿻⿸丆乚𠃊\n𡉙\t⿱旡土\n"
            u8"𢀓\t⿻[r,r,l,l]工#(◝◞-◜-◟)\n"
            u8"鬥\t⿲⿰丨王王亅\n鬦\t⿵鬥斗\n"
            u8"\uE640\t⿵⿲丨甲亅乙\n\uE641\t⿷⿳一甲一乙\n"
            u8"\uE642\t⿶⿲甲乙丙丁\n\uE643\t⿲甲⿱丁乙丙\n"
            u8"\uE644\t⿻[r,l,r,l]工#(◝◞-◜-◟)\n\uE645\t⿼工日\n"
            u8"\uE646\t⿲丨⿱⿰王王斗亅\n\uE647\t⿳一⿰丨日一\n\uE648\t⿳一⿰日丨一\n";
    }
    IDSdatabase db("overlay-layout");
    if(db.ImportDB("db/overlay-layout.dat") != 0) return Fail("Could not import overlap layout fixture.");
    for(const char* glyph: {u8"丄",u8"⺊"})
        for(const auto& cached: db.GetIDSOwned(Ideograph(glyph)))
            if(cached->toString().find(u8"十=") != std::string::npos)
                return Fail("An overlay source was incorrectly annotated on a different HV axis.");
    bool retainedTu = false;
    for(const auto& cached: db.GetIDSOwned(Ideograph(u8"全")))
        if(cached->toString().find(u8"土=") != std::string::npos) retainedTu = true;
    if(!retainedTu) return Fail("Overlay splitting removed the persisted 土 source annotation.");
    struct Case {const char* query; const char* glyph;};
    const Case positives[] = {
        {u8"⿱人⬚",u8"金"},{u8"⿱亠⬚",u8"享"},{u8"⿱亠⬚",u8"毫"},
        {u8"⿳大丷⬚",u8"㚔"},{u8"⿱大⬚",u8"羍"},{u8"⿱𬺩木",u8"桌"},
        {u8"⿳𣅽大⿻十人d",u8"𣊻"},{u8"⿱屯二",u8"𠄤"},
        {u8"⿳厽⿻人一三",u8"𠬅"},{u8"⿳艹⿻⿰丨⺊⿱一⺕一",u8"𦱥"},
        {u8"⿳冖亠⬚",u8"\uE612"},{u8"⿱⿻丨一一t",u8"\uE616"},{u8"⿱⿻丨一一",u8"\uE616"},
        {u8"⿳甲⿻⿰#(丨-一𠃑)#(𠃑-一丨)乙丙",u8"\uE618"},
        {u8"⿳亠口子",u8"享"},{u8"⿳亠口⿱冖毛",u8"毫"},
        {u8"⿻全丷",u8"\uE620"},
        {u8"⿳人⬚一",u8"企"},{u8"⿳人⬚一",u8"佱"},
        {u8"⿳人⬚一",u8"金"},{u8"⿳人⬚一",u8"𠉓"},
        {u8"⿳人⬚一",u8"𤥓"},{u8"⿳人⬚一",u8"𤫆"},
        {u8"⿱⬚一",u8"玉"},{u8"⿳人⬚一",u8"\uE633"},
        {u8"⿲人⬚丨",u8"\uE634"},{u8"⿲人⬚丨",u8"\uE635"},
        {u8"⿳一⬚一",u8"亙"},{u8"⿳一⬚一",u8"噩"},{u8"⿳一⬚一",u8"𠀕"},
        {u8"⿳一⬚一",u8"𠀜"},{u8"⿳一⬚一",u8"𠀥"},{u8"⿳一⬚一",u8"𠄣"},
        {u8"⿳一⬚一",u8"𡉙"},{u8"⿳一⬚一",u8"𢀑"},{u8"⿳一⬚一",u8"𢀓"},
        {u8"⿳一⬚一",u8"𢀚"},{u8"⿳一⬚一",u8"𢒄"},{u8"⿳一⬚一",u8"𢒅"},
        {u8"⿳一⿻[r,r,l,l]丨#(◝◞-◜-◟)一",u8"𢀓"},
        {u8"⿲丨⿱⿰王王斗亅",u8"鬦"},
        {u8"⿳一⿰日丨一",u8"\uE645"},
        {u8"⿶⿲甲乙丙丁",u8"\uE643"},
        {u8"⿵鬥斗",u8"\uE646"},{u8"⿷工日",u8"\uE647"},{u8"⿼工日",u8"\uE648"},
        {u8"⿱一⬚",u8"牙"},{u8"⿱一⿰丿⬚",u8"牙"},
        {u8"⿸厂⿱⬚⬚",u8"厊"},{u8"⿸厂⿱一⬚",u8"厊"}
    };
    for(const auto& test: positives) {
        if(!Match(db,test.query,test.glyph)) {
            std::cerr << test.query << " -> " << test.glyph << '\n';
            return Fail("An overlap layout view was missed.");
        }
        const std::string search = std::string("<search=")+test.query+">";
        if(!Match(db,search.c_str(),test.glyph)) return Fail("Component search missed an overlap view.");
    }
    const Case negatives[] = {{u8"⿱⿻⺊人⬚",u8"桌"},{u8"⿳日⿻屮人d⬚",u8"𣊻"},
        {u8"⿱一⬚",u8"\uE644"},{u8"⿱⬚⬚",u8"\uE619"}};
    for(const auto& test: negatives)
        if(Match(db,test.query,test.glyph)) {
            std::cerr << test.query << " unexpectedly matched " << test.glyph << '\n';
            return Fail("An overlap view selected an invalid branch, curve, or suffix.");
        }
    if(!Match(db,u8"⿱<var=a>⿱乙⿻<var=a>丁",u8"\uE613") ||
        Match(db,u8"⿱<var=a>⿱乙⿻<var=a>丁",u8"\uE614"))
        return Fail("Overlap views lost shared-variable bindings.");
    IDSqueryOptions constrained;
    constrained.overlapMatchMode = IDS_OVERLAP_MATCH_CONSTRAINED;
    if(Match(db,u8"⿱人⬚",u8"金",constrained) || Match(db,u8"⿱人⬚",u8"\uE610",constrained) ||
        !Match(db,u8"⿻[1:]全丷",u8"\uE610",constrained))
        return Fail("Overlap layout matching bypassed constrained matrix mode.");
    IDSqueryOptions ignored;
    ignored.filter.ignoreOverlayStructure = true;
    if(Match(db,u8"<search=⿱人⬚>",u8"金",ignored)) return Fail("Overlay filtering was bypassed by a view.");
    if(Match(db,u8"<search=土>",u8"\uE615")) return Fail("An overlap view discarded a foreign HV origin.");
    if(Match(db,u8"<search=士>",u8"金") || Match(db,u8"<search=士>",u8"全") ||
        Match(db,u8"⿳人⬚一",u8"金",constrained) || Match(db,u8"⿳人⬚一",u8"𠉓",constrained) ||
        Match(db,u8"<search=⿳人⬚一>",u8"𠉓",ignored))
        return Fail("Nested overlap splitting bypassed identity or mode restrictions.");
    IDSqueryOptions strict;
    strict.strictEnclosureMatch = true;
    if(Match(db,u8"⿲丨⿱甲乙亅",u8"\uE640") || Match(db,u8"⿳一⿰甲乙一",u8"\uE641") ||
        Match(db,u8"⿲甲⿱丁乙丙",u8"\uE642") || Match(db,u8"⿳一⬚一",u8"亙",strict))
        return Fail("Multi-layer views bypassed ternary frame conditions or inference direction.");
    if(Match(db,u8"⿳人⬚一",u8"𤥓",strict) || Match(db,u8"⿳人⬚一",u8"𤫆",strict) ||
        Match(db,u8"⿳人⬚一",u8"\uE630") || Match(db,u8"⿳人⬚一",u8"\uE631") ||
        Match(db,u8"⿳人⬚一",u8"\uE632") || Match(db,u8"⿳人⬚一",u8"\uE636"))
        return Fail("Parent HV completion bypassed position, origin, stroke, suffix or strict-mode conditions.");
    if(Match(db,u8"⿸厂⿱⬚⬚",u8"𠩘") || Match(db,u8"<search=⿸厂⿱⬚⬚>",u8"𠩘") ||
        Match(db,u8"⿱⬚⬚",u8"夾") || !Match(db,u8"⿱⬚⬚",u8"夾y") ||
        Match(db,u8"⿱⬚⬚",u8"\uE622") || Match(db,u8"⿱⬚⬚",u8"\uE623") ||
        Match(db,u8"⿸厂⿱⬚⬚",u8"厊",constrained) ||
        Match(db,u8"⿸厂⿱⬚⬚",u8"厊",strict) ||
        Match(db,u8"<search=⿸厂⿱⬚⬚>",u8"厊",ignored))
        return Fail("An overlap wrapper view bypassed suffix, origin, curve or mode restrictions.");
    for(const auto& test: positives) {
        IDSOwner query = ParseIDSOwned(test.query);
        const auto details = db.MatchDetailed(query.get());
        const auto found = std::find_if(details.begin(),details.end(),[&](const IDSMatchDetail& d) {
            return d.glyph == Ideograph(test.glyph);
        });
        if(found == details.end() || found->matchPaths.empty()) return Fail("An overlap view lost match paths.");
        if(std::none_of(found->matchPaths.begin(),found->matchPaths.end(),[](const IDSMatchPath& p) {
               return p.path != "/";
           })) {
            std::cerr << test.query << " -> " << test.glyph << " in " << found->matchedIDS << '\n';
            std::cerr << "kind=" << found->matchKind << " source=" << found->matchSource << '\n';
            for(const auto& syntax: db.GetEquivalentQueries(query.get())) std::cerr << "eq=" << syntax << '\n';
            return Fail("An overlap view only reported the root path.");
        }
        for(const auto& path: found->matchPaths)
            if(!ValidPath(db,found->matchedIDS,path.path)) {
                std::cerr << test.glyph << ": " << path.path << " in " << found->matchedIDS << '\n';
                return Fail("An overlap match path does not refer to the original IDS tree.");
            }
    }
    // 同一数据库、同一选项分别走预编译和旧模式；不仅比结果，还比公开的路径及原因。
    size_t componentViewHits = 0;
    const char* planQueries[] = {u8"⿳一⬚一",u8"⿳人⬚一",u8"⿴二⬚",u8"⿴行⬚",u8"⿸厂⿱⬚⬚",
        u8"⿵鬥斗",u8"<search=⿳一⬚一>",u8"⿳<var=a>⬚<var=a>",u8"⿰<any=一,丨>⬚",
        u8"⿰韦⬚",u8"<search=一,一,一>",u8"<search=士>",
        u8"⿳一⿻[r,r,l,l]丨#(◝◞-◜-◟)一",u8"<search=⿳人⬚一>"};
    for(const char* text: planQueries) {
        IDSOwner expression = ParseIDSOwned(text);
        for(int mode = 0; mode < 4; ++mode) {
            IDSQueryProfile compiledProfile, legacyProfile;
            IDSqueryOptions compiled;
            compiled.strictEnclosureMatch = mode == 1;
            compiled.overlapMatchMode = mode == 2 ? IDS_OVERLAP_MATCH_CONSTRAINED : IDS_OVERLAP_MATCH_IGNORE;
            compiled.filter.ignoreOverlayStructure = mode == 3;
            compiled.profile = &compiledProfile;
            IDSqueryOptions legacy = compiled;
            legacy.precompileQueryPlan = false;
            legacy.cacheComponentViews = false;
            legacy.profile = &legacyProfile;
            const auto actual = db.MatchDetailed(expression.get(),compiled);
            const auto expected = db.MatchDetailed(expression.get(),legacy);
            componentViewHits += compiledProfile.componentViewHits;
            if(actual.size() != expected.size()) {
                std::cerr << text << " mode=" << mode << " planned=" << actual.size() << " legacy=" << expected.size() << '\n';
                return Fail("Query plan changed the result set.");
            }
            if(legacyProfile.queryPlanEntries != 0 || legacyProfile.queryPlanHits != 0)
                return Fail("Legacy comparison unexpectedly used a compiled query plan.");
            if(legacyProfile.componentViewEntries != 0 || legacyProfile.componentViewHits != 0)
                return Fail("Legacy comparison unexpectedly used cached component views.");
            if(compiledProfile.databaseWriteAttempts != 0 || legacyProfile.databaseWriteAttempts != 0)
                return Fail("A read-only query attempted to write the database.");
            if(mode == 0 && std::string(text) == u8"⿴二⬚" &&
                (compiledProfile.queryPlanEntries == 0 || compiledProfile.queryPlanViews == 0 ||
                    (compiledProfile.queryPlanHits == 0 && compiledProfile.preparedMatches == 0)))
                return Fail("A fixed enclosure query did not use precompiled views.");
            if(mode == 0 && std::string(text) == u8"⿳人⬚一" && compiledProfile.queryPlanHits != 0)
                return Fail("An unchanged terminal HV query used an unhelpful compiled plan.");
            for(const auto& before: expected) {
                const auto found = std::find_if(actual.begin(),actual.end(),[&](const IDSMatchDetail& d) {
                    return d.glyph == before.glyph;
                });
                if(found == actual.end() || found->matchedIDS != before.matchedIDS || found->rawIDS != before.rawIDS ||
                    found->matchKind != before.matchKind || found->matchSource != before.matchSource ||
                    found->preprocessRules != before.preprocessRules || found->matchPaths.size() != before.matchPaths.size())
                    return Fail("Query plan changed a match detail.");
                for(size_t i = 0; i < before.matchPaths.size(); ++i) {
                    const auto& a = found->matchPaths[i];
                    const auto& b = before.matchPaths[i];
                    if(a.kind != b.kind || a.index != b.index || a.queryExpressionIndex != b.queryExpressionIndex ||
                        a.queryPath != b.queryPath || a.path != b.path) {
                        std::cerr << text << " -> " << before.glyph.toString() << '\n';
                        return Fail("Query plan changed an equivalent-expression index or match path.");
                    }
                }
            }
        }
    }
    if(componentViewHits == 0) return Fail("Repeated named components did not reuse their views.");
    {
        IDSOwner fixed = ParseIDSOwned(u8"⿴二⬚");
        IDSQueryProfile cold, warm, changed;
        IDSqueryOptions options;
        options.precompileQueryPlan = false;
        options.prepareStructureViews = false;
        options.profile = &cold;
        const auto before = db.MatchQuery(fixed.get(),options);
        options.profile = &warm;
        if(db.MatchQuery(fixed.get(),options) != before || warm.componentViewHits == 0 || warm.componentViewEntries != 0)
            return Fail("Component views were not retained across queries.");
        db.config.misc.symFallback = !db.config.misc.symFallback;
        options.profile = &changed;
        db.MatchQuery(fixed.get(),options);
        if(changed.componentViewEntries == 0)
            return Fail("Relevant configuration changes did not invalidate component views.");
        db.config.misc.symFallback = !db.config.misc.symFallback;
    }
    {
        IDSqueryOptions prepared;
        IDSQueryProfile buildProfile, queryProfile;
        prepared.profile = &buildProfile;
        db.PrepareComponentViewCache(prepared);
        prepared.profile = &queryProfile;
        IDSOwner expression = ParseIDSOwned(u8"⿳一⬚一");
        const auto actual = db.MatchQuery(expression.get(),prepared);
        IDSqueryOptions legacy = prepared;
        legacy.prepareStructureViews = false;
        legacy.profile = nullptr;
        if(actual != db.MatchQuery(expression.get(),legacy) || queryProfile.preparedMatches == 0 ||
            queryProfile.preparedViewsBuildUs != 0)
            return Fail("Prepared candidate views were not reused as a query-only match stage.");
        IDSQueryProfile changed;
        db.config.misc.symFallback = !db.config.misc.symFallback;
        prepared.profile = &changed;
        db.MatchQuery(expression.get(),prepared);
        if(changed.preparedViewEntries == 0)
            return Fail("Configuration changes did not rebuild prepared candidate views.");
        db.config.misc.symFallback = !db.config.misc.symFallback;
        bool cancelled = false;
        try {
            db.PrepareComponentViewCache(prepared,[](int progress) {
                if(progress > 0) throw std::runtime_error("cancel prepared-view fixture");
            });
        } catch(const std::runtime_error&) { cancelled = true; }
        prepared.profile = nullptr;
        if(!cancelled || db.MatchQuery(expression.get(),prepared) != actual)
            return Fail("Interrupted view preparation leaked partial state into the next query.");
    }
    IDSOwner query = ParseIDSOwned(u8"⿱人⬚");
    IDSqueryOptions noPaths;
    noPaths.trackMatchPaths = false;
    for(const auto& detail: db.MatchDetailed(query.get(),noPaths))
        if(!detail.matchPaths.empty()) return Fail("Optional overlap path tracing was not disabled.");
    {
        sqlite3* cache = nullptr;
        if(sqlite3_open("db/overlay-layout.sqlite",&cache) != SQLITE_OK) return Fail("Could not open overlay cache fixture.");
        const int updated = sqlite3_exec(cache,
            u8"UPDATE query_ids_entries SET ids_text='▤[丨=0:1,十=0:2](丨一)' "
            u8"WHERE glyph_id=(SELECT id FROM glyphs WHERE glyph_key='丄');"
            u8"UPDATE query_ids_entries SET ids_text='▥[丨=0:1,十=0:2](丨一)' "
            u8"WHERE glyph_id=(SELECT id FROM glyphs WHERE glyph_key='⺊');",nullptr,nullptr,nullptr);
        sqlite3_close(cache);
        if(updated != SQLITE_OK) return Fail("Could not install annotated overlap cache fixture.");
        IDSdatabase reloaded("overlay-layout");
        if(!Match(reloaded,u8"⿱人⬚",u8"金") || !Match(reloaded,u8"⿱屯二",u8"𠄤") ||
            !Match(reloaded,u8"⿸厂⿱⬚⬚",u8"厊") || Match(reloaded,u8"⿸厂⿱⬚⬚",u8"𠩘") ||
            !Match(reloaded,u8"⿳艹⿻⿰丨⺊⿱一⺕一",u8"𦱥"))
            return Fail("Overlay views required a database reimport.");
        // 模拟旧版本缓存：加载时必须重建误标来源，并保留原始定义。
        if(sqlite3_open("db/overlay-layout.sqlite",&cache) != SQLITE_OK) return Fail("Could not open legacy HV cache.");
        const int legacy = sqlite3_exec(cache,
            "UPDATE metadata SET value='5' WHERE key='hv_cache_version';",nullptr,nullptr,nullptr);
        sqlite3_close(cache);
        if(legacy != SQLITE_OK) return Fail("Could not mark legacy HV cache.");
        const auto rawBefore = reloaded.GetRawIDSOwned(Ideograph(u8"丄"));
        IDSdatabase upgraded("overlay-layout");
        for(const char* glyph: {u8"丄",u8"⺊"})
            for(const auto& cached: upgraded.GetIDSOwned(Ideograph(glyph)))
                if(cached->toString().find(u8"十=") != std::string::npos)
                    return Fail("Legacy HV origin annotations were not rebuilt.");
        const auto rawAfter = upgraded.GetRawIDSOwned(Ideograph(u8"丄"));
        if(rawBefore.size() != rawAfter.size() || rawAfter.empty() ||
            rawBefore.front()->toString() != rawAfter.front()->toString())
            return Fail("HV cache migration changed the raw IDS.");
        for(const char* glyph: {u8"企",u8"佱",u8"金",u8"𠉓"})
            if(!Match(upgraded,u8"⿳人⬚一",glyph)) return Fail("Migrated HV cache missed the bottom horizontal view.");
        if(sqlite3_open("db/overlay-layout.sqlite",&cache) != SQLITE_OK) return Fail("Could not verify cache migration.");
        sqlite3_stmt* version = nullptr;
        const bool current = sqlite3_prepare_v2(cache,"SELECT value FROM metadata WHERE key='hv_cache_version'",
            -1,&version,nullptr) == SQLITE_OK && sqlite3_step(version) == SQLITE_ROW &&
            std::string(reinterpret_cast<const char*>(sqlite3_column_text(version,0))) == "6";
        sqlite3_finalize(version);
        sqlite3_close(cache);
        if(!current) return Fail("Rebuilt HV cache version was not persisted.");
    }
    {
        IDSOwner fixed = ParseIDSOwned(u8"⿰一⬚");
        db.MatchQuery(fixed.get());
        std::ofstream source("db/component-view-private.dat");
        source << u8"\uE650\t⿱甲乙\n";
        source.close();
        if(db.ImportPrivateDB("db/component-view-private.dat") != 0)
            return Fail("Could not import the component-view invalidation fixture.");
        IDSQueryProfile imported;
        IDSqueryOptions options;
        options.profile = &imported;
        options.precompileQueryPlan = false;
        db.MatchQuery(fixed.get(),options);
        if(imported.componentViewEntries == 0)
            return Fail("Private import did not invalidate retained component views.");
        std::remove("db/component-view-private.dat");
    }
    std::remove("db/overlay-layout.dat");
    std::remove("db/overlay-layout.sqlite");
    {
        std::remove("db/overlay-cycle.sqlite");
        {
            std::ofstream source("db/overlay-cycle.dat");
            source << u8"一\t#(H)\n丨\t#(S)\n丄\t⿱丨一\n"
                u8"\uE624\t⿻\uE625丷\n\uE625\t⿻\uE624丷\n\uE626\t⿻丄丷\n";
        }
        IDSdatabase cyclic("overlay-cycle");
        if(cyclic.ImportDB("db/overlay-cycle.dat") != 0) return Fail("Could not import cyclic overlap fixture.");
        if(Match(cyclic,u8"⿱⬚一",u8"\uE624") || Match(cyclic,u8"⿱⬚一",u8"\uE625") ||
            !Match(cyclic,u8"⿱⬚一",u8"\uE626"))
            return Fail("Cyclic overlap views did not terminate or leaked recursion state.");
        IDSOwner recursiveQuery = ParseIDSOwned(u8"⿱\uE624⬚");
        IDSQueryProfile recursiveProfile;
        IDSqueryOptions planned;
        planned.profile = &recursiveProfile;
        IDSqueryOptions legacy;
        legacy.precompileQueryPlan = false;
        legacy.cacheComponentViews = false;
        const auto recursivePlanned = cyclic.MatchQuery(recursiveQuery.get(),planned);
        const auto recursiveLegacy = cyclic.MatchQuery(recursiveQuery.get(),legacy);
        if(recursivePlanned != recursiveLegacy || recursiveProfile.queryPlanFallbacks == 0)
            return Fail("An incomplete recursive query plan was reused as a negative result.");
        std::remove("db/overlay-cycle.dat");
        std::remove("db/overlay-cycle.sqlite");
    }
    {
        // 精确交叠式的完整改写必须真正入缓存；相同表达式在另一个字形中复用时仍须重定位来源。
        std::remove("db/component-rewrites.sqlite");
        std::ofstream source("db/component-rewrites.dat");
        source << u8"一\t#(H)\n丨\t#(S)\n工\t⿳一丨一\n"
            u8"𢀓\t⿻[r,r,l,l]工#(◝◞-◜-◟)\n"
            u8"\uE650\t⿻[r,r,l,l]工#(◝◞-◜-◟)\n";
        source.close();
        IDSdatabase rewritten("component-rewrites");
        if(rewritten.ImportDB("db/component-rewrites.dat") != 0)
            return Fail("Could not import the complete rewrite fixture.");
        IDSOwner expression = ParseIDSOwned(u8"⿳一⿻[r,r,l,l]丨#(◝◞-◜-◟)一");
        IDSqueryOptions legacy;
        legacy.precompileQueryPlan = false;
        legacy.cacheComponentViews = false;
        const auto expected = rewritten.MatchDetailed(expression.get(),legacy);
        IDSQueryProfile cold, warm;
        IDSqueryOptions cached;
        cached.precompileQueryPlan = false;
        cached.profile = &cold;
        const auto first = rewritten.MatchDetailed(expression.get(),cached);
        cached.profile = &warm;
        const auto second = rewritten.MatchDetailed(expression.get(),cached);
        if(expected.size() != 2 || first.size() != 2 || second.size() != 2 ||
            (cold.componentViewRootEntries == 0 && cold.componentViewRootHits == 0) ||
            warm.componentViewRootHits == 0)
            return Fail("The complete curved-overlay rewrite was not stored and reused.");
        for(const auto& result: {&first,&second})
            for(size_t i = 0; i < expected.size(); ++i) {
                const auto& a = (*result)[i];
                const auto& b = expected[i];
                if(!(a.glyph == b.glyph) || a.matchedIDS != b.matchedIDS || a.rawIDS != b.rawIDS ||
                    a.matchKind != b.matchKind || a.matchSource != b.matchSource ||
                    a.preprocessRules != b.preprocessRules || a.matchPaths.size() != b.matchPaths.size())
                    return Fail("Materialized rewrites changed match details.");
                for(size_t p = 0; p < b.matchPaths.size(); ++p) {
                    const auto& x = a.matchPaths[p];
                    const auto& y = b.matchPaths[p];
                    if(x.kind != y.kind || x.index != y.index || x.queryExpressionIndex != y.queryExpressionIndex ||
                        x.path != y.path || x.queryPath != y.queryPath || !ValidPath(rewritten,a.matchedIDS,x.path))
                        return Fail("A reused complete rewrite lost its original source path.");
                }
            }
        cached.overlapMatchMode = IDS_OVERLAP_MATCH_CONSTRAINED;
        if(!rewritten.MatchQuery(expression.get(),cached).empty())
            return Fail("Materialized overlap views bypassed constrained matching.");
        std::remove("db/component-rewrites.dat");
        std::remove("db/component-rewrites.sqlite");
    }
    {
        std::remove("db/definition-lookup.sqlite");
        std::ofstream source("db/definition-lookup.dat");
        source << u8"一\t#(H)\n丨\t#(S)\n甲C\t⿱一丨\n甲G\t⿰一丨\n"
            u8"丙C\t⿱丨一\n丙G\t⿰丨一\n";
        source.close();
        IDSdatabase lookup("definition-lookup");
        if(lookup.ImportDB("db/definition-lookup.dat") != 0) return Fail("Could not import the definition lookup fixture.");
        lookup.config.fuzzyMatch.localeSuffixFallbackOrder = {"C"};
        auto c = lookup.GetIDSOwned(Ideograph(u8"甲"));
        lookup.config.fuzzyMatch.localeSuffixFallbackOrder = {"G"};
        auto g = lookup.GetIDSOwned(Ideograph(u8"甲"));
        if(c.size() != 1 || g.size() != 1 || c[0]->toString() == g[0]->toString())
            return Fail("Changing locale order reused stale definition results.");
        lookup.config.fuzzyMatch.localeSuffixFallbackOrder = {"C=G"};
        if(lookup.GetIDSOwned(Ideograph(u8"甲")).size() != 2 || lookup.GetIDSOwned(Ideograph(u8"甲"),true).size() != 2)
            return Fail("Same-level locale definitions were not retained by the lookup cache.");
        lookup.config.fuzzyMatch.localeSuffixFallbackOrder.clear();
        if(lookup.GetIDSOwned(Ideograph(u8"丙"),false,false).size() != 2 ||
            !lookup.GetIDSOwned(Ideograph(u8"丙"),false,true).empty())
            return Fail("Fallback and no-fallback lookups shared an incorrect cache entry.");
        if(!lookup.GetIDSOwned(Ideograph(u8"\uE6F0")).empty()) return Fail("Missing fixture glyph unexpectedly had a definition.");
        std::ofstream privateSource("db/definition-private.dat");
        privateSource << u8"\uE6F0\t⿱一一\n";
        privateSource.close();
        int blocked = 0;
        bool attempted = false;
        lookup.PrepareComponentViewCache({},[&](int progress) {
            if(progress > 0 && !attempted) {
                attempted = true;
                blocked = lookup.ImportPrivateDB("db/definition-private.dat");
            }
        });
        if(!attempted || blocked == 0 || !lookup.GetIDSOwned(Ideograph(u8"\uE6F0")).empty())
            return Fail("Import was not blocked before mutation during read-only preparation.");
        if(lookup.ImportPrivateDB("db/definition-private.dat") != 0 ||
            lookup.GetIDSOwned(Ideograph(u8"\uE6F0")).empty())
            return Fail("Private import failed to invalidate a cached missing definition or release the write guard.");
        std::remove("db/definition-lookup.dat");
        std::remove("db/definition-private.dat");
        std::remove("db/definition-lookup.sqlite");
    }
    {
        std::remove("db/persistent-views.sqlite");
        std::ofstream source("db/persistent-views.dat");
        source << u8"一\t#(H)\n丨\t#(S)\n工\t⿳一丨一\n"
            u8"\uE6D0\t⿰丨⿳一丨一\n\uE6D1\t⿰丨⿻[r,r,l,l]工#(◝◞-◜-◟)\n"
            u8"\uE6D2\t⿰丨⿱一丨\n〢\t⿰丨丨\n\uE6D3\t⿰一⿲丨一丨\n"
            u8"\uE6D4\t⿰⿳一丨一丨\n";
        source.close();
        IDSdatabase original("persistent-views",IDSdbOpenMode::StartEmpty);
        if(original.ImportDB("db/persistent-views.dat") != 0) return Fail("Could not persist structure view fixture.");
        IDSOwner query = ParseIDSOwned(u8"⿰⬚⿳一⬚一");
        IDSqueryOptions legacy;
        legacy.cacheComponentViews = false;
        legacy.precompileQueryPlan = false;
        const auto expected = original.MatchDetailed(query.get(),legacy);
        if(expected.size() != 2) return Fail("Unexpected legacy nested view result.");
        IDSdatabase reopened("persistent-views");
        IDSQueryProfile ordinaryProfile;
        IDSqueryOptions ordinaryOptions;
        ordinaryOptions.profile = &ordinaryProfile;
        IDSOwner ordinary = ParseIDSOwned(u8"⿰工⬚");
        if(!reopened.PreparePersistentComponentViewCache(ordinary.get(),ordinaryOptions))
            return Fail("Could not prepare ordinary query.");
        reopened.MatchQuery(ordinary.get(),ordinaryOptions);
        if(ordinaryProfile.preparedViewsLoaded != 0 || ordinaryProfile.preparedViewsBuildUs != 0)
            return Fail("An ordinary query unnecessarily loaded the whole persistent view cache.");
        IDSQueryProfile loaded;
        IDSqueryOptions cached;
        cached.profile = &loaded;
        const auto actual = reopened.MatchDetailed(query.get(),cached);
        if(actual.size() != expected.size() || loaded.preparedViewsLoaded == 0 || loaded.preparedMatches == 0 ||
            loaded.preparedViewsBuildUs != 0 || loaded.databaseWriteAttempts != 0)
            return Fail("Nested matching did not load and use persistent views without rebuilding or writing.");
        IDSOwner leftQuery = ParseIDSOwned(u8"⿰⿳一⬚一⬚");
        const auto leftExpected = original.MatchDetailed(leftQuery.get(),legacy);
        IDSQueryProfile leftProfile;
        auto leftOptions = cached;
        leftOptions.profile = &leftProfile;
        const auto leftActual = reopened.MatchDetailed(leftQuery.get(),leftOptions);
        if(leftActual.size() != leftExpected.size() || leftActual.empty() || leftProfile.preparedMatches == 0)
            return Fail("Left-nested structure views did not preserve results or use the cache.");
        for(size_t i = 0; i < leftActual.size(); ++i) {
            const auto& a = leftActual[i];
            const auto& b = leftExpected[i];
            if(!(a.glyph == b.glyph) || a.matchedIDS != b.matchedIDS || a.rawIDS != b.rawIDS ||
                a.preprocessRules != b.preprocessRules || a.matchPaths.size() != b.matchPaths.size())
                return Fail("Left-nested structure views changed match details.");
            for(size_t p = 0; p < a.matchPaths.size(); ++p)
                if(a.matchPaths[p].kind != b.matchPaths[p].kind || a.matchPaths[p].path != b.matchPaths[p].path ||
                    a.matchPaths[p].queryPath != b.matchPaths[p].queryPath ||
                    a.matchPaths[p].queryExpressionIndex != b.matchPaths[p].queryExpressionIndex)
                    return Fail("Left-nested structure views changed path provenance.");
        }
        if(!Match(reopened,u8"⿰⬚⿴〢⬚",u8"\uE6D3",legacy) ||
            !Match(reopened,u8"⿰⬚⿴〢⬚",u8"\uE6D3",cached))
            return Fail("Static nesting blocked a query-side same-axis enclosure expansion.");
        for(size_t i = 0; i < expected.size(); ++i) {
            const auto& a = actual[i];
            const auto& b = expected[i];
            if(!(a.glyph == b.glyph) || a.matchedIDS != b.matchedIDS || a.rawIDS != b.rawIDS ||
                a.preprocessRules != b.preprocessRules || a.matchPaths.size() != b.matchPaths.size())
                return Fail("Persisted nested views changed the result details.");
            for(size_t p = 0; p < a.matchPaths.size(); ++p)
                if(a.matchPaths[p].kind != b.matchPaths[p].kind || a.matchPaths[p].path != b.matchPaths[p].path ||
                    a.matchPaths[p].queryPath != b.matchPaths[p].queryPath ||
                    a.matchPaths[p].queryExpressionIndex != b.matchPaths[p].queryExpressionIndex)
                    return Fail("Persisted nested views changed path provenance.");
        }
        IDSQueryProfile strict;
        cached.profile = &strict;
        cached.overlapMatchMode = IDS_OVERLAP_MATCH_CONSTRAINED;
        if(!reopened.PreparePersistentComponentViewCache(cached) || strict.preparedViewEntries == 0 ||
            reopened.MatchQuery(query.get(),cached) != original.MatchQuery(query.get(),[&]() {
                auto options = legacy;
                options.overlapMatchMode = IDS_OVERLAP_MATCH_CONSTRAINED;
                return options;
            }())) return Fail("Persistent views were reused across incompatible modes.");
        sqlite3* connection = nullptr;
        if(sqlite3_open("db/persistent-views.sqlite",&connection) != SQLITE_OK)
            return Fail("Could not open persisted views for corruption test.");
        const int corrupted = sqlite3_exec(connection,"UPDATE component_views SET ids_text='(' WHERE id=(SELECT MIN(id) FROM component_views)",nullptr,nullptr,nullptr);
        sqlite3_close(connection);
        if(corrupted != SQLITE_OK) return Fail("Could not corrupt disposable view fixture.");
        IDSdatabase recovered("persistent-views");
        if(!recovered.PreparePersistentComponentViewCache(cached) ||
            recovered.MatchQuery(query.get(),cached) != reopened.MatchQuery(query.get(),cached))
            return Fail("Corrupt derived views were not safely rebuilt.");
        std::remove("db/persistent-views.dat");
        std::remove("db/persistent-views.sqlite");
    }
    {
        std::remove("db/fixed-glyph-memo.sqlite");
        std::ofstream source("db/fixed-glyph-memo.dat");
        source << u8"一\t#(H)\n丨\t#(S)\n甲\t⿱一丨\n乙\t⿳一丨一\n"
            u8"\uE6C0\t⿰丨甲\n\uE6C1\t⿰一甲\n\uE6C2\t⿰甲甲\n"
            u8"\uE6C3\t⿰丨乙\n\uE6C4\t⿰一乙\n"
            u8"\uE6B0\t\uE6B0\n\uE6B0r\t⿳一丨一\n\uE6B1\t⿰丨\uE6B0\n";
        source.close();
        IDSdatabase memoized("fixed-glyph-memo",IDSdbOpenMode::StartEmpty);
        if(memoized.ImportDB("db/fixed-glyph-memo.dat") != 0) return Fail("Could not import fixed-match fixture.");
        IDSOwner query = ParseIDSOwned(u8"⿰⬚⿳一⬚一");
        IDSqueryOptions legacy;
        legacy.cacheComponentViews = false;
        legacy.precompileQueryPlan = false;
        const auto expected = memoized.MatchQuery(query.get(),legacy);
        IDSqueryOptions cached;
        IDSQueryProfile profile;
        cached.profile = &profile;
        if(expected.size() != 2 || memoized.MatchQuery(query.get(),cached) != expected || profile.fixedGlyphMemoHits == 0)
            return Fail("Independent fixed-glyph matches were not safely memoized.");
        memoized.config.misc.suffixRisAltForm = true;
        if(!Match(memoized,u8"⿰⬚⿳一⬚一",u8"\uE6B1",legacy) ||
            !Match(memoized,u8"⿰⬚⿳一⬚一",u8"\uE6B1",cached))
            return Fail("A basic glyph shortcut ignored a structural r variant.");
        IDSOwner variable = ParseIDSOwned(u8"⿰⬚⿳一<var=a>一");
        if(memoized.MatchQuery(variable.get(),cached) != memoized.MatchQuery(variable.get(),legacy))
            return Fail("Fixed-match memoization affected variable bindings.");
        std::remove("db/fixed-glyph-memo.dat");
        std::remove("db/fixed-glyph-memo.sqlite");
    }
    {
        std::remove("db/stroke-wildcards.sqlite");
        std::ofstream source("db/stroke-wildcards.dat");
        source << u8"\uE690\t#(HSP)\n\uE691\t#(㇇㇉)\n\uE692\t#(-㇇)\n";
        source.close();
        IDSdatabase strokes("stroke-wildcards",IDSdbOpenMode::StartEmpty);
        if(strokes.ImportDB("db/stroke-wildcards.dat") != 0) return Fail("Could not import stroke wildcard fixture.");
        if(!Match(strokes,u8"#(*)",u8"\uE690") || !Match(strokes,u8"#(*)",u8"\uE692") ||
            Match(strokes,u8"#(*)",u8"\uE691") || !Match(strokes,u8"#(%)",u8"\uE691") ||
            !Match(strokes,u8"#(H%)",u8"\uE690") || Match(strokes,u8"#(S%)",u8"\uE690"))
            return Fail("Stroke sequence wildcard matching failed.");
        std::ofstream invalid("db/stroke-wildcards-private.dat");
        invalid << u8"\uE693\t#(%)\n";
        invalid.close();
        if(strokes.ImportPrivateDB("db/stroke-wildcards-private.dat") == 0)
            return Fail("A query-only stroke wildcard was imported as IDS data.");
        std::remove("db/stroke-wildcards.dat");
        std::remove("db/stroke-wildcards-private.dat");
        std::remove("db/stroke-wildcards.sqlite");
    }
    {
        std::remove("db/shared-graph.sqlite");
        std::ofstream source("db/shared-graph.dat");
        source << u8"一\t#(H)\n一t\t{一}#(T)\n丨\t#(S)\n人\t#(-丿乀)\n二\t⿱一一\n〢\t⿰丨丨\n"
            u8"甲\t⿳一丨一\n乙\t⿲丨一丨\n"
            u8"\uE694\t⿰甲甲\n\uE695\t⿱乙乙\n\uE696\t⿰甲一\n"
            u8"\uE697\t⿰⿱人丨甲\n\uE698\t⿱⿰人丨乙\n"
            u8"\uE699\t⿰⿳一丨一t甲\n";
        source.close();
        IDSdatabase graph("shared-graph",IDSdbOpenMode::StartEmpty);
        if(graph.ImportDB("db/shared-graph.dat",IDSDB_YIBAI) != 0) return Fail("Could not import shared graph fixture.");
        for(const auto* expression: {u8"⿰⿳一⬚一⿳一⬚一",u8"⿱⿲丨⬚丨⿲丨⬚丨"}) {
            IDSOwner query=ParseIDSOwned(expression);
            IDSqueryOptions legacy;
            legacy.precompileQueryPlan=false;
            legacy.cacheComponentViews=false;
            const auto expected=graph.MatchDetailed(query.get(),legacy);
            IDSQueryProfile profile;
            IDSqueryOptions shared;
            shared.profile=&profile;
            const auto actual=graph.MatchDetailed(query.get(),shared);
            if(expected.empty() || actual.size()!=expected.size() || profile.equivalentQueries<2 ||
                profile.visitedGlyphs>20) {
                std::cerr << expression << " expected=" << expected.size() << " actual=" << actual.size()
                    << " alternatives=" << profile.equivalentQueries << " visited=" << profile.visitedGlyphs << '\n';
                return Fail("Shared structural graph failed horizontal/vertical single-pass execution.");
            }
            for(size_t i=0;i<actual.size();++i) {
                const auto& a=actual[i]; const auto& b=expected[i];
                if(!(a.glyph==b.glyph) || a.matchedIDS!=b.matchedIDS || a.rawIDS!=b.rawIDS ||
                    a.preprocessRules!=b.preprocessRules || a.matchPaths.size()!=b.matchPaths.size())
                    return Fail("Shared structural graph changed details.");
                for(size_t p=0;p<a.matchPaths.size();++p)
                    if(a.matchPaths[p].path!=b.matchPaths[p].path || a.matchPaths[p].queryPath!=b.matchPaths[p].queryPath ||
                        a.matchPaths[p].queryExpressionIndex!=b.matchPaths[p].queryExpressionIndex)
                        return Fail("Shared structural graph changed path provenance.");
            }
        }
        for(const auto* expression: {u8"⿱一⬚",u8"⿱⬚一",u8"⿰丨⬚",u8"⿰⬚丨",
                u8"⿰⿱人⬚⿳一⬚一",u8"⿱⿰⬚丨⿲丨⬚丨",u8"⿱⬚⬚"}) {
            IDSOwner query=ParseIDSOwned(expression);
            IDSqueryOptions legacy;
            legacy.precompileQueryPlan=false;
            legacy.cacheComponentViews=false;
            if(graph.MatchQuery(query.get())!=graph.MatchQuery(query.get(),legacy))
                return Fail("Open terminal HV matching changed the result set.");
        }
        const auto beforeRebuild=graph.MatchQuery(ParseIDSOwned(u8"⿰⿳一⬚一⿳一⬚一").get());
        if(!Match(graph,u8"<all=⿰⬚⬚,⿰甲甲>",u8"\uE694") ||
            Match(graph,u8"<all=⿰甲甲,⿱⬚⬚>",u8"\uE694") ||
            Match(graph,u8"<all=⿰甲甲,<except=甲>>",u8"\uE694") ||
            !Match(graph,u8"⿰<all=甲,⿳一⬚一>甲",u8"\uE694") ||
            !Match(graph,u8"<search=<all=甲,⿳一⬚一>>",u8"\uE694"))
            return Fail("All-expression conjunction, exclusion or nesting failed.");
        for(const auto* invalid: {"<all=>","<all=甲,<except=乙>,<except=丙>>"})
            if(ParseIDSOwned(invalid)) return Fail("Invalid all-expression was accepted.");
        if(std::find(beforeRebuild.begin(),beforeRebuild.end(),Ideograph(u8"\uE699"))==beforeRebuild.end() ||
            Match(graph,u8"<search=一>",u8"一t"))
            return Fail("Structural suffix equivalence leaked into single-stroke search or missed a structure.");
        std::vector<IDSimportStage> rebuildStages;
        if(!graph.RebuildAllCaches({},[&](IDSimportStage stage){rebuildStages.push_back(stage);}) ||
            rebuildStages.empty() || rebuildStages.back()!=IDSimportStage::Complete ||
            graph.MatchQuery(ParseIDSOwned(u8"⿰⿳一⬚一⿳一⬚一").get())!=beforeRebuild ||
            graph.GetRawIDSOwned(Ideograph(u8"\uE697")).empty())
            return Fail("Rebuilding all derived caches changed raw data or query results.");
        IDSdatabase reopenedGraph("shared-graph");
        if(reopenedGraph.MatchQuery(ParseIDSOwned(u8"⿰⿳一⬚一⿳一⬚一").get())!=beforeRebuild)
            return Fail("Rebuilt caches were not persisted.");
        std::remove("db/shared-graph.dat");
        std::remove("db/shared-graph.sqlite");
    }
    {
        std::remove("db/named-compound.sqlite");
        std::ofstream source("db/named-compound.dat");
        source << u8"一\t#(H)(.);{一}#(T)(t)\n丨\t#(S)\n亅\t#(Sg)\n"
            u8"人\t#(-丿乀)(.);#(-丿丶)(d)\n十\t⿻丨一\n"
            u8"土\t⿱十一(.);⿱十一t(t)\n王\t⿱一土(.);⿱一土t(t)\n"
            u8"全\t⿱人王\n刂\t⿰丨亅\n𠛮\t⿰⿱人d王t刂\n";
        source.close();
        IDSdatabase named("named-compound",IDSdbOpenMode::StartEmpty);
        if(named.ImportDB("db/named-compound.dat",IDSDB_YIBAI)!=0 ||
            !Match(named,u8"⿰全刂",u8"𠛮"))
            return Fail("Local HV origins blocked a named compound definition.");
        IDSqueryOptions legacy;
        legacy.precompileQueryPlan=false;
        legacy.cacheComponentViews=false;
        if(!Match(named,u8"⿰全刂",u8"𠛮",legacy))
            return Fail("Uncached named compound matching lost suffix equivalence.");
        std::remove("db/named-compound.dat");
        std::remove("db/named-compound.sqlite");
    }
    {
        std::remove("db/normalization.sqlite");
        std::ofstream source("db/normalization.dat");
        source << u8"一\t#(H)\n一t\t{一}#(T)\n丨\t#(S)\n"
            u8"\uE6A0\t⿱一丨\n\uE6A1J\t⿱一丨\n"
            u8"\uE6A2\U000E0100C\t⿱一丨\n"
            u8"\uE6A3\t⿰一丨\t⿱一丨\n"
            u8"\uE6A4\t{\uE6A4}⿱一丨\n\uE6A0t\t⿱一t丨\n"
            u8"工\t⿳一丨一\n𢀓\t⿻[r,r,l,l]工#(◝◞-◜-◟)\n"
            u8"吂\t#(D)\n月\t#(S)\n凡\t#(H)\n贝\t#(P)\n儿\t#(N)\n"
            u8"𣎆\t⿱吂⿰月凡\n赢\t⿵𣎆贝\n木\t#(ABC)\n林\t⿰木木\n"
            u8"土\t⿱十一\n士\t{士}⿱十一\n地\t⿰土也\n地H\t⿰土也\n"
            u8"㫾K\t⿱日尚\n㫾C\t㫾K\n㫾V\t㫾C\n";
        source.close();
        IDSdatabase normalize("normalization",IDSdbOpenMode::StartEmpty);
        if(normalize.ImportDB("db/normalization.dat",IDSDB_YIBAI)!=0) return Fail("Could not import normalization fixture.");
        IDSNormalizeOptions options;
        {
            IDSNormalizeOptions branches;
            branches.findRoot=true;
            branches.equivalence=IDSNormalizeEquivalence::IgnoreSuffix;
            branches.maxResults=8;
            auto choices=normalize.NormalizeIDS(ParseIDSOwned(u8"⿰⿱十一也").get(),branches);
            std::unordered_set<std::string> found;
            for(const auto& node: choices.candidates) found.insert(node->toString());
            if(!found.count(u8"地") || !found.count(u8"地H") || !found.count(u8"⿰士也"))
                return Fail("A shorter normalization branch hid a different locally minimal branch.");
            branches.equivalence=IDSNormalizeEquivalence::Strict;
            for(const char* expression: {u8"⿱日尚",u8"㫾K"}) {
                auto aliases=normalize.NormalizeIDS(ParseIDSOwned(expression).get(),branches);
                found.clear();
                for(const auto& node: aliases.candidates) found.insert(node->toString());
                if(!found.count(u8"㫾K") || !found.count(u8"㫾C") || !found.count(u8"㫾V"))
                    return Fail("Normalization omitted a transitive direct-glyph alias.");
            }
            branches.findRoot=false;
            auto root=normalize.NormalizeIDS(ParseIDSOwned(u8"㫾K").get(),branches);
            if(root.candidates.size()!=1 || root.candidates.front()->toString()!=u8"㫾K")
                return Fail("Normalization expanded root aliases without find_root.");
        }
        IDSOwner input=ParseIDSOwned(u8"⿱一丨");
        auto ordinary=normalize.NormalizeIDS(input.get());
        if(!ordinary.complete || ordinary.candidates.size()!=1 || ordinary.candidates[0]->toString()!=u8"⿱一丨")
            return Fail("Normalization folded the root by default.");
        options.outputHVExtracted=true;
        auto hv=normalize.NormalizeIDS(input.get(),options);
        if(hv.candidates.empty() || static_cast<Pattern*>(hv.candidates[0].get())->GetIDC()!=IDC_VERTICAL_ARRANGE)
            return Fail("Normalization did not honor HV output.");
        options.findRoot=true; options.maxResults=16;
        auto roots=normalize.NormalizeIDS(input.get(),options);
        std::unordered_set<std::string> glyphs;
        for(const auto& node: roots.candidates) glyphs.insert(node->toString());
        if(!glyphs.count(u8"\uE6A1J") || !glyphs.count(u8"\uE6A2\U000E0100C") || !glyphs.count(u8"\uE6A3"))
            return Fail("Root normalization lost suffix, IVS or alternative definitions.");
        if(glyphs.count(u8"\uE6A4") || glyphs.count(u8"\uE6A0t"))
            return Fail("Strict normalization ignored unique or suffix distinctions.");
        options.equivalence=IDSNormalizeEquivalence::IgnoreUnique;
        auto unique=normalize.NormalizeIDS(input.get(),options);
        bool foundUnique=false,foundSuffix=false;
        for(const auto& node: unique.candidates) {
            foundUnique|=node->toString()==u8"\uE6A4";
            foundSuffix|=node->toString()==u8"\uE6A0t";
        }
        if(!foundUnique || foundSuffix) return Fail("IgnoreUnique did not retain exact suffix semantics.");
        options.equivalence=IDSNormalizeEquivalence::Strict;
        auto neutralInput=ParseIDSOwned(u8"⿱一t丨");
        auto strict=normalize.NormalizeIDS(neutralInput.get(),options);
        for(const auto& node: strict.candidates)
            if(node->toString()==u8"\uE6A0") return Fail("Strict normalization ignored a suffix.");
        options.equivalence=IDSNormalizeEquivalence::IgnoreSuffix;
        auto neutral=normalize.NormalizeIDS(neutralInput.get(),options);
        if(neutral.candidates.empty() || neutral.candidates[0]->GetType()!=IDS_IDEOGRAPH)
            return Fail("Suffix-neutral normalization did not fold a component.");
        auto ivsInput=ParseIDSOwned(u8"⿱一\U000E0100丨");
        auto keepIVS=normalize.NormalizeIDS(ivsInput.get(),options);
        for(const auto& node: keepIVS.candidates)
            if(node->toString()==u8"\uE6A0") return Fail("IgnoreSuffix unexpectedly discarded IVS.");
        options.equivalence=IDSNormalizeEquivalence::IgnoreIVS;
        auto ignoreIVS=normalize.NormalizeIDS(ivsInput.get(),options);
        bool foundIVS=false;
        for(const auto& node: ignoreIVS.candidates) foundIVS|=node->toString()==u8"\uE6A0";
        if(!foundIVS) return Fail("IgnoreIVS failed to recognize the base expression.");
        options={};
        auto segment=normalize.NormalizeIDS(ParseIDSOwned(u8"⿳一丨一").get(),options);
        if(segment.candidates.empty() || segment.candidates[0]->toString().find(u8"\uE6A0")==std::string::npos)
            return Fail("Normalization did not combine an HV interval.");
        auto again=normalize.NormalizeIDS(segment.candidates[0].get(),options);
        if(again.candidates[0]->toString()!=segment.candidates[0]->toString()) return Fail("Normalization was not idempotent.");
        auto symbolic=normalize.NormalizeIDS(ParseIDSOwned(u8"<search=一,<var=A>,⬚>").get());
        if(symbolic.candidates.empty() || symbolic.candidates[0]->toString().find("<var=A>")==std::string::npos ||
            symbolic.candidates[0]->toString().find(u8"⬚")==std::string::npos)
            return Fail("Normalization lost symbolic query placeholders.");
        options={}; options.findRoot=true;
        auto overlap=normalize.NormalizeIDS(ParseIDSOwned(u8"⿳一⿻[r,r,l,l]丨#(◝◞-◜-◟)一").get(),options);
        if(overlap.candidates.empty() || overlap.candidates[0]->toString()!=u8"𢀓")
            return Fail("Equivalent overlay layout did not normalize to its glyph.");
        auto winning=normalize.NormalizeIDS(ParseIDSOwned(u8"⿱吂⿲月贝凡").get(),options);
        if(winning.candidates.empty() || winning.candidates[0]->toString()!=u8"赢")
            return Fail("Equivalent three-sided layout did not normalize to its glyph.");
        options.findRoot=false;
        auto anonymous=normalize.NormalizeIDS(ParseIDSOwned(u8"⿱吂⿲月儿凡").get(),options);
        if(anonymous.candidates.empty() || anonymous.candidates[0]->toString()!=u8"⿵𣎆儿")
            return Fail("Normalization could not synthesize an anonymous enclosure.");
        auto stable=normalize.NormalizeIDS(anonymous.candidates[0].get(),options);
        if(stable.candidates[0]->toString()!=anonymous.candidates[0]->toString())
            return Fail("Enclosure normalization was not stable.");
        options={};
        auto subtraction=normalize.NormalizeIDS(ParseIDSOwned(u8"㇯林木").get(),options);
        if(subtraction.candidates.empty() || subtraction.candidates[0]->toString()!=u8"木")
            return Fail("Normalization did not evaluate subtraction.");
        auto replacement=normalize.NormalizeIDS(ParseIDSOwned(u8"\U0001F504林木一").get(),options);
        if(replacement.candidates.empty() || replacement.candidates[0]->toString()!=u8"⿰一一")
            return Fail("Normalization did not evaluate replacement.");
        for(const auto* unchanged: {u8"㇯林月",u8"㇯[9]林木",u8"\U0001F504林月一",u8"⿰㇯林月木"}) {
            auto preserved=normalize.NormalizeIDS(ParseIDSOwned(unchanged).get(),options);
            if(preserved.candidates.empty() || preserved.candidates[0]->toString()!=unchanged)
                return Fail("Normalization changed an unsolved operation branch.");
        }
        auto mixed=normalize.NormalizeIDS(ParseIDSOwned(u8"⿰㇯林月㇯林木").get(),options);
        if(mixed.candidates.empty() || mixed.candidates[0]->toString()!=u8"⿰㇯林月木")
            return Fail("An unsolved operation blocked a solvable sibling.");
        options.unresolvedOperation=IDSUnresolvedOperation::Drop;
        for(const auto* empty: {u8"㇯林月",u8"⿰㇯林月木",u8"<all=木,㇯林月>",u8"<search=木,㇯林月>",u8"<any=㇯林月>"}) {
            auto dropped=normalize.NormalizeIDS(ParseIDSOwned(empty).get(),options);
            if(!dropped.candidates.empty() || !dropped.complete) return Fail("Drop failed to propagate an empty branch.");
        }
        for(const auto* nonempty: {u8"<any=木,㇯林月>",u8"<all=木,<except=㇯林月>>",u8"<except=㇯林月>"}) {
            auto kept=normalize.NormalizeIDS(ParseIDSOwned(nonempty).get(),options);
            if(kept.candidates.empty() || !kept.complete) return Fail("Drop incorrectly discarded an OR or exclusion query.");
        }
        auto queryHole=normalize.NormalizeIDS(ParseIDSOwned(u8"⿱吂⿲月<var=A>凡").get());
        if(queryHole.candidates.empty() || queryHole.candidates[0]->toString()!=u8"⿵𣎆<var=A>")
            return Fail("Symbolic enclosure normalization did not preserve a variable.");
        std::remove("db/normalization.dat");
        std::remove("db/normalization.sqlite");
    }
    {
        std::remove("db/stroke-signatures.sqlite");
        std::ofstream source("db/stroke-signatures.dat");
        source << u8"一\t#(H)\n一t\t{一}#(T)\n丨\t#(S)\n丿\t#(P)\n㇇\t#(HP)\n"
            u8"乚\t#(SHwg)\n乚w\t{乚}#(SHw)\n𠃊w\t{𠃊}#(SHw)\n㇄\t#(SHw)\n"
            u8"囗\t#(ABC)\n儿w\t⿰丿乚w\n四\t⿴囗儿w\n"
            u8"\uE6B4\t#(SbHw)\n\uE6B5\t#(S㇇)\n\uE6B6\t#(㇄㇄)\n";
        source.close();
        IDSdatabase strokes("stroke-signatures",IDSdbOpenMode::StartEmpty);
        if(strokes.ImportDB("db/stroke-signatures.dat",IDSDB_YIBAI)!=0)
            return Fail("Could not import single-stroke signature fixture.");
        if(!Match(strokes,u8"<search=㇄>",u8"四") || !Match(strokes,u8"<search=㇄>",u8"乚w") ||
            Match(strokes,u8"<search=㇄>",u8"乚") || Match(strokes,u8"<search=㇄>",u8"\uE6B4") ||
            Match(strokes,u8"<search=一>",u8"一t") || !Match(strokes,u8"<search=丨>",u8"\uE6B5") ||
            Match(strokes,u8"<search=㇄,㇄>",u8"四") ||
            !Match(strokes,u8"<search=㇄,㇄>",u8"\uE6B6") ||
            Match(strokes,u8"<search=㇄,㇄,㇄>",u8"\uE6B6"))
            return Fail("Single-stroke signatures lost precision or occurrence counts.");
        IDSOwnerList terms; terms.push_back(ParseIDSOwned(u8"㇄"));
        auto scanned=strokes.Search(terms);
        auto indexed=strokes.MatchQuery(ParseIDSOwned(u8"<search=㇄>").get());
        auto order=[](const Ideograph& a,const Ideograph& b){return a.toString()<b.toString();};
        std::sort(scanned.begin(),scanned.end(),order); std::sort(indexed.begin(),indexed.end(),order);
        if(scanned!=indexed) return Fail("Single-stroke candidate filtering disagreed with full scanning.");
        IDSdatabase reopened("stroke-signatures");
        if(!Match(reopened,u8"<search=㇄>",u8"四")) return Fail("Persisted data lost stroke signature matching.");
        std::remove("db/stroke-signatures.dat");
        std::remove("db/stroke-signatures.sqlite");
    }
    return 0;
}
