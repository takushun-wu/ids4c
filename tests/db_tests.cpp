#include <algorithm>
#include <cstdio>
#include <fstream>

#include <iostream>
#include <sqlite3.h>
#include <string>
#include <vector>

#include "ids4c/ids4c.h"
#include "ids4c/idsdb.h"

namespace {

    bool HasIdeograph(const std::vector<Ideograph>& ideographs, const char* character) {
        return std::any_of(ideographs.begin(), ideographs.end(),
            [character](const Ideograph& ideograph) { return ideograph == Ideograph(character); });
    }

    int Fail(const char* message) {
        std::cerr << message << std::endl;
        return 1;
    }

    bool ExpectMatch(IDSdatabase& database, const char* queryText, const char* expectedCharacter) {
        IDSOwner query = ParseIDSOwned(queryText);
        if(query == nullptr) return false;
        return HasIdeograph(database.MatchQuery(query.get()), expectedCharacter);
    }

    bool ExpectMatchWithOptions(
        IDSdatabase& database, const char* queryText, const IDSqueryOptions& options, const char* expectedCharacter) {
        IDSOwner query = ParseIDSOwned(queryText);
        if(query == nullptr) return false;
        return HasIdeograph(database.MatchQuery(query.get(), options), expectedCharacter);
    }
    bool ExpectComponentSearch(IDSdatabase& database, const char* queryText, const char* expectedCharacter) {
        IDSOwnerList terms = ParseComponentSearchTerms(queryText);
        if(terms.empty()) return false;
        return HasIdeograph(database.Search(terms), expectedCharacter);
    }

    bool IsValidCandidatePath(IDSdatabase& db, const std::string& expression, const std::string& path) {
        IDSOwner current = ParseIDSOwned(expression);
        if(!current || path.empty() || path.front() != '/') return false;
        if(path == "/") return true;
        size_t position = 0;
        while(position < path.size()) {
            const bool child = path.compare(position, 7, "/child[") == 0;
            const bool definition = path.compare(position, 5, ".ids[") == 0;
            if(!child && !definition) return false;
            const size_t first = position + (child ? 7 : 5), end = path.find(']', first);
            if(end == std::string::npos) return false;
            const std::string index = path.substr(first, end - first);
            const size_t colon = index.find(':');
            try {
                const size_t begin = static_cast<size_t>(std::stoul(index.substr(0, colon)));
                if(child) {
                    if(current->GetType() != IDS_PATTERN) return false;
                    const auto& children = static_cast<Pattern*>(current.get())->GetpIDSRef();
                    const size_t last = colon == std::string::npos ? begin + 1
                        : static_cast<size_t>(std::stoul(index.substr(colon + 1)));
                    if(begin >= last || last > children.size()) return false;
                    if(last - begin > 1) return end + 1 == path.size();
                    current = children[begin]->Clone();
                } else {
                    if(colon != std::string::npos || current->GetType() != IDS_IDEOGRAPH) return false;
                    IDSOwnerList definitions = db.GetIDSOwned(*static_cast<Ideograph*>(current.get()));
                    if(begin >= definitions.size()) return false;
                    current = std::move(definitions[begin]);
                }
            } catch(const std::exception&) { return false; }
            position = end + 1;
        }
        return true;
    }

} // namespace

int main() {
    for(const char* expression: {u8"#(H)", u8"#(ABC)", u8"#(HPHwg)", u8"#(-乀x1㇇)",
            u8"#(-丨𠃍-一z)", u8"#(丨b一-丨)", u8"#(丨x4◞◟◜◝)"}) {
        IDSOwner parsed = ParseIDSOwned(expression);
        if(parsed == nullptr || parsed->toString() != expression)
            return Fail("A valid stroke chain did not round-trip.");
    }
    for(const char* expression: {"#()", "#(Hx)", "#(Hx99)", "#(Hxx0S)", "#(HbbS)",
            "#(HxbS)", "#(Hb)", "#(HzH)", "#(Hzz)", "#(-)", "#(H-)",
            "#(Hwg)", "#(W)", "#(Qe)", "#(Hbx0S)", "#(H--S)", "#(H-x0S)"}) {
        IDSParseError error;
        if(ParseIDSOwned(expression, &error) != nullptr || error.message.empty())
            return Fail("An invalid stroke chain was accepted without a diagnostic.");
    }
    for(const char* expression: {u8"⿻[:-2]丨日", u8"⿻[1:]丨日", u8"⿻[1:|b]一二",
            u8"⿻[xl,.l|r.,rx]口口", u8"⿻[r,r,l,l]工一", u8"⿻[x|1:]一二",
            u8"⿻[:|:2]一二", u8"⿻[0:1]一二", u8"⿻[*:*]丨日", u8"⿻[?]丨日",
            u8"⿻[*]丨日", u8"⿻[**]丨日", u8"⿻[***]丨日", u8"⿻[x,?,*]甲乙",
            u8"⿻[1:|**]甲乙", u8"⿻[**|*]甲乙", u8"⿻[,x]丨日", u8"⿻[?,x]丨日",
            u8"⿴[*]甲乙", u8"⿵[*]甲乙", u8"⿸[*]甲乙", u8"㇯[1]品口"}) {
        IDSOwner parsed = ParseIDSOwned(expression);
        if(parsed == nullptr || parsed->toString() != expression)
            return Fail("An ambiguous overlay or subtraction modifier did not round-trip.");
    }
    IDSOwner twoMatrices = ParseIDSOwned(u8"⿻[1:|b]一二");
    if(twoMatrices == nullptr || twoMatrices->GetType() != IDS_PATTERN ||
        static_cast<Pattern*>(twoMatrices.get())->GetOverlapMatrices().size() != 2 ||
        static_cast<Pattern*>(twoMatrices.get())->GetOverlapMatrices()[0].type !=
            OverlapMatrixType::HorizontalIndexing ||
        static_cast<Pattern*>(twoMatrices.get())->GetOverlapMatrices()[1].type != OverlapMatrixType::Rows ||
        static_cast<Pattern*>(twoMatrices.get())->GetOverlapMatrices()[1].rows != std::vector<std::string>{"b"})
        return Fail("The overlap modifier did not retain two typed matrices.");
    IDSOwner matrixRows = ParseIDSOwned(u8"⿻[xl,.l|r.,rx]口口");
    if(matrixRows == nullptr || matrixRows->GetType() != IDS_PATTERN ||
        static_cast<Pattern*>(matrixRows.get())->GetOverlapMatrices()[0].type != OverlapMatrixType::Rows ||
        static_cast<Pattern*>(matrixRows.get())->GetOverlapMatrices()[1].rows.size() != 2)
        return Fail("The overlap matrix lost its row structure.");
    for(const char* expression: {u8"⿻[1:bad]丨日", u8"⿻[x|]丨日",
            u8"⿻[x|1:2:3]丨日", u8"⿻[x|a|b]一二", u8"⿻[***|x]一二",
            u8"⿻[x?]一二", u8"⿻[****]一二", u8"⿻[1?:2]一二",
            u8"⿰[*]甲乙", u8"㇯[*]品口", u8"㇯[-1]品口", u8"㇯[x]品口"})
        if(ParseIDSOwned(expression) != nullptr)
            return Fail("An invalid overlay or subtraction modifier was accepted.");
    std::remove("db/overlay-subtract.sqlite");
    {
        std::ofstream source("db/overlay-subtract.dat");
        source << u8"\uE270\t⿻[:-2]丨日\n";
        source << u8"\uE271\t⿻[:-1]丨日\n";
        source << u8"\uE272\t⿻丨日\n";
        source << u8"\uE273\t⿻[1:]丨日\n";
        source << u8"\uE276\t⿻[x]丨日\n";
        source << u8"\uE277\t⿻[r]丨日\n";
        source << u8"\uE278\t⿻[x,r]丨日\n";
        source << u8"\uE279\t⿻[x,._,r]丨日\n";
        source << u8"\uE27A\t⿻[1:|r]丨日\n";
        source << u8"\uE27B\t⿻[,x]丨日\n";
        source << u8"品\t⿱口⿰口口\n";
        source << u8"\uE274\t⿰口口\n";
        source << u8"\uE275\t⿱口口\n";
        source << u8"王\t⿱一土\n";
        source << u8"土\t⿱十一\n";
        source << u8"十\t⿻丨一\n";
        source << u8"工\t⿱一⿱丨一\n";
        source << u8"干\t⿱一十\n";
        source << u8"日\t⿴囗一\n";
        source << u8"囗\t{囗}#(-丨𠃍-一z)\n";
        source << u8"口\t#(-丨𠃍-一z)\n";
    }
    {
        IDSdatabase disambiguationDatabase("overlay-subtract");
        if(disambiguationDatabase.ImportDB("db/overlay-subtract.dat") != 0)
            return Fail("Overlay/subtraction disambiguation fixture could not be imported.");
        if(!ExpectMatch(disambiguationDatabase, u8"⿻[:-2]丨日", u8"\uE270") ||
            !ExpectMatch(disambiguationDatabase, u8"⿻[:-2]丨日", u8"\uE271") ||
            !ExpectMatch(disambiguationDatabase, u8"⿻[:-2]丨日", u8"\uE272") ||
            !ExpectMatch(disambiguationDatabase, u8"⿻[1:]丨日", u8"\uE273"))
            return Fail("Overlay matching unexpectedly restricted the crossing modifier.");
        IDSqueryOptions constrainedOverlap;
        constrainedOverlap.overlapMatchMode = IDS_OVERLAP_MATCH_CONSTRAINED;
        if(!ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[:-2]丨日", constrainedOverlap, u8"\uE270") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[:-2]丨日", constrainedOverlap, u8"\uE271") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[:-2]丨日", constrainedOverlap, u8"\uE272") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻丨日", constrainedOverlap, u8"\uE272") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻丨日", constrainedOverlap, u8"\uE270") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[***]丨日", constrainedOverlap, u8"\uE272") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[***]丨日", constrainedOverlap, u8"\uE27A") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[**]丨日", constrainedOverlap, u8"\uE276") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[**]丨日", constrainedOverlap, u8"\uE272") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[**]丨日", constrainedOverlap, u8"\uE27A"))
            return Fail("Constrained overlap matching did not distinguish modifier shape and matrix count.");
        if(!ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[*:*]丨日", constrainedOverlap, u8"\uE270") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[*:*]丨日", constrainedOverlap, u8"\uE273") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[*:*]丨日", constrainedOverlap, u8"\uE276") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[?]丨日", constrainedOverlap, u8"\uE276") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[?]丨日", constrainedOverlap, u8"\uE278") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[*]丨日", constrainedOverlap, u8"\uE278") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[*]丨日", constrainedOverlap, u8"\uE270") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[x,?]丨日", constrainedOverlap, u8"\uE278") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[x,?]丨日", constrainedOverlap, u8"\uE279") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[x,*]丨日", constrainedOverlap, u8"\uE279") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[x,*]丨日", constrainedOverlap, u8"\uE276") ||
            !ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[**|**]丨日", constrainedOverlap, u8"\uE27A") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[**|**]丨日", constrainedOverlap, u8"\uE278"))
            return Fail("Constrained overlap wildcard matching lost its row or matrix semantics.");
        if(!ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[?,x]丨日", constrainedOverlap, u8"\uE27B") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"⿻[?,x]丨日", constrainedOverlap, u8"\uE278"))
            return Fail("A single-row overlap wildcard did not match an empty row.");
        if(!ExpectMatchWithOptions(disambiguationDatabase, u8"<search=⿻[?]丨日>", constrainedOverlap,
               u8"\uE276") ||
            ExpectMatchWithOptions(disambiguationDatabase, u8"<search=⿻[?]丨日>", constrainedOverlap,
                u8"\uE278"))
            return Fail("Component search did not preserve constrained overlap matching.");
        if(!ExpectMatch(disambiguationDatabase, u8"㇯品口", u8"\uE274") ||
            ExpectMatch(disambiguationDatabase, u8"㇯品口", u8"\uE275") ||
            !ExpectMatch(disambiguationDatabase, u8"㇯[1]品口", u8"\uE275") ||
            ExpectMatch(disambiguationDatabase, u8"㇯[3]品口", u8"\uE274"))
            return Fail("Subtraction did not select exactly the indexed component.");
        if(!ExpectMatch(disambiguationDatabase, u8"㇯王一", u8"土") ||
            !ExpectMatch(disambiguationDatabase, u8"㇯[1]王一", u8"工") ||
            ExpectMatch(disambiguationDatabase, u8"㇯[1]王一", u8"干") ||
            !ExpectMatch(disambiguationDatabase, u8"㇯[2]王一", u8"干"))
            return Fail("Indexed subtraction did not follow nested 王 strokes in visual order.");
        IDSOwner directSubtract = ParseIDSOwned(u8"㇯[1]王一");
        if(directSubtract == nullptr ||
            !HasIdeograph(disambiguationDatabase.Match(directSubtract.get()), u8"工") ||
            HasIdeograph(disambiguationDatabase.Match(directSubtract.get()), u8"干"))
            return Fail("Direct Match did not preserve subtraction preprocessing.");
        if(!ExpectMatch(disambiguationDatabase, u8"㇯日一", u8"口") ||
            ExpectMatch(disambiguationDatabase, u8"㇯[1]日一", u8"口"))
            return Fail("Subtraction crossed a stroke-chain boundary or retained a source-only unique label.");
    }
    struct CornerCase {
        const char* enclosure;
        const char* regrouped;
        const char* enclosedGlyph;
        const char* regroupedGlyph;
    };
    const CornerCase cornerCases[] = {
        {u8"⿸⿱甲乙丙", u8"⿱甲⿸乙丙", u8"\uE208", u8"\uE210"},
        {u8"⿸⿰甲乙丙", u8"⿰甲⿸乙丙", u8"\uE209", u8"\uE211"},
        {u8"⿹⿱甲乙丙", u8"⿱甲⿹乙丙", u8"\uE20A", u8"\uE212"},
        {u8"⿹⿰甲乙丙", u8"⿰⿹甲丙乙", u8"\uE20B", u8"\uE213"},
        {u8"⿺⿱甲乙丙", u8"⿱⿺甲丙乙", u8"\uE20C", u8"\uE214"},
        {u8"⿺⿰甲乙丙", u8"⿰甲⿺乙丙", u8"\uE20D", u8"\uE215"},
        {u8"⿽⿱甲乙丙", u8"⿱⿽甲丙乙", u8"\uE20E", u8"\uE216"},
        {u8"⿽⿰甲乙丙", u8"⿰⿽甲丙乙", u8"\uE20F", u8"\uE217"},
    };
    struct InternalCase {
        const char* left;
        const char* middle;
        const char* vertical;
        const char* horizontal;
        const char* leftGlyph;
        const char* middleGlyph;
    };
    const InternalCase internalCases[] = {
        {u8"⿸⿸甲乙丙", u8"⿸甲⿸乙丙", u8"⿸甲⿱乙丙", u8"⿸甲⿰乙丙", u8"\uE240", u8"\uE241"},
        {u8"⿹⿹甲乙丙", u8"⿹甲⿹乙丙", u8"⿹甲⿱乙丙", u8"⿹甲⿰丙乙", u8"\uE242", u8"\uE243"},
        {u8"⿺⿺甲乙丙", u8"⿺甲⿺乙丙", u8"⿺甲⿱丙乙", u8"⿺甲⿰乙丙", u8"\uE244", u8"\uE245"},
        {u8"⿽⿽甲乙丙", u8"⿽甲⿽乙丙", u8"⿽甲⿱丙乙", u8"⿽甲⿰丙乙", u8"\uE246", u8"\uE247"},
        {u8"⿵⿵甲乙丙", u8"⿵甲⿵乙丙", u8"⿵甲⿱乙丙", nullptr, u8"\uE248", u8"\uE249"},
        {u8"⿶⿶甲乙丙", u8"⿶甲⿶乙丙", u8"⿶甲⿱丙乙", nullptr, u8"\uE24A", u8"\uE24B"},
        {u8"⿷⿷甲乙丙", u8"⿷甲⿷乙丙", nullptr, u8"⿷甲⿰乙丙", u8"\uE24C", u8"\uE24D"},
        {u8"⿼⿼甲乙丙", u8"⿼甲⿼乙丙", nullptr, u8"⿼甲⿰丙乙", u8"\uE24E", u8"\uE24F"},
    };
    struct PositionCase {
        const char* idc;
        const char* unpositionedGlyph;
        const char* positionedGlyph;
    };
    const PositionCase positionCases[] = {
        {u8"⿴", u8"\uE280", u8"\uE281"}, {u8"⿵", u8"\uE282", u8"\uE283"},
        {u8"⿶", u8"\uE284", u8"\uE285"}, {u8"⿷", u8"\uE286", u8"\uE287"},
        {u8"⿼", u8"\uE288", u8"\uE289"}, {u8"⿸", u8"\uE28A", u8"\uE28B"},
        {u8"⿹", u8"\uE28C", u8"\uE28D"}, {u8"⿺", u8"\uE28E", u8"\uE28F"},
        {u8"⿽", u8"\uE290", u8"\uE291"},
    };
    struct LayoutCase {
        const char* expressions[3];
        const char* glyphs[3];
    };
    const LayoutCase layoutCases[] = {
        {{u8"⿰甲⿱乙丙", u8"⿸⿰甲乙丙", u8"⿺⿰甲丙乙"},
            {u8"\uE2A0", u8"\uE2A1", u8"\uE2A2"}},
        {{u8"⿰⿱甲乙丙", u8"⿹⿰甲丙乙", u8"⿽⿰乙丙甲"},
            {u8"\uE2A3", u8"\uE2A4", u8"\uE2A5"}},
        {{u8"⿱甲⿰乙丙", u8"⿸⿱甲乙丙", u8"⿹⿱甲丙乙"},
            {u8"\uE2A6", u8"\uE2A7", u8"\uE2A8"}},
        {{u8"⿱⿰甲乙丙", u8"⿺⿱甲丙乙", u8"⿽⿱乙丙甲"},
            {u8"\uE2A9", u8"\uE2AA", u8"\uE2AB"}},
    };
    std::remove("db/enclosure-reassociation.sqlite");
    {
        std::ofstream source("db/enclosure-reassociation.dat");
        source << u8"𲓜\t⿱十冂\n";
        source << u8"南\t⿵𲓜𢆉\n";
        source << u8"亡\t⿱亠𠃊\n";
        source << u8"亠\t⿱丶一\n";
        source << u8"吂\t⿱亡口\n";
        source << u8"𣎆\t⿱吂䏎\n";
        source << u8"赢\t⿵𣎆贝\n";
        source << u8"冋\t⿵冂口\n";
        source << u8"肉\t⿵内人d\n";
        source << u8"䯧\t⿳亠口⿱冖冋\n";
        source << u8"䐡\t⿳亠⿲刀丫𱍸肉\n";
        source << u8"\uE200\t⿵⿱甲乙丙\n";
        source << u8"\uE201\t⿶⿱甲乙丙\n";
        source << u8"\uE202\t⿷⿰甲乙丙\n";
        source << u8"\uE203\t⿼⿰甲乙丙\n";
        source << u8"\uE204\t⿱甲⿵乙丙\n";
        source << u8"\uE205\t⿱⿶甲丙乙\n";
        source << u8"\uE206\t⿰甲⿷乙丙\n";
        source << u8"\uE207\t⿰⿼甲丙乙\n";
        source << u8"\uE218\t⿱丁⿱甲⿵乙丙\n";
        source << u8"\uE219\t⿱丁⿱⿶甲乙丙\n";
        source << u8"\uE21A\t⿰丁⿰甲⿷乙丙\n";
        source << u8"\uE21B\t⿰丁⿰⿼甲乙丙\n";
        source << u8"\uE230\t⿵[1]⿱甲乙丙\n";
        for(const PositionCase& position: positionCases) {
            source << position.unpositionedGlyph << '\t' << position.idc << u8"甲乙\n";
            source << position.positionedGlyph << '\t' << position.idc << u8"[1]甲乙\n";
        }
        source << u8"\uE292\t⿵[*]甲乙\n";
        for(const CornerCase& corner: cornerCases) {
            source << corner.enclosedGlyph << '\t' << corner.enclosure << '\n';
            source << corner.regroupedGlyph << '\t' << corner.regrouped << '\n';
        }
        for(const InternalCase& internal: internalCases) {
            source << internal.leftGlyph << '\t' << internal.left << '\n';
            source << internal.middleGlyph << '\t' << internal.middle << '\n';
        }
        for(size_t index = 0; index < 8; ++index) {
            const InternalCase& internal = internalCases[index];
            if(internal.vertical != nullptr)
                source << Ideograph(uint32_t(0xE300 + index)).toString() << '\t' << internal.vertical << '\n';
            if(internal.horizontal != nullptr)
                source << Ideograph(uint32_t(0xE310 + index)).toString() << '\t' << internal.horizontal << '\n';
        }
        source << u8"\uE250\t⿸甲⿱乙丙\n";
        source << u8"\uE251\t⿵[1]⿵甲乙丙\n";
        source << u8"\uE254\t⿵甲⿱乙丙\n";
        source << u8"屎\t⿸尸米\n";
        source << u8"开\t⿻丌一\t⿱一廾\n";
        source << u8"𢆰\t⿱一幺\n";
        source << u8"幺\t⿸𠃋厶\n";
        source << u8"㕃\t⿸厂开\n";
        source << u8"㕄\t⿸厂𢆰\n";
        source << u8"厌\t⿸厂犬\n";
        source << u8"厣\t⿸厌甲\n";
        source << u8"𠩂\t⿸厂去\n";
        source << u8"盍\t⿱去皿\n";
        source << u8"㕎\t⿸厂盍\t⿸𠩂皿\n";
        source << u8"今\t⿱亽𠃍\n";
        source << u8"㕂\t⿸厂今\n";
        source << u8"\uE320\t⿸甲⿱甲乙\n";
        source << u8"\uE321\t⿸甲⿱乙甲\n";
        source << u8"\uE330\t⿸⿸丁中丙\n";
        source << u8"\uE331\t⿸⿸丁中t丙\n";
        source << u8"\uE333\t⿸⿸甲甲乙\n";
        source << u8"\uE334\t⿸⿸甲乙乙\n";
        const char* inferenceDirections[] = {u8"⿸", u8"⿹", u8"⿺", u8"⿽", u8"⿵", u8"⿶", u8"⿷", u8"⿼"};
        for(size_t index = 0; index < 8; ++index)
            source << Ideograph(uint32_t(0xE340 + index)).toString() << '\t' << inferenceDirections[index]
                   << inferenceDirections[index] << u8"丁申丙\n";
        source << u8"\uE2B0\t⿸厂⿸甲乙\n";
        source << u8"娄\t⿱米女\n";
        source << u8"\uE252\t⿸屎女\n";
        source << u8"\uE253\t⿵⿵[1]甲乙丙\n";
        source << u8"闩\t⿵门一\n";
        source << u8"𠫔\t⿱一厶\n";
        source << u8"𠮛\t⿱一口\n";
        source << u8"至\t⿱𠫔土\n";
        source << u8"畐\t⿱𠮛田\n";
        source << u8"可\t⿱一𠮝\n";
        source << u8"𨸅\t⿵门至\n";
        source << u8"𨸆\t⿵门畐\n";
        source << u8"𬮠\t⿵门可\n";
        source << u8"文.d\t⿱亠乂d\n";
        source << u8"文K\t⿱亠J乂J\n";
        source << u8"闵\t⿵门文.d\n";
        source << u8"𫔳\t⿵门⿱文K𰀁\n";
        source << u8"\uE260\t#(H)\n";
        source << u8"\uE260t\t#(T)\n";
        source << u8"\uE255\t⿵门⿱\uE260𰀁\n";
        for(const LayoutCase& layout: layoutCases)
            for(size_t index = 0; index < 3; ++index)
                source << layout.glyphs[index] << '\t' << layout.expressions[index] << '\n';
        source << u8"\uE2AC\t⿸[1]⿰甲乙丙\n";
        source << u8"\uE2AD\t⿰甲⿱甲乙\n";
        source << u8"㫃\t⿰方人\n介\t⿱人⿰丿丨\n斺\t⿰方介\n";
    }
    {
        IDSdatabase enclosureDatabase("enclosure-reassociation");
        if(enclosureDatabase.ImportDB("db/enclosure-reassociation.dat") != 0)
            return Fail("The enclosure reassociation fixture could not be imported.");
        IDSqueryOptions strictEnclosure;
        strictEnclosure.strictEnclosureMatch = true;
        for(const LayoutCase& layout: layoutCases)
            for(size_t queryIndex = 0; queryIndex < 3; ++queryIndex)
                for(size_t glyphIndex = 0; glyphIndex < 3; ++glyphIndex) {
                    const char* expression = layout.expressions[queryIndex];
                    const char* glyph = layout.glyphs[glyphIndex];
                    const bool inverseDefault = queryIndex == 0 && glyphIndex == 2 &&
                        (&layout == &layoutCases[0] || &layout == &layoutCases[2]);
                    const bool expected = queryIndex == glyphIndex || (queryIndex != 0 && glyphIndex == 0) ||
                        inverseDefault;
                    if(ExpectMatch(enclosureDatabase, expression, glyph) != expected ||
                        ExpectMatchWithOptions(enclosureDatabase, expression, strictEnclosure, glyph) !=
                            (queryIndex == glyphIndex))
                        return Fail("A corner-layout approximation lost its direction or strict-mode boundary.");
                    const std::string search = std::string("<search=") + expression + ">";
                    if(ExpectMatch(enclosureDatabase, search.c_str(), glyph) != expected ||
                        ExpectMatchWithOptions(enclosureDatabase, search.c_str(), strictEnclosure, glyph) !=
                            (queryIndex == glyphIndex))
                        return Fail("Search did not honor the corner-layout strict-mode boundary.");
                }
        if(!ExpectMatch(enclosureDatabase, u8"⿸㫃⬚", u8"斺") ||
            ExpectMatchWithOptions(enclosureDatabase, u8"⿸㫃⬚", strictEnclosure, u8"斺") ||
            !ExpectMatch(enclosureDatabase, u8"<search=⿸㫃⬚>", u8"斺") ||
            ExpectMatchWithOptions(enclosureDatabase, u8"<search=⿸㫃⬚>", strictEnclosure, u8"斺"))
            return Fail("The encoded wrapper 㫃 did not honor approximate versus strict matching.");
        if(ExpectMatch(enclosureDatabase, u8"⿸⿰甲乙丁", u8"\uE2A0"))
            return Fail("Corner-layout approximation ignored a constrained component.");
        if(ExpectMatch(enclosureDatabase, u8"⿰甲⿱乙丙", u8"\uE2AC"))
            return Fail("Corner-layout approximation ignored the candidate position.");
        if(ExpectMatch(enclosureDatabase, u8"⿸[1]⿰甲乙丙", u8"\uE2A0"))
            return Fail("Corner-layout approximation ignored the query position.");
        // 直接匹配归一化树，避免查询预处理重新计算手工构造的来源标记。
        IDSOwner originBoundaryQuery = ParseIDSOwned(u8"⿸▥[甲=0:2](甲乙)丙");
        if(originBoundaryQuery == nullptr ||
            HasIdeograph(enclosureDatabase.Match(originBoundaryQuery.get()), u8"\uE2A0"))
            return Fail("Corner-layout approximation crossed an HV origin boundary.");
        if(!ExpectMatch(enclosureDatabase, u8"⿸⿰<var=a><var=a>乙", u8"\uE2AD") ||
            ExpectMatch(enclosureDatabase, u8"⿸⿰<var=a><var=a>丙", u8"\uE2A0"))
            return Fail("Corner-layout approximation lost repeated-variable bindings.");
        IDSOwner approximateQuery = ParseIDSOwned(u8"⿸㫃⬚");
        const auto approximateDetails = enclosureDatabase.MatchDetailed(approximateQuery.get());
        const auto strictDetails = enclosureDatabase.MatchDetailed(approximateQuery.get(), strictEnclosure);
        if(std::none_of(approximateDetails.begin(), approximateDetails.end(), [](const IDSMatchDetail& detail) {
                return detail.glyph == Ideograph(u8"斺");
            }) || std::any_of(strictDetails.begin(), strictDetails.end(), [](const IDSMatchDetail& detail) {
                return detail.glyph == Ideograph(u8"斺");
            }))
            return Fail("Detailed matching did not honor the enclosure option.");
        if(!enclosureDatabase.GetRawIDSOwned(Ideograph(u8"\uE292")).empty() ||
            enclosureDatabase.GetLastImportReport().rejectedExpressions != 1)
            return Fail("An enclosing position wildcard was stored as database data.");
        for(const PositionCase& position: positionCases) {
            const std::string wildcardQuery = std::string(position.idc) + u8"[*]甲乙";
            const std::string exactQuery = std::string(position.idc) + u8"甲乙";
            if(!ExpectMatch(enclosureDatabase, wildcardQuery.c_str(), position.unpositionedGlyph) ||
                !ExpectMatch(enclosureDatabase, wildcardQuery.c_str(), position.positionedGlyph) ||
                !ExpectMatch(enclosureDatabase, exactQuery.c_str(), position.unpositionedGlyph) ||
                ExpectMatch(enclosureDatabase, exactQuery.c_str(), position.positionedGlyph))
                return Fail("An enclosing position wildcard did not include both zero and nonzero positions.");
        }
        if(!ExpectMatch(enclosureDatabase, u8"<search=⿵[*]甲乙>", u8"\uE283"))
            return Fail("Component search lost an enclosing position wildcard.");
        if(!ExpectMatch(enclosureDatabase, u8"⿱十⬚", u8"南") ||
            !ExpectMatch(enclosureDatabase, u8"⿱亡⿵⬚⬚", u8"赢") ||
            !ExpectMatch(enclosureDatabase, u8"⿱亠⿵⬚⬚", u8"䯧") ||
            !ExpectMatch(enclosureDatabase, u8"⿱亠⿵⬚⬚", u8"䐡") ||
            !ExpectMatch(enclosureDatabase, u8"⿱亠⿵⿳口冖冂口", u8"䯧") ||
            !ExpectMatch(enclosureDatabase, u8"⿱丁⿵⬚⬚", u8"\uE218") ||
            !ExpectMatch(enclosureDatabase, u8"⿱丁⿶⬚⬚", u8"\uE219") ||
            !ExpectMatch(enclosureDatabase, u8"⿰丁⿷⬚⬚", u8"\uE21A") ||
            !ExpectMatch(enclosureDatabase, u8"⿰丁⿼⬚⬚", u8"\uE21B") ||
            !ExpectMatch(enclosureDatabase, u8"⿱甲⿵乙丙", u8"\uE200") ||
            !ExpectMatch(enclosureDatabase, u8"⿱⿶甲丙乙", u8"\uE201") ||
            !ExpectMatch(enclosureDatabase, u8"⿰甲⿷乙丙", u8"\uE202") ||
            !ExpectMatch(enclosureDatabase, u8"⿰⿼甲丙乙", u8"\uE203") ||
            !ExpectMatch(enclosureDatabase, u8"⿵⿱甲乙丙", u8"\uE204") ||
            !ExpectMatch(enclosureDatabase, u8"⿶⿱甲乙丙", u8"\uE205") ||
            !ExpectMatch(enclosureDatabase, u8"⿷⿰甲乙丙", u8"\uE206") ||
            !ExpectMatch(enclosureDatabase, u8"⿼⿰甲乙丙", u8"\uE207"))
            return Fail("A directional enclosure reassociation did not match in both directions.");
        if(ExpectMatch(enclosureDatabase, u8"⿱甲⿵乙丁", u8"\uE200") ||
            ExpectMatch(enclosureDatabase, u8"⿱亡⿵⬚女", u8"赢") ||
            ExpectMatch(enclosureDatabase, u8"⿱亠⿵⬚女", u8"䯧") ||
            ExpectMatch(enclosureDatabase, u8"⿱亠⿵⬚女", u8"䐡") ||
            ExpectMatch(enclosureDatabase, u8"⿱丁⿵⬚戊", u8"\uE218"))
            return Fail("Enclosure reassociation ignored a constrained inner component.");
        for(const CornerCase& corner: cornerCases)
            if(!ExpectMatch(enclosureDatabase, corner.regrouped, corner.enclosedGlyph) ||
                !ExpectMatch(enclosureDatabase, corner.enclosure, corner.regroupedGlyph) ||
                !ExpectMatchWithOptions(enclosureDatabase, corner.regrouped, strictEnclosure, corner.enclosedGlyph) ||
                !ExpectMatchWithOptions(enclosureDatabase, corner.enclosure, strictEnclosure, corner.regroupedGlyph))
                return Fail("A corner enclosure did not reassociate with its HV arrangement.");
        if(ExpectMatch(enclosureDatabase, u8"⿱甲⿵乙丙", u8"\uE230") ||
            ExpectMatch(enclosureDatabase, u8"⿵⿱甲乙丙", u8"\uE230"))
            return Fail("A positioned enclosure matched an unpositioned query.");
        for(size_t index = 0; index < 8; ++index) {
            const InternalCase& internal = internalCases[index];
            const std::string verticalGlyph = Ideograph(uint32_t(0xE300 + index)).toString();
            const std::string horizontalGlyph = Ideograph(uint32_t(0xE310 + index)).toString();
            const char* expressions[] = {internal.left, internal.middle, internal.vertical, internal.horizontal};
            const char* glyphs[] = {internal.leftGlyph, internal.middleGlyph, verticalGlyph.c_str(), horizontalGlyph.c_str()};
            for(size_t queryIndex = 0; queryIndex < 4; ++queryIndex) {
                if(expressions[queryIndex] == nullptr) continue;
                for(size_t glyphIndex = 0; glyphIndex < 4; ++glyphIndex) {
                    if(expressions[glyphIndex] == nullptr) continue;
                    const size_t preferred = index < 2 || index == 4 || index == 5 ? 2 : 3;
                    const bool expected = queryIndex == glyphIndex ||
                        (queryIndex == 0 && (glyphIndex == 1 || glyphIndex == preferred)) ||
                        (glyphIndex == 0 && (queryIndex == 1 || queryIndex == preferred));
                    const bool strictExpected = queryIndex == glyphIndex;
                    if(ExpectMatch(enclosureDatabase, expressions[queryIndex], glyphs[glyphIndex]) != expected ||
                        ExpectMatchWithOptions(enclosureDatabase, expressions[queryIndex], strictEnclosure,
                            glyphs[glyphIndex]) != strictExpected)
                        return Fail("Internal enclosure inference reversed an implication or unified different premises.");
                    const std::string search = std::string("<search=") + expressions[queryIndex] + ">";
                    if(ExpectMatch(enclosureDatabase, search.c_str(), glyphs[glyphIndex]) != expected)
                        return Fail("Component search did not follow internal enclosure implication direction.");
                }
            }
            const char* wrongHorizontal[] = {
                u8"⿸⿸甲丙乙", u8"⿹⿹甲丙乙", u8"⿺⿺甲丙乙", u8"⿽⿽甲丙乙"};
            if(index < 4 && ExpectMatch(enclosureDatabase, wrongHorizontal[index], verticalGlyph.c_str()))
                return Fail("Internal enclosure inference exchanged distinct B/C components.");
        }
        if(ExpectMatch(enclosureDatabase, u8"⿸厂⿸⬚⬚", u8"㕃") ||
            ExpectMatch(enclosureDatabase, u8"⿸厂⿸⬚⬚", u8"㕎") ||
            ExpectMatch(enclosureDatabase, u8"⿸厂⿸⬚⬚", u8"厣") ||
            ExpectMatchWithOptions(enclosureDatabase, u8"⿸厂⿸⬚⬚", strictEnclosure, u8"㕎") ||
            ExpectMatch(enclosureDatabase, u8"<search=⿸厂⿸⬚⬚>", u8"㕎") ||
            ExpectMatch(enclosureDatabase, u8"⿸厂⿱⬚⬚", u8"\uE2B0"))
            return Fail("Internal enclosure inference matched a premise from its conclusion.");
        if(!ExpectMatch(enclosureDatabase, u8"⿸⿸厂⬚⬚", u8"㕂") ||
            !ExpectMatch(enclosureDatabase, u8"⿸⿸厂⬚⬚", u8"㕎") ||
            ExpectMatchWithOptions(enclosureDatabase, u8"⿸⿸厂⬚⬚", strictEnclosure, u8"㕂"))
            return Fail("Left-nested query did not find its vertical-layout premise.");
        if(!ExpectMatch(enclosureDatabase, u8"⿸⿸<var=a><var=a>乙", u8"\uE320") ||
            ExpectMatch(enclosureDatabase, u8"⿸⿸<var=a><var=a>乙", u8"\uE321"))
            return Fail("Directed internal inference lost repeated-variable binding or component order.");
        IDSOwner leftNestedQuery = ParseIDSOwned(u8"⿸⿸厂⬚⬚");
        const auto leftNestedDetails = enclosureDatabase.MatchDetailed(leftNestedQuery.get());
        const auto inferred = std::find_if(leftNestedDetails.begin(), leftNestedDetails.end(),
            [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"㕂"); });
        if(inferred == leftNestedDetails.end() || inferred->matchPaths.size() < 3 ||
            std::any_of(inferred->matchPaths.begin(), inferred->matchPaths.end(),
                [](const IDSMatchPath& path) { return path.queryPath == "/"; }))
            return Fail("Directed inference did not trace the individual premise components.");
        IDSOwner nestedEnclosureQuery = ParseIDSOwned(u8"⿸厂⿸⬚⬚");
        const auto nestedEnclosureDetails = enclosureDatabase.MatchDetailed(nestedEnclosureQuery.get());
        const auto actualNestedEnclosure = std::find_if(nestedEnclosureDetails.begin(), nestedEnclosureDetails.end(),
            [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"\uE2B0"); });
        if(actualNestedEnclosure == nestedEnclosureDetails.end() || actualNestedEnclosure->matchPaths.empty() ||
            std::all_of(actualNestedEnclosure->matchPaths.begin(), actualNestedEnclosure->matchPaths.end(),
                [](const IDSMatchPath& path) { return path.path.empty() || path.path == "/"; }))
            return Fail("An actual nested enclosure lost its detailed child paths.");
        if(!ExpectMatch(enclosureDatabase, u8"⿸厂⿱⬚⬚", u8"㕎"))
            return Fail("The actual vertical inner arrangement no longer matched its explicit structure query.");
        const auto promotedEnclosure = std::find_if(nestedEnclosureDetails.begin(), nestedEnclosureDetails.end(),
            [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"㕄"); });
        if(!ExpectMatchWithOptions(enclosureDatabase, u8"⿸厂⿸⬚⬚", strictEnclosure, u8"㕄") ||
            promotedEnclosure == nestedEnclosureDetails.end() || promotedEnclosure->matchPaths.size() < 3 ||
            std::none_of(promotedEnclosure->matchPaths.begin(), promotedEnclosure->matchPaths.end(),
                [](const IDSMatchPath& path) { return path.queryPath == "/child[1]/child[1]"; }))
            return Fail("An exact promoted enclosure did not trace its original inner component.");
        IDSOwner anchoredYanQuery = ParseIDSOwned(u8"⿸⿸厂犬甲");
        const auto anchoredYanDetails = enclosureDatabase.MatchDetailed(anchoredYanQuery.get());
        const auto nestedYan = std::find_if(anchoredYanDetails.begin(), anchoredYanDetails.end(),
            [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"厣"); });
        if(nestedYan == anchoredYanDetails.end() || nestedYan->matchPaths.size() < 2 ||
            std::none_of(nestedYan->matchPaths.begin(), nestedYan->matchPaths.end(),
                [](const IDSMatchPath& path) { return path.path == "/child[0].ids[0]"; }))
            return Fail("An exact internal enclosure reassociation did not trace the original component.");
        if(!ExpectMatch(enclosureDatabase, u8"⿸⿸甲乙丙", u8"\uE250") ||
            !ExpectMatch(enclosureDatabase, u8"⿵⿵甲乙丙", u8"\uE254"))
            return Fail("A left-nested query failed to find its arrangement premise.");
        if(ExpectMatch(enclosureDatabase, u8"⿵甲⿱乙丙", u8"\uE251") ||
            ExpectMatch(enclosureDatabase, u8"⿵甲⿱乙丙", u8"\uE253"))
            return Fail("An internal enclosure relaxation ignored its position.");
        if(!ExpectMatch(enclosureDatabase, u8"⿸尸⿱米女", u8"\uE252") ||
            !ExpectMatch(enclosureDatabase, u8"⿸厂⿱⬚⬚", u8"厣"))
            return Fail("The default inner layout did not match a left-nested candidate.");
        for(const char* glyph: {u8"𨸅", u8"𨸆", u8"𬮠"})
            if(!ExpectMatch(enclosureDatabase, u8"⿵闩⬚", glyph) ||
                !ExpectMatch(enclosureDatabase, u8"<search=⿵闩⬚>", glyph))
                return Fail("An encoded left-nested query failed to find its arrangement premise.");
        if(!ExpectMatch(enclosureDatabase, u8"⿵闵⬚", u8"𫔳") ||
            !ExpectMatch(enclosureDatabase, u8"<search=⿵闵⬚>", u8"𫔳"))
            return Fail("Ordinary component suffix matching was lost during directed inference.");
        if(!ExpectMatch(enclosureDatabase, u8"⿵⿵门\uE260t⬚", u8"\uE255"))
            return Fail("Structural same-base suffix equivalence was lost in enclosure matching.");
        if(!ExpectMatch(enclosureDatabase, u8"⿸丁⿱中丙", u8"\uE330") ||
            ExpectMatchWithOptions(enclosureDatabase, u8"⿸丁⿱中丙", strictEnclosure, u8"\uE330") ||
            ExpectMatch(enclosureDatabase, u8"⿸丁⿸中丙", u8"\uE330") ||
            ExpectMatch(enclosureDatabase, u8"⿸丁⿰中丙", u8"\uE330"))
            return Fail("Unknown enclosure capability did not retain only the default inner axis.");
        if(!ExpectMatch(enclosureDatabase, u8"⿸<var=a>⿱<var=a>乙", u8"\uE333") ||
            ExpectMatch(enclosureDatabase, u8"⿸<var=a>⿱<var=a>乙", u8"\uE334"))
            return Fail("Default inner layout lost repeated-variable bindings.");
        auto replaceEvidence = [&](const char* expression) {
            IDSImportReader reader = [=](const IDSImportRecordCallback& emit, std::string&) {
                if(expression == nullptr) return true;
                IDSImportRecord record;
                record.glyphs = {u8"\uE332"};
                record.expression = record.ids = expression;
                return emit(record);
            };
            return enclosureDatabase.ReimportPrivateDB(reader) == 0;
        };
        if(!replaceEvidence(u8"⿹中己") || ExpectMatch(enclosureDatabase, u8"⿸丁⿸中丙", u8"\uE330") ||
            !replaceEvidence(u8"⿸[1]中己") || ExpectMatch(enclosureDatabase, u8"⿸丁⿸中丙", u8"\uE330") ||
            !replaceEvidence(u8"⿸中己") || !ExpectMatch(enclosureDatabase, u8"⿸丁⿸中丙", u8"\uE330") ||
            ExpectMatch(enclosureDatabase, u8"⿸丁⿸中t丙", u8"\uE331") ||
            ExpectMatchWithOptions(enclosureDatabase, u8"⿸丁⿸中丙", strictEnclosure, u8"\uE330") ||
            !ExpectMatch(enclosureDatabase, u8"<search=⿸丁⿸中丙>", u8"\uE330"))
            return Fail("Conditional enclosure reversal ignored its direction, position, suffix or strict mode.");
        IDSOwner conditionalQuery = ParseIDSOwned(u8"⿸丁⿸中丙");
        const auto conditionalDetails = enclosureDatabase.MatchDetailed(conditionalQuery.get());
        const auto conditional = std::find_if(conditionalDetails.begin(), conditionalDetails.end(),
            [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"\uE330"); });
        if(conditional == conditionalDetails.end() || conditional->matchPaths.size() < 3 ||
            std::any_of(conditional->matchPaths.begin(), conditional->matchPaths.end(),
                [](const IDSMatchPath& path) { return path.path == "/"; }))
            return Fail("Conditional enclosure reversal did not preserve actual component paths.");
        {
            IDSdatabase reloaded("enclosure-reassociation");
            if(!ExpectMatch(reloaded, u8"⿸丁⿸中丙", u8"\uE330"))
                return Fail("Enclosure capability was not rebuilt after SQLite reload.");
        }
        if(!replaceEvidence(u8"己")) {
            std::cerr << enclosureDatabase.GetLastError() << std::endl;
            return Fail("Replacing private enclosure evidence failed.");
        }
        if(ExpectMatch(enclosureDatabase, u8"⿸丁⿸中丙", u8"\uE330"))
            return Fail("Removing private evidence did not revoke conditional enclosure reversal.");
        const char* directions[] = {u8"⿸", u8"⿹", u8"⿺", u8"⿽", u8"⿵", u8"⿶", u8"⿷", u8"⿼"};
        for(size_t evidence = 0; evidence < 8; ++evidence) {
            const std::string proof = std::string(directions[evidence]) + u8"申己";
            if(!replaceEvidence(proof.c_str())) return Fail("Could not replace directional enclosure evidence.");
            for(size_t direction = 0; direction < 8; ++direction) {
                const std::string prefix = std::string(directions[direction]) + u8"丁";
                const std::string nested = prefix + directions[direction] + u8"申丙";
                const bool vertical = direction < 2 || direction == 4 || direction == 5;
                const bool reverse = direction == 3 || direction == 5 || direction == 7;
                const std::string axis = vertical ? u8"⿱" : u8"⿰";
                const std::string ordered = reverse ? u8"丙申" : u8"申丙";
                const std::string preferredQuery = prefix + axis + ordered;
                const std::string glyph = Ideograph(uint32_t(0xE340 + direction)).toString();
                if(ExpectMatch(enclosureDatabase, nested.c_str(), glyph.c_str()) != (direction == evidence) ||
                    !ExpectMatch(enclosureDatabase, preferredQuery.c_str(), glyph.c_str()) ||
                    ExpectMatchWithOptions(enclosureDatabase, preferredQuery.c_str(), strictEnclosure, glyph.c_str()))
                    return Fail("Default axes or conditional capability leaked between enclosure directions.");
            }
        }
    }
    std::remove("db/enclosure-reassociation.dat");
    std::remove("db/enclosure-reassociation.sqlite");

    // 两边包围：正向组合保留，逆向严格选择实例分支或默认的交叉轴布局。
    {
        const char* ordinary[] = {u8"⿱甲⿰乙丙", u8"⿰甲⿱乙丙", u8"⿱甲⿰丙乙", u8"⿰⿱甲丙乙",
            u8"⿱⿰甲丙乙", u8"⿰甲⿱丙乙", u8"⿱⿰丙甲乙", u8"⿰⿱丙甲乙"};
        const char* directions[] = {u8"⿸", u8"⿸", u8"⿹", u8"⿹", u8"⿺", u8"⿺", u8"⿽", u8"⿽"};
        const char* remainders[] = {u8"乙", u8"乙", u8"乙", u8"甲", u8"甲", u8"乙", u8"甲", u8"甲"};
        std::remove("db/corner-decomposition.sqlite");
        {
            std::ofstream source("db/corner-decomposition.dat");
            for(size_t i = 0; i < 8; ++i) {
                const char* axis = i % 2 == 0 ? u8"⿱" : u8"⿰";
                const std::string wrapper = Ideograph(uint32_t(0xEC80 + i)).toString();
                source << Ideograph(uint32_t(0xEC00 + i)).toString() << '\t' << cornerCases[i].enclosure << '\n';
                source << wrapper << '\t' << axis << u8"甲乙\n";
                source << Ideograph(uint32_t(0xEC10 + i)).toString() << '\t' << directions[i] << wrapper << u8"丙\n";
                source << Ideograph(uint32_t(0xEC20 + i)).toString() << '\t' << axis << cornerCases[i].enclosure << u8"丁\n";
            }
            source << u8"\uECC0\t⿸⿱甲乙\U000E0100丙\n\uECC1\t⿸⿱甲乙t丙\n";
            source << u8"\uECC2\t⿸⿰甲乙⿱丁戊\n\uECC3\t⿸⿰甲乙己\n己\t⿱丁戊\n";
            source << u8"\uECC4\t⿸▤[申=0:2](甲乙)丙\n\uECC5\t⿸[1]⿱甲乙丙\n";
            source << u8"\uECC6\t⿸⿱甲甲丙\n";
        }
        {
            IDSdatabase db("corner-decomposition");
            if(db.ImportDB("db/corner-decomposition.dat") != 0)
                return Fail("Could not import conditional corner-decomposition cases.");
            IDSqueryOptions strict;
            strict.strictEnclosureMatch = true;
            auto verify = [&](size_t i, bool hasInstance) {
                const std::string glyph = Ideograph(uint32_t(0xEC00 + i)).toString();
                const std::string named = Ideograph(uint32_t(0xEC10 + i)).toString();
                const std::string parent = Ideograph(uint32_t(0xEC20 + i)).toString();
                const char* axis = i % 2 == 0 ? u8"⿱" : u8"⿰";
                const char* queries[] = {cornerCases[i].regrouped, ordinary[i]};
                for(size_t branch = 0; branch < 2; ++branch) {
                    const bool expected = branch == 0 ? hasInstance : !hasInstance;
                    const bool strictExpected = branch == 0 && hasInstance;
                    const std::string search = std::string("<search=") + queries[branch] + ">";
                    const std::string parentQuery = std::string(axis) + queries[branch] + u8"丁";
                    if(ExpectMatch(db, queries[branch], glyph.c_str()) != expected ||
                        ExpectMatch(db, queries[branch], named.c_str()) != expected ||
                        ExpectMatchWithOptions(db, queries[branch], strict, glyph.c_str()) != strictExpected ||
                        ExpectMatch(db, search.c_str(), glyph.c_str()) != expected ||
                        ExpectMatch(db, parentQuery.c_str(), parent.c_str()) != expected ||
                        ExpectMatchWithOptions(db, parentQuery.c_str(), strict, parent.c_str()) != strictExpected) {
                        std::cerr << "corner rule=" << i << " branch=" << branch << " evidence=" << hasInstance << std::endl;
                        return false;
                    }
                }
                std::string wildcard = cornerCases[i].regrouped;
                wildcard.replace(wildcard.find(remainders[i]), std::string(remainders[i]).size(), u8"⬚");
                if(ExpectMatch(db, wildcard.c_str(), glyph.c_str()) != hasInstance) return false;
                IDSOwner query = ParseIDSOwned(hasInstance ? cornerCases[i].regrouped : ordinary[i]);
                const auto details = db.MatchDetailed(query.get());
                const auto found = std::find_if(details.begin(), details.end(), [&](const IDSMatchDetail& detail) {
                    return detail.glyph == Ideograph(named);
                });
                return found != details.end() && found->matchPaths.size() >= 3 &&
                    std::none_of(found->matchPaths.begin(), found->matchPaths.end(), [](const IDSMatchPath& path) {
                        return path.path == "/" || path.queryPath == "/";
                    });
            };
            for(size_t i = 0; i < 8; ++i)
                if(!verify(i, false)) return Fail("A corner used the old unconditional reverse enclosure rule.");
            if(!ExpectMatch(db, u8"⿰甲▤(乙丁戊)", u8"\uECC2") ||
                !ExpectMatch(db, u8"⿰甲▤(乙丁戊)", u8"\uECC3") ||
                ExpectMatch(db, ordinary[0], u8"\uECC4") || ExpectMatch(db, ordinary[0], u8"\uECC5"))
                return Fail("Corner decomposition lost content normalization or ignored origin and position boundaries.");
            auto replaceEvidence = [&](const char* text) {
                IDSImportReader reader = [=](const IDSImportRecordCallback& emit, std::string&) {
                    IDSImportRecord record;
                    record.glyphs = {u8"\uECFF"};
                    record.expression = record.ids = text;
                    return emit(record);
                };
                return db.ReimportPrivateDB(reader) == 0;
            };
            for(size_t proof = 0; proof < 8; ++proof) {
                const std::string evidence = std::string(directions[proof]) + remainders[proof] + u8"戊";
                if(!replaceEvidence(evidence.c_str())) return Fail("Could not import corner capability evidence.");
                for(size_t i = 0; i < 8; ++i) {
                    const bool hasInstance = std::string(directions[i]) == directions[proof] &&
                        std::string(remainders[i]) == remainders[proof];
                    if(!verify(i, hasInstance))
                        return Fail("Corner decomposition failed its exclusive direction or actual-component condition.");
                }
            }
            for(const char* evidence: {u8"⿸[1]乙戊", u8"⿸乙t戊", u8"⿸乙\U000E0100戊"}) {
                if(!replaceEvidence(evidence)) return Fail("Could not replace qualified corner evidence.");
                if(!verify(0, false) || !verify(1, false))
                    return Fail("Corner evidence leaked between positions, suffixes or IVS.");
            }
            if(!ExpectMatch(db, u8"⿱甲⿸乙\U000E0100丙", u8"\uECC0") ||
                ExpectMatch(db, u8"⿱甲⿰乙\U000E0100丙", u8"\uECC0"))
                return Fail("An exact-IVS enclosure instance did not select the corresponding branch.");
            if(!replaceEvidence(u8"⿸乙戊") || !verify(0, true))
                return Fail("Could not restore corner enclosure evidence.");
            IDSqueryOptions noPaths;
            noPaths.trackMatchPaths = false;
            IDSOwner query = ParseIDSOwned(cornerCases[0].regrouped);
            const auto detailed = db.MatchDetailed(query.get(), noPaths);
            if(std::none_of(detailed.begin(), detailed.end(), [](const IDSMatchDetail& detail) {
                   return detail.glyph == Ideograph(u8"\uEC00") && detail.matchPaths.empty();
               })) return Fail("Conditional corner decomposition ignored optional path tracing.");
            {
                IDSdatabase reloaded("corner-decomposition");
                if(!ExpectMatch(reloaded, cornerCases[0].regrouped, u8"\uEC00") ||
                    ExpectMatch(reloaded, ordinary[0], u8"\uEC00"))
                    return Fail("Reloading the database lost exclusive corner evidence.");
            }
            if(!replaceEvidence(u8"戊") || !verify(0, false))
                return Fail("Removing a private instance did not restore the ordinary-layout branch.");
            if(!replaceEvidence(u8"⿸甲戊") ||
                !ExpectMatch(db, u8"⿱<var=x>⿸<var=x>丙", u8"\uECC6") ||
                ExpectMatch(db, u8"⿱<var=x>⿸<var=x>丙", u8"\uEC00") ||
                ExpectMatch(db, u8"⿱<var=x>⿰<var=x>丙", u8"\uECC6") ||
                !replaceEvidence(u8"戊") ||
                !ExpectMatch(db, u8"⿱<var=x>⿰<var=x>丙", u8"\uECC6") ||
                ExpectMatch(db, u8"⿱<var=x>⿸<var=x>丙", u8"\uECC6"))
                return Fail("Conditional corner layouts lost repeated variables or used the query as capability evidence.");
        }
        std::remove("db/corner-decomposition.dat");
        std::remove("db/corner-decomposition.sqlite");
        std::remove("db/corner-forward.sqlite");
        {
            std::ofstream source("db/corner-forward.dat");
            for(size_t i = 0; i < 8; ++i) {
                source << Ideograph(uint32_t(0xEC40 + i)).toString() << '\t' << cornerCases[i].regrouped << '\n';
                source << Ideograph(uint32_t(0xEC50 + i)).toString() << '\t' << ordinary[i] << '\n';
            }
        }
        {
            IDSdatabase db("corner-forward");
            if(db.ImportDB("db/corner-forward.dat") != 0) return Fail("Could not import corner forward rules.");
            IDSqueryOptions strict;
            strict.strictEnclosureMatch = true;
            for(size_t i = 0; i < 8; ++i) {
                const std::string nested = Ideograph(uint32_t(0xEC40 + i)).toString();
                const std::string plain = Ideograph(uint32_t(0xEC50 + i)).toString();
                if(!ExpectMatch(db, cornerCases[i].enclosure, nested.c_str()) ||
                    !ExpectMatchWithOptions(db, cornerCases[i].enclosure, strict, nested.c_str()) ||
                    !ExpectMatch(db, cornerCases[i].enclosure, plain.c_str()) ||
                    ExpectMatchWithOptions(db, cornerCases[i].enclosure, strict, plain.c_str()))
                    return Fail("Replacing inverse rules removed an existing forward combination.");
            }
        }
        std::remove("db/corner-forward.dat");
        std::remove("db/corner-forward.sqlite");
    }

    // 上/下三边包围的特例优先于旧拆解，父层视图与正向组合共用同一条件。
    {
        std::remove("db/vertical-enclosure.sqlite");
        {
            std::ofstream source("db/vertical-enclosure.dat");
            source << u8"亠\t⿱丶一\n亡\t⿱亠𠃊\n吂\t⿱亡口\n吂T\t⿱亡口\n";
            source << u8"䏎\t⿰月凡\n䏎T\t⿰⺼凡\n𣎆\t⿱吂䏎\n";
            source << u8"嬴\t⿵𣎆女\n羸\t⿵𣎆羊\n赢\t⿵𣎆贝\n";
            source << u8"齐\t⿱文⿰丿丨\n斉\t⿵齐二\n弜\t⿰弓弓\n𩰲\t⿱弜鬲\n鬻\t⿶𩰲米T\n";
            source << u8"\uED00\t⿵⿱吂T䏎T女\n\uED01\t⿵⿱甲⿰丿⺃乙\n";
            source << u8"\uED02\t⿵⿱甲⿰丿乚乙\n\uED03\t⿵⿱甲⿰㇒丨乙\n";
            source << u8"\uED04\t⿵⿱甲⿰#(P)#(S)乙\n\uED05\t⿵⿱甲⿰月凡乙\n";
            source << u8"\uED06\t⿵⿱吂⿰日凡乙\n\uED07\t⿵⿱吂⿰月⿹㇈乂女\n";
            source << u8"\uED08\t⿵𣎆月\n\uED09\t⿱⿵𣎆女心\n\uED0A\t⿵[1]𣎆女\n";
            source << u8"\uED0B\t⿵▤[申=0:2](吂䏎)女\n";
            source << u8"\uED0D\t⿵𣎆⿰木木\n林\t⿰木木\n\uED0E\t⿵𣎆林\n";
            source << u8"\uED80\t⿰甲甲\n\uED81\t⿰甲t甲w\n\uED82\t⿰甲乙\n\uED83\t⿱甲甲\n";
            source << u8"\uED84\t\uED80\n";
            const char* a[] = {u8"\uED80", u8"\uED81", u8"\uED82", u8"\uED83", u8"\uED84", u8"\uED80t"};
            for(size_t i = 0; i < 6; ++i)
                source << Ideograph(uint32_t(0xED10 + i)).toString() << u8"\t⿶⿱" << a[i] << u8"乙丙\n";
            const char* exceptions[] = {u8"北", u8"𨺅", u8"𦥑y", u8"行"};
            for(size_t i = 0; i < 4; ++i)
                source << Ideograph(uint32_t(0xED20 + i)).toString() << u8"\t⿶⿱" << exceptions[i] << u8"乙丙\n";
            source << u8"\uED28\t⿶⿱⿰甲甲乙丙\n\uED29\t⿱⿶𩰲米T心\n\uED2A\t⿶[1]𩰲米T\n";
            source << u8"\uED30\t⿱吂⿲月女凡\n\uED31\t⿱⿴弜米T鬲\n";
            source << u8"\uED32\t⿱吂⿵䏎女\n\uED33\t⿱⿶弜米T鬲\n";
        }
        {
            IDSdatabase db("vertical-enclosure");
            if(db.ImportDB("db/vertical-enclosure.dat") != 0) return Fail("Could not import vertical enclosure rules.");
            IDSqueryOptions strict;
            strict.strictEnclosureMatch = true;
            struct Case { const char* query; const char* glyph; bool expected; };
            const Case cases[] = {
                {u8"⿱吂⿲月女凡", u8"嬴", true}, {u8"⿱吂⿵䏎女", u8"嬴", false},
                {u8"⿱⬚⿵⬚⬚", u8"嬴", false}, {u8"⿱吂⿲⺼女凡", u8"\uED00", true},
                {u8"⿱甲⿲丿乙⺃", u8"\uED01", true}, {u8"⿱甲⿲丿乙乚", u8"\uED02", false},
                {u8"⿱甲⿵⿰丿乚乙", u8"\uED02", true}, {u8"⿱甲⿲㇒乙丨", u8"\uED03", false},
                {u8"⿱甲⿲#(P)乙#(S)", u8"\uED04", false},
                {u8"⿱甲⿲月乙凡", u8"\uED05", false}, {u8"⿱甲⿵⿰月凡乙", u8"\uED05", true},
                {u8"⿱吂⿲日乙凡", u8"\uED06", false}, {u8"⿱吂⿲月女⿹㇈乂", u8"\uED07", true},
                {u8"⿱⿱吂⿲月女凡心", u8"\uED09", true},
                {u8"⿱吂⿲月女凡", u8"\uED0A", false}, {u8"⿱吂⿲月女凡", u8"\uED0B", false},
                {u8"⿱吂▥(月木木凡)", u8"\uED0D", true}, {u8"⿱吂▥(月木木凡)", u8"\uED0E", true},
                {u8"⿱⿴弜米T鬲", u8"鬻", true}, {u8"⿱⿶弜米T鬲", u8"鬻", false},
                {u8"⿱⿴弜米T鬲", u8"\uED2A", false}, {u8"⿱⿱⿴弜米T鬲心", u8"\uED29", true},
                {u8"⿱⿴⿰甲甲丙乙", u8"\uED28", true},
                {u8"⿵𣎆女", u8"\uED30", true}, {u8"⿶𩰲米T", u8"\uED31", true},
                {u8"⿵𣎆女", u8"\uED32", true}, {u8"⿶𩰲米T", u8"\uED33", true},
                {u8"⿵⬚⬚", u8"\uED30", true}, {u8"⿶⬚⬚", u8"\uED31", true}};
            for(const auto& item: cases) {
                const bool actual = ExpectMatch(db, item.query, item.glyph);
                if(actual != item.expected || ExpectMatchWithOptions(db, item.query, strict, item.glyph) != item.expected) {
                    std::cerr << "vertical query=" << item.query << " glyph=" << item.glyph << " expected=" << item.expected << std::endl;
                    return Fail("A vertical enclosure ignored its conditional layout or forward direction.");
                }
            }
            const char* a[] = {u8"\uED80", u8"\uED81", u8"\uED82", u8"\uED83", u8"\uED84", u8"\uED80t"};
            for(size_t i = 0; i < 6; ++i) {
                const bool special = i == 0 || i == 1 || i == 4;
                const std::string glyph = Ideograph(uint32_t(0xED10 + i)).toString();
                const std::string full = std::string(u8"⿱⿴") + a[i] + u8"丙乙";
                const std::string below = std::string(u8"⿱⿶") + a[i] + u8"丙乙";
                if(ExpectMatch(db, full.c_str(), glyph.c_str()) != special ||
                    ExpectMatch(db, below.c_str(), glyph.c_str()) == special)
                    return Fail("Repeated frames borrowed a suffix, accepted vertical repetition or confused different glyphs.");
            }
            const char* exceptions[] = {u8"北", u8"𨺅", u8"𦥑y", u8"行"};
            for(size_t i = 0; i < 4; ++i) {
                const std::string glyph = Ideograph(uint32_t(0xED20 + i)).toString();
                const std::string query = std::string(u8"⿱⿴") + exceptions[i] + u8"丙乙";
                if(!ExpectMatch(db, query.c_str(), glyph.c_str())) return Fail("A below-enclosure exception was missed.");
            }
            if(!ExpectMatch(db, u8"⿱吂⿲<var=x><var=x>凡", u8"\uED08") ||
                ExpectMatch(db, u8"⿱吂⿲<var=x><var=x>凡", u8"嬴") ||
                !ExpectMatch(db, u8"<search=⿱吂⿲月女凡>", u8"嬴") ||
                ExpectMatch(db, u8"<search=⿱吂⿵䏎女>", u8"嬴") ||
                !ExpectMatch(db, u8"<search=⿱⿴弜米T鬲>", u8"鬻"))
                return Fail("Search or repeated-variable semantics were lost in vertical enclosure layouts.");
            for(const auto& item: cases) {
                if(!item.expected) continue;
                IDSOwner query = ParseIDSOwned(item.query);
                const auto details = db.MatchDetailed(query.get());
                const auto found = std::find_if(details.begin(), details.end(), [&](const IDSMatchDetail& detail) {
                    return detail.glyph == Ideograph(item.glyph);
                });
                if(found == details.end() || found->matchPaths.size() < 3)
                    return Fail("A vertical enclosure layout did not trace its original components.");
                for(const auto& path: found->matchPaths)
                    if(!IsValidCandidatePath(db, found->matchedIDS, path.path)) {
                        std::cerr << "invalid vertical path=" << path.path << " IDS=" << found->matchedIDS << std::endl;
                        return Fail("A vertical enclosure path points outside the original IDS tree.");
                    }
            }
            IDSqueryOptions untracked;
            untracked.trackMatchPaths = false;
            IDSOwner query = ParseIDSOwned(u8"⿱吂⿲月女凡");
            const auto results = db.MatchDetailed(query.get(), untracked);
            if(std::none_of(results.begin(), results.end(), [](const IDSMatchDetail& detail) {
                   return detail.glyph == Ideograph(u8"嬴") && detail.matchPaths.empty();
               })) return Fail("Vertical enclosure layouts ignored optional path tracing.");
        }
        {
            IDSdatabase reloaded("vertical-enclosure");
            if(!ExpectMatch(reloaded, u8"⿱吂⿲月女凡", u8"嬴") ||
                ExpectMatch(reloaded, u8"⿱吂⿵䏎女", u8"嬴") ||
                !ExpectMatch(reloaded, u8"⿱⿴弜米T鬲", u8"鬻"))
                return Fail("Vertical enclosure rules required a database reimport.");
        }
        std::remove("db/vertical-enclosure.dat");
        std::remove("db/vertical-enclosure.sqlite");
    }

    // 三边包围的补边推导：正向无条件，反向只允许拆下完整的名单笔形。
    {
        struct CompletionRule { const char* surround; const char* axis; const char* first; const char* last; };
        const CompletionRule rules[] = {
            {u8"⿵", u8"⿰", u8"⿸", u8"⿹"}, {u8"⿶", u8"⿰", u8"⿺", u8"⿽"},
            {u8"⿷", u8"⿱", u8"⿸", u8"⿺"}, {u8"⿼", u8"⿱", u8"⿹", u8"⿽"}};
        struct Boundary { const char* a; const char* b; bool simpleA; bool simpleB; };
        const Boundary boundaries[] = {
            {u8"甲", u8"乙", false, false}, {u8"一", u8"乙", true, false},
            {u8"甲", u8"丨", false, true}, {"#(H)", "#(Sg)", true, true},
            {u8"㇀", u8"㇚", true, true}, {u8"二", u8"㇄", false, false},
            {"#(HSg)", "#(SHw)", false, false}, {u8"\uE404", u8"\uE405", false, false},
            {u8"\uE400t", u8"\uE401", false, true}, {u8"#(㇃)", u8"#(亅)", true, true},
            {u8"一unknown", u8"\uE400t", false, false},
            {u8"㇏", u8"丶", true, true}, {u8"㇁", u8"㇂", true, true},
            {u8"㇃", u8"㇖", true, true}, {u8"㇢", u8"㇒", true, true},
            {"#(Hg)", "#(Pg)", true, true}, {"#(Wg)", "#(Ng)", true, true},
            {u8"#(一)", u8"#(㇚)", true, true}, {u8"㇐", u8"㇑", true, true},
            {u8"\uE406", u8"\uE407", false, false}};
        struct CompletionCase { std::string expressions[3]; std::string glyphs[3]; bool simpleA, simpleB; };
        std::vector<CompletionCase> cases;
        for(const auto& rule: rules)
            for(const auto& boundary: boundaries) {
                CompletionCase item;
                item.expressions[0] = std::string(rule.surround) + rule.axis + boundary.a + boundary.b + u8"丙";
                item.expressions[1] = std::string(rule.axis) + rule.first + boundary.a + u8"丙" + boundary.b;
                item.expressions[2] = std::string(rule.axis) + boundary.a + rule.last + boundary.b + u8"丙";
                item.simpleA = boundary.simpleA;
                item.simpleB = boundary.simpleB;
                for(size_t i = 0; i < 3; ++i)
                    item.glyphs[i] = Ideograph(uint32_t(0xE500 + cases.size() * 3 + i)).toString();
                cases.push_back(std::move(item));
            }
        std::remove("db/enclosure-completion.sqlite");
        {
            std::ofstream source("db/enclosure-completion.dat");
            source << u8"一\t#(H)\n丨\t#(S)\n亅\t#(Sg)\n二\t⿱一一\n";
            source << u8"㇀\t#(T)\n㇄\t#(SHw)\n";
            source << u8"\uE400\t#(H)\n\uE400t\t#(HSg)\n\uE401\t\uE400\n";
            source << u8"\uE402\t\uE403\n\uE403\t\uE402\n";
            source << u8"\uE404\t#(H丨)\n\uE405\t#(-H)\n";
            source << u8"\uE406\t#(HbS)\n\uE407\t#(Hz)\n";
            for(const auto& item: cases)
                for(size_t i = 0; i < 3; ++i) source << item.glyphs[i] << '\t' << item.expressions[i] << '\n';
            source << u8"匸\t⿱一𠃊\n𠃊\t#(SH)\n";
            source << u8"\uE410\t⿷匸丙\n\uE411\t⿷[1]匸丙\n";
            source << u8"\uE412\t⿷▤[甲=0:2](一𠃊)丙\n";
            source << u8"\uE413\t⿷▤(一丨乙)丙\n";
            source << u8"\uE414\t⿷▤(甲一丨)丙\n";
            source << u8"\uE415\t⿷⿱\uE402\uE403丙\n";
            source << u8"\uE416\t⿷⿱一一丙\n\uE417\t⿷⿱一丨丙\n";
            source << u8"十\t⿻一丨\n土\t⿱十一\n士\t{士}⿱十一\n";
            source << u8"圡\t⿷土丶\n压\t⿸厂圡\n";
            source << u8"\uE418\t▤[甲=0:2](十一)\n\uE419\t⿷\uE418丶\n";
            source << u8"厊\t⿸厂牙\n牙\t⿹𡕒g丿\n牙y\t⿱厂s才\n";
            source << u8"厜\t⿸厂垂\n垂\t⿻𡈼龷\n";
            source << u8"鳫\t⿸厂鳥\n鳥\t⿴烏一\n烏\t⿱丿灬\n";
            source << u8"㕋\t⿸厂金\n金\t⿻全丷\n金d.\t⿱人d⿻王丷\n";
        }
        IDSdatabase db("enclosure-completion");
        if(db.ImportDB("db/enclosure-completion.dat") != 0)
            return Fail("Could not import three-sided enclosure completion cases.");
        IDSqueryOptions strict;
        strict.strictEnclosureMatch = true;
        if(!ExpectMatch(db, u8"⿸厂⿱⬚⬚", u8"压") ||
            !ExpectMatch(db, u8"<search=⿸厂⿱⬚⬚>", u8"压") ||
            ExpectMatchWithOptions(db, u8"⿸厂⿱⬚⬚", strict, u8"压") ||
            ExpectMatch(db, u8"⿱⿸十丶一", u8"\uE419"))
            return Fail("A named enclosure's own origin hid its explicit original split or removed a foreign origin.");
        if(!ExpectMatch(db, u8"⿸厂⿱⬚⬚", u8"鳫") ||
            !ExpectMatch(db, u8"<search=⿸厂⿱⬚⬚>", u8"鳫") ||
            ExpectMatchWithOptions(db, u8"⿸厂⿱⬚⬚", strict, u8"鳫"))
            return Fail("Full enclosure completion did not expose the vertical view of 鳫.");
        for(const char* glyph: {u8"厊", u8"厜", u8"㕋"})
            if(ExpectMatch(db, u8"⿸厂⿱⬚⬚", glyph))
                return Fail("Enclosure completion inferred an unsupported overlap, full enclosure or suffix variant.");
        IDSOwner yaQuery = ParseIDSOwned(u8"⿸厂⿱⬚⬚");
        const auto yaDetails = db.MatchDetailed(yaQuery.get());
        const auto ya = std::find_if(yaDetails.begin(), yaDetails.end(),
            [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"压"); });
        if(ya == yaDetails.end() || ya->matchPaths.size() < 4 ||
            std::none_of(ya->matchPaths.begin(), ya->matchPaths.end(), [](const IDSMatchPath& path) {
                return path.queryPath == "/child[1]/child[0]" && path.path == "/child[1].ids[0]/child[1]";
            }))
            return Fail("A wildcard lost one of the original pieces of the promoted corner enclosure.");
        for(const auto& item: cases)
            for(size_t q = 0; q < 3; ++q)
                for(size_t c = 0; c < 3; ++c) {
                    const bool expected = q == c || q == 0 ||
                        (c == 0 && (q == 1 ? item.simpleB : item.simpleA));
                    if(ExpectMatch(db, item.expressions[q].c_str(), item.glyphs[c].c_str()) != expected) {
                        std::cerr << "completion query=" << item.expressions[q] << " candidate=" << item.expressions[c]
                                  << " expected=" << expected << std::endl;
                        return Fail("Three-sided enclosure completion changed direction or boundary conditions.");
                    }
                    if(q != c && ExpectMatchWithOptions(db, item.expressions[q].c_str(), strict, item.glyphs[c].c_str()))
                        return Fail("Strict mode allowed approximate three-sided completion.");
                }
        if(!ExpectMatch(db, u8"⿱一⿺𠃊丙", u8"\uE410") ||
            !ExpectMatch(db, u8"<search=⿱一⿺𠃊丙>", u8"\uE410") ||
            ExpectMatch(db, u8"⿱一⿺𠃊丙", u8"\uE411") ||
            ExpectMatch(db, u8"⿱一⿺𠃊丙", u8"\uE412") ||
            ExpectMatch(db, u8"⿱▤(一丨)⿺乙丙", u8"\uE413") ||
            ExpectMatch(db, u8"⿱⿸甲丙▤(一丨)", u8"\uE414"))
            return Fail("Completion ignored an alias, position, origin boundary or whole-stroke condition.");
        const size_t leftRule = 2 * (sizeof(boundaries) / sizeof(boundaries[0]));
        if(!ExpectMatch(db, u8"⿱⿸⬚丙⬚", cases[leftRule + 2].glyphs[0].c_str()) ||
            ExpectMatch(db, u8"⿱⿸⬚丙⬚", u8"\uE415") ||
            ExpectMatch(db, u8"⿱⬚⿺⬚丙", u8"\uE415"))
            return Fail("A wildcard prevented a qualifying actual boundary stroke from being recognized.");
        if(!ExpectMatch(db, u8"⿱⿸<var=a>丙<var=a>", u8"\uE416") ||
            ExpectMatch(db, u8"⿱⿸<var=a>丙<var=a>", u8"\uE417"))
            return Fail("Three-sided completion lost repeated-variable bindings.");
        for(size_t rule = 0; rule < 4; ++rule) {
            const auto& item = cases[rule * (sizeof(boundaries) / sizeof(boundaries[0])) + 3];
            for(size_t q: {0U, 1U, 2U}) {
                IDSOwner expression = ParseIDSOwned(item.expressions[q]);
                const auto results = db.MatchDetailed(expression.get());
                const std::string& glyph = item.glyphs[q == 0 ? 1 : 0];
                const auto result = std::find_if(results.begin(), results.end(),
                    [&](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(glyph); });
                if(result == results.end() || result->matchPaths.size() < 3 ||
                    std::any_of(result->matchPaths.begin(), result->matchPaths.end(), [](const IDSMatchPath& path) {
                        return path.path == "/" || path.queryPath == "/";
                    }))
                    return Fail("A completion direction lost the individual original component paths.");
            }
        }
        IDSOwner query = ParseIDSOwned(u8"⿱一⿺𠃊丙");
        const auto details = db.MatchDetailed(query.get());
        const auto found = std::find_if(details.begin(), details.end(),
            [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"\uE410"); });
        if(found == details.end() || found->matchPaths.size() < 3 ||
            std::any_of(found->matchPaths.begin(), found->matchPaths.end(),
                [](const IDSMatchPath& path) { return path.path == "/" || path.queryPath == "/"; }))
            return Fail("Three-sided completion lost the original A/B/C match paths.");
        IDSqueryOptions untracked;
        untracked.trackMatchPaths = false;
        const auto noPaths = db.MatchDetailed(query.get(), untracked);
        if(std::none_of(noPaths.begin(), noPaths.end(), [](const IDSMatchDetail& detail) {
            return detail.glyph == Ideograph(u8"\uE410") && detail.matchPaths.empty(); }))
            return Fail("Completion did not respect optional path tracking.");
        std::remove("db/enclosure-completion.dat");
        std::remove("db/enclosure-completion.sqlite");
    }

    // 全包围：优先三段视图，否则按完整单笔画外提；三边视图还须有原始实例。
    {
        struct FullCase {
            std::string glyph, full, bridge, peelA, peelB, semiA, semiB;
            bool repeat, simpleA, simpleB;
        };
        std::vector<FullCase> cases;
        struct Parts { const char* a; const char* b; bool repeat, simpleA, simpleB; };
        const Parts parts[] = {
            {u8"甲", u8"乙", false, false, false}, {u8"一", u8"乙", false, true, false},
            {u8"甲", u8"丨", false, false, true}, {u8"一", u8"一", true, true, true},
            {u8"甲a", u8"甲b", true, false, false}, {"#(H)", "#(S)", false, true, true}};
        for(bool vertical: {true, false}) {
            const std::string axis = vertical ? u8"⿱" : u8"⿰";
            const std::string ternary = vertical ? u8"⿳" : u8"⿲";
            for(const auto& part: parts) {
                FullCase item;
                item.glyph = Ideograph(uint32_t(0xE900 + cases.size())).toString();
                item.full = std::string(u8"⿴") + axis + part.a + part.b + u8"丙";
                item.bridge = ternary + part.a + u8"丙" + part.b;
                item.peelA = axis + part.a + u8"⿴" + part.b + u8"丙";
                item.peelB = axis + u8"⿴" + part.a + u8"丙" + part.b;
                item.semiA = axis + part.a + (vertical ? u8"⿶" : u8"⿼") + part.b + u8"丙";
                item.semiB = axis + (vertical ? u8"⿵" : u8"⿷") + part.a + u8"丙" + part.b;
                item.repeat = part.repeat; item.simpleA = part.simpleA; item.simpleB = part.simpleB;
                cases.push_back(std::move(item));
            }
        }
        std::remove("db/full-enclosure-layout.sqlite");
        {
            std::ofstream source("db/full-enclosure-layout.dat");
            source << u8"一\t#(H)\n丨\t#(S)\n";
            for(size_t i = 0; i < cases.size(); ++i) {
                const auto& item = cases[i];
                source << item.glyph << '\t' << item.full << '\n';
                source << Ideograph(uint32_t(0xE940 + i)).toString() << '\t' << item.peelA << '\n';
                source << Ideograph(uint32_t(0xE960 + i)).toString() << '\t' << item.peelB << '\n';
            }
            source << u8"衣\t⿱甲乙\n北\t⿰甲乙\n𨺅\t⿰甲乙\n𦥑\t⿰甲乙\n行\t⿰甲乙\n";
            source << u8"\uE980\t⿴衣丙\n\uE981\t⿴北丙\n\uE982\t⿴𨺅丙\n\uE983\t⿴𦥑丙\n\uE984\t⿴行丙\n";
            source << u8"\uE985\t⿴[1]⿱一乙丙\n\uE986\t⿴▤[甲=0:2](一乙)丙\n";
            source << u8"\uE987\t⿴⿱⿰甲乙⿰甲乙丙\n\uE988\t⿴⿰⿱甲乙⿱甲乙丙\n";
            source << u8"\uE990\t⿴⿱一丁丙\n\uE991\t⿶丁乙\n";
            source << u8"\uE992\t⿴⿱戊丨丙\n\uE993\t⿵戊乙\n";
            source << u8"\uE994\t⿴⿰一己丙\n\uE995\t⿼己乙\n";
            source << u8"\uE996\t⿴⿰庚丨丙\n\uE997\t⿷庚乙\n";
            source << u8"\uE998\t⿴⿱一辛丙\n\uE999\t⿶辛t乙\n";
            source << u8"\uE99A\t⿴⿱一壬丙\n\uE99B\t⿶[1]壬乙\n";
            source << u8"\uE99C\t⿴⿱⿱甲乙丨丙\n\uE99D\t⿴⿱⿱甲乙⿱甲乙丙\n";
            source << u8"十\t⿻一丨\n土\t⿱十一\n士\t{士}⿱十一\n\uE99E\t⿴土丶\n";
        }
        {
            IDSdatabase db("full-enclosure-layout");
            if(db.ImportDB("db/full-enclosure-layout.dat") != 0)
                return Fail("Could not import full-enclosure layout cases.");
            IDSqueryOptions strict;
            strict.strictEnclosureMatch = true;
            for(size_t i = 0; i < cases.size(); ++i) {
                const auto& item = cases[i];
                const std::string queries[] = {item.bridge, item.peelA, item.peelB, item.semiA, item.semiB};
                const bool expected[] = {item.repeat, !item.repeat && item.simpleA,
                    !item.repeat && item.simpleB, false, false};
                for(size_t q = 0; q < 5; ++q) {
                    if(ExpectMatch(db, queries[q].c_str(), item.glyph.c_str()) != expected[q]) {
                        std::cerr << "full query=" << queries[q] << " candidate=" << item.full
                                  << " expected=" << expected[q] << std::endl;
                        return Fail("Full enclosure inverse guards or priority changed.");
                    }
                    if(ExpectMatchWithOptions(db, queries[q].c_str(), strict, item.glyph.c_str()))
                        return Fail("Strict mode allowed approximate full-enclosure matching.");
                }
                for(uint32_t offset: {0xE940U, 0xE960U})
                    if(!ExpectMatch(db, item.full.c_str(), Ideograph(uint32_t(offset + i)).toString().c_str()))
                        return Fail("Full enclosure forward inference acquired inverse restrictions.");
            }
            for(const char* glyph: {u8"\uE980", u8"\uE981", u8"\uE982", u8"\uE983", u8"\uE984"}) {
                const bool vertical = std::string(glyph) == u8"\uE980";
                if(!ExpectMatch(db, vertical ? u8"⿳甲丙乙" : u8"⿲甲丙乙", glyph))
                    return Fail("A named full-enclosure bridge exception was not recognized.");
            }
            if(ExpectMatch(db, u8"⿱一⿴乙丙", u8"\uE985") ||
                ExpectMatch(db, u8"⿱一⿴乙丙", u8"\uE986") ||
                !ExpectMatch(db, u8"⿳⿰甲乙丙⿰甲乙", u8"\uE987") ||
                !ExpectMatch(db, u8"⿲⿱甲乙丙⿱甲乙", u8"\uE988") ||
                ExpectMatch(db, u8"⿱一⿶辛丙", u8"\uE998") ||
                ExpectMatch(db, u8"⿱一⿶壬丙", u8"\uE99A") ||
                !ExpectMatch(db, u8"⿱⿴十丶一", u8"\uE99E"))
                return Fail("Full enclosure ignored positions, origins or repeated pattern units.");
            const char* evidenceQueries[] = {u8"⿱一⿶丁丙", u8"⿱⿵戊丙丨", u8"⿰一⿼己丙", u8"⿰⿷庚丙丨"};
            for(size_t i = 0; i < 4; ++i) {
                const std::string glyph = Ideograph(uint32_t(0xE990 + i * 2)).toString();
                if(!ExpectMatch(db, evidenceQueries[i], glyph.c_str()))
                    return Fail("A raw directional instance did not enable the corresponding three-sided view.");
                IDSOwner query = ParseIDSOwned(evidenceQueries[i]);
                const auto details = db.MatchDetailed(query.get());
                const auto found = std::find_if(details.begin(), details.end(), [&](const IDSMatchDetail& detail) {
                    return detail.glyph == Ideograph(glyph);
                });
                if(found == details.end() || found->matchPaths.size() < 3 ||
                    std::any_of(found->matchPaths.begin(), found->matchPaths.end(), [](const IDSMatchPath& path) {
                        return path.path == "/" || path.queryPath == "/";
                    })) return Fail("Full-enclosure layout lost original component paths.");
            }
            for(const char* queryText: {u8"⿱⿴⬚丙丨", u8"⿳⬚丙⬚"}) {
                const bool bridge = std::string(queryText) == u8"⿳⬚丙⬚";
                const Ideograph glyph(bridge ? u8"\uE99D" : u8"\uE99C");
                IDSOwner query = ParseIDSOwned(queryText);
                const auto results = db.MatchDetailed(query.get());
                const auto found = std::find_if(results.begin(), results.end(), [&](const IDSMatchDetail& detail) {
                    return detail.glyph == glyph;
                });
                if(found == results.end() || found->matchPaths.size() < (bridge ? 5U : 3U) ||
                    std::any_of(found->matchPaths.begin(), found->matchPaths.end(), [](const IDSMatchPath& path) {
                        const size_t colon = path.path.find(':');
                        return path.path == "/" || path.queryPath == "/" ||
                            (colon != std::string::npos && path.path.find("]/child[", colon) != std::string::npos);
                    })) return Fail("A grouped full-enclosure view lost or invented HV range paths.");
            }
        }
        {
            IDSdatabase reloaded("full-enclosure-layout");
            if(!ExpectMatch(reloaded, u8"⿰⿷庚丙丨", u8"\uE996"))
                return Fail("Full-enclosure instance evidence was not rebuilt on database load.");
        }
        std::remove("db/full-enclosure-layout.dat");
        std::remove("db/full-enclosure-layout.sqlite");
    }

    // 合法的全包围视图还必须能拼入父层 HV；不能只在子树根部生效。
    {
        std::remove("db/enclosure-parent-view.sqlite");
        {
            std::ofstream source("db/enclosure-parent-view.dat");
            source << u8"一\t#(H)\n丨\t#(S)\n艹\t⿻〢一\n龷\t⿱艹一\n";
            source << u8"甚\t⿱⿵艹二匹\n其\t⿱⿴龷二八d\n其n\t⿱⿴龷二八\n";
            source << u8"基\t⿱其n土\n惎\t⿱其n心\n朞\t⿱其n⺝\n";
            source << u8"\uEB00\t⿴龷二\n\uEB01\t⿱⿱⿵艹二一八\n";
            source << u8"\uEB02\t⿱⿴[1]龷二八\n\uEB03\t▤[甲=0:1](⿴龷二八)\n";
            source << u8"\uEB04\t⿱⿴龷二⿴龷二\n\uEB05\t⿱⿴龷二⿴龷三\n";
            source << u8"\uEB06\t⿱⿴⿱一⿱丨乙丙丁\n";
            source << u8"\uEB07\t⿱⿴⿱甲乙丙丁\n\uEB08\t⿱⿴⿱一一丙丁\n";
            source << u8"\uEB09\t⿱⿴⿱辛丨丙丁\n\uEB0A\t⿵辛t乙\n";
            source << u8"\uEB0B\t▤[甲=1:2](⿴龷二八)\n";
            source << u8"\uEB10\t⿱⿴⿱一乙丙丁\n\uEB11\t⿱⿴⿱甲丨丙丁\n";
            source << u8"\uEB12\t⿰⿴⿰一乙丙丁\n\uEB13\t⿰⿴⿰甲丨丙丁\n";
            source << u8"\uEB14\t⿰⿴⿰甲甲丙丁\n";
        }
        {
            IDSdatabase db("enclosure-parent-view");
            if(db.ImportDB("db/enclosure-parent-view.dat") != 0)
                return Fail("Could not import parent HV enclosure-view cases.");
            const char* queryText = u8"⿱⿵艹⬚⬚";
            IDSOwner query = ParseIDSOwned(queryText);
            IDSqueryOptions strict;
            strict.strictEnclosureMatch = true;
            for(const char* glyph: {u8"其", u8"基", u8"惎", u8"朞", u8"\uEB00"}) {
                if(!ExpectMatch(db, queryText, glyph) || !ExpectMatch(db, u8"<search=⿱⿵艹⬚⬚>", glyph) ||
                    ExpectMatchWithOptions(db, queryText, strict, glyph))
                    return Fail("A valid full-enclosure view did not join its parent HV sequence.");
            }
            if(!ExpectMatchWithOptions(db, queryText, strict, u8"\uEB01") ||
                !ExpectMatch(db, queryText, u8"\uEB0B") ||
                ExpectMatch(db, queryText, u8"\uEB02") || ExpectMatch(db, queryText, u8"\uEB03") ||
                ExpectMatch(db, u8"⿱⿱⿵艹⬚⬚⬚", u8"\uEB02") ||
                ExpectMatch(db, u8"⿱一丨⿱⿴乙丙丁", u8"\uEB06") ||
                ExpectMatch(db, u8"⿱甲⿱⿴乙丙丁", u8"\uEB07") ||
                ExpectMatch(db, u8"⿱一⿱⿴一丙丁", u8"\uEB08") ||
                ExpectMatch(db, u8"⿱⿱⿵辛丙丨丁", u8"\uEB09"))
                return Fail("Parent HV views ignored strict mode, origins, priority, suffixes or bounded expansion.");
            struct ViewCase { const char* query; const char* glyph; };
            const ViewCase views[] = {
                {u8"⿱一⿱⿴乙丙丁", u8"\uEB10"}, {u8"⿱⿱⿴甲丙丨丁", u8"\uEB11"},
                {u8"⿰一⿰⿴乙丙丁", u8"\uEB12"}, {u8"⿰⿰⿴甲丙丨丁", u8"\uEB13"},
                {u8"⿲甲丙⿰甲丁", u8"\uEB14"},
                {u8"⿱⿱⿵艹<var=x>一⿱⿵艹<var=x>一", u8"\uEB04"}};
            for(const auto& item: views)
                if(!ExpectMatch(db, item.query, item.glyph) ||
                    ExpectMatchWithOptions(db, item.query, strict, item.glyph))
                    return Fail("Parent HV composition lost a direction, repeated unit or variable binding.");
            if(ExpectMatch(db, views[5].query, u8"\uEB05"))
                return Fail("Two enclosure subtrees lost shared-variable constraints.");
            const auto details = db.MatchDetailed(query.get());
            for(const char* glyph: {u8"其", u8"基", u8"惎", u8"朞"}) {
                const auto found = std::find_if(details.begin(), details.end(), [&](const IDSMatchDetail& detail) {
                    return detail.glyph == Ideograph(glyph);
                });
                if(found == details.end() || found->matchPaths.size() < 4 ||
                    std::any_of(found->matchPaths.begin(), found->matchPaths.end(), [](const IDSMatchPath& path) {
                        return path.path == "/" || path.queryPath == "/";
                    }) || std::none_of(found->matchPaths.begin(), found->matchPaths.end(), [](const IDSMatchPath& path) {
                        return path.path.find(".ids[") != std::string::npos;
                    })) return Fail("A parent HV view did not map its paths back to the original definition.");
            }
            IDSqueryOptions untracked;
            untracked.trackMatchPaths = false;
            const auto withoutPaths = db.MatchDetailed(query.get(), untracked);
            if(withoutPaths.size() != details.size() ||
                std::any_of(withoutPaths.begin(), withoutPaths.end(), [](const IDSMatchDetail& detail) {
                    return !detail.matchPaths.empty();
                })) return Fail("Parent HV views changed results when path tracing was disabled.");
        }
        {
            sqlite3* legacyCache = nullptr;
            if(sqlite3_open("db/enclosure-parent-view.sqlite", &legacyCache) != SQLITE_OK)
                return Fail("Could not open the stale-boundary cache fixture.");
            const int result = sqlite3_exec(legacyCache,
                u8"UPDATE query_ids_entries SET ids_text='▤[艹=0:1](艹一|)' "
                u8"WHERE glyph_id IN (SELECT id FROM glyphs WHERE glyph_key='龷')", nullptr, nullptr, nullptr);
            sqlite3_close(legacyCache);
            if(result != SQLITE_OK) return Fail("Could not simulate an existing binary cache boundary.");
            IDSdatabase reloaded("enclosure-parent-view");
            if(!ExpectMatch(reloaded, u8"⿱⿵艹⬚⬚", u8"其"))
                return Fail("Parent enclosure views required a database reimport.");
        }
        std::remove("db/enclosure-parent-view.dat");
        std::remove("db/enclosure-parent-view.sqlite");
    }

    IDSOwner basicStroke = ParseIDSOwned("#(S)");
    if(basicStroke == nullptr || basicStroke->GetType() != IDS_STROKE)
        return Fail("A standalone abstract stroke did not parse.");
    std::vector<std::string> localeOrder;
    if(!ParseLocaleSuffixFallbackOrder("C>G>.>H>T", localeOrder) ||
        localeOrder != std::vector<std::string>({"C", "G", "", "H", "T"}) ||
        ParseLocaleSuffixFallbackOrder("C>>G", localeOrder) ||
        !ParseLocaleSuffixFallbackOrder("C=G>.=H", localeOrder) ||
        localeOrder != std::vector<std::string>({"C=G", ".=H"}) ||
        ParseLocaleSuffixFallbackOrder("C==G", localeOrder) ||
        ParseLocaleSuffixFallbackOrder("C>G=C", localeOrder))
        return Fail("Locale suffix fallback order parsing did not validate or normalize correctly.");

    {
        std::ofstream source("db/parse-diagnostics.dat");
        source << u8"\u574F\t\u2FF1\u4E00\u4E00\t\u2FF0\u4E00\u4E8C)\n";
    }
    std::remove("db/parse-diagnostics.sqlite");
    {
        IDSdatabase diagnosticDatabase("parse-diagnostics");
        if(diagnosticDatabase.ImportDB("db/parse-diagnostics.dat") != 0)
            return Fail("A partially valid IDS import was unexpectedly rejected.");
        const IDSimportReport& report = diagnosticDatabase.GetLastImportReport();
        if(report.issues.size() != 1 || report.issues.front().line != 1 ||
            report.issues.front().idsIndex != 2 || report.issues.front().characterIndex != 4 ||
            report.issues.front().unexpectedCharacter != ")" ||
            report.issues.front().message != "unexpected ')'") {
            return Fail("IDS import diagnostics did not preserve line, expression, and character positions.");
        }
    }
    std::remove("db/parse-diagnostics.dat");
    std::remove("db/parse-diagnostics.sqlite");

    std::remove("db/custom-reader.sqlite");
    {
        IDSdatabase customReaderDatabase("custom-reader");
        IDSImportReader reader = [](const IDSImportRecordCallback& emit, std::string&) {
            IDSImportRecord record;
            record.line       = 12;
            record.idsIndex   = 1;
            record.glyphs     = {u8"\uE100", u8"\uE101"};
            record.expression = u8"\u2FF1\u4E00\u4E00";
            record.ids        = record.expression;
            return emit(record);
        };
        if(customReaderDatabase.ImportDB(reader) != 0 ||
            customReaderDatabase.GetRawIDSOwned(Ideograph(u8"\uE100")).empty() ||
            customReaderDatabase.GetRawIDSOwned(Ideograph(u8"\uE101")).empty())
            return Fail("A custom IDS reader did not import its emitted records.");
    }
    std::remove("db/custom-reader.sqlite");

    // 同一个字形的多个 IDS 定义必须各自独立匹配，不能把不同定义的部件拼接起来。
    std::remove("db/cross-ids.sqlite");

    {
        std::ofstream source("db/cross-ids.dat");
        source << u8"𳄼\t⿰𣁎糸\n";
        source << u8"𣁎\t⿰幺言\n";
        source << u8"𣁎\t⿰言幺\n";
    }
    {
        IDSdatabase crossIDSDatabase("cross-ids");
        if(crossIDSDatabase.ImportDB("db/cross-ids.dat") != 0)
            return Fail("The cross-IDS regression fixture could not be imported.");
        if(ExpectMatch(crossIDSDatabase, u8"<search=幺,言,幺>", u8"𳄼"))
            return Fail("Search terms were incorrectly combined across alternative IDS definitions.");
    }
    std::remove("db/cross-ids.dat");
    std::remove("db/cross-ids.sqlite");

    std::remove("db/repeated-strokes.sqlite");
    {
        IDSdatabase strokeSearchDatabase("repeated-strokes", IDSdbOpenMode::StartEmpty);
        IDSImportReader reader = [](const IDSImportRecordCallback& emit, std::string&) {
            const char* glyphs[] = {u8"𠙴", u8"\uE140", u8"\uE141", u8"\uE142"};
            const char* expressions[] = {u8"#(丨-𠃋)", u8"#(-𠃋𠃋𠃋𠃋)", u8"⿰𠃋𠃋", u8"𠃋"};
            for(size_t index = 0; index < 4; index++) {
                IDSImportRecord record;
                record.line = index + 1;
                record.idsIndex = 1;
                record.glyphs = {glyphs[index]};
                record.expression = expressions[index];
                record.ids = record.expression;
                if(!emit(record)) return false;
            }
            return true;
        };
        if(strokeSearchDatabase.ImportDB(reader) != 0)
            return Fail("The repeated-stroke fixture could not be imported.");
        if(!ExpectMatch(strokeSearchDatabase, u8"<search=㇜>", u8"𠙴") ||
            ExpectMatch(strokeSearchDatabase, u8"<search=㇜,㇜>", u8"𠙴") ||
            ExpectMatch(strokeSearchDatabase, u8"<search=㇜,㇜,㇜,㇜>", u8"𠙴"))
            return Fail("Repeated CJK stroke terms reused one negative stroke token.");
        if(!ExpectMatch(strokeSearchDatabase, u8"<search=㇜,㇜,㇜,㇜>", u8"\uE140") ||
            !ExpectMatch(strokeSearchDatabase, u8"<search=㇜,㇜>", u8"\uE141") ||
            ExpectMatch(strokeSearchDatabase, u8"<search=㇜,㇜,㇜>", u8"\uE141"))
            return Fail("Repeated stroke terms did not consume distinct tokens or components.");
        if(!ExpectMatch(strokeSearchDatabase, u8"<search=𠃋>", u8"\uE142") ||
            ExpectMatch(strokeSearchDatabase, u8"<search=𠃋,𠃋>", u8"\uE142"))
            return Fail("One ordinary glyph node satisfied repeated search terms.");
    }
    std::remove("db/repeated-strokes.sqlite");

    // 笔画下界需要覆盖同码位的后缀定义；木d 是较少笔画的可互认字形。
    std::remove("db/same-base-stroke-search.sqlite");
    {
        IDSdatabase database("same-base-stroke-search", IDSdbOpenMode::StartEmpty);
        IDSImportReader reader = [](const IDSImportRecordCallback& emit, std::string&) {
            const char* glyphs[] = {u8"木", u8"木d", u8"一", u8"\uE190"};
            const char* expressions[] = {u8"#(一丨丿丶)", u8"#(一丨)", u8"#(一)", u8"⿰木d一"};
            for(size_t index = 0; index < 4; index++) {
                IDSImportRecord record;
                record.line = index + 1;
                record.idsIndex = 1;
                record.glyphs = {glyphs[index]};
                record.expression = expressions[index];
                record.ids = record.expression;
                if(!emit(record)) return false;
            }
            return true;
        };
        if(database.ImportDB(reader) != 0)
            return Fail("The same-base stroke-search fixture could not be imported.");
        IDSqueryOptions options;
        options.useComponentIndex = false;
        options.useSearchPresencePrefilter = false;
        if(!ExpectMatchWithOptions(database, u8"<search=木,一>", options, u8"\uE190"))
            return Fail("Search stroke pruning rejected a lower-stroke same-base suffix variant.");
    }
    std::remove("db/same-base-stroke-search.sqlite");

    // A repeated variable may bind a contiguous HV expansion and later match
    // an ideograph that expands to the same directional sequence.
    std::remove("db/variable-hv.sqlite");
    {
        std::ofstream source("db/variable-hv.dat");
        source << u8"\uE150\t\u2FF3\U000200D7\u4E3F\u6728d\n";
        source << u8"\uE151\t\u2FF1\uE150\u2FF0\uE150\uE150\n";
    }
    {
        IDSdatabase variableHVDatabase("variable-hv");
        if(variableHVDatabase.ImportDB("db/variable-hv.dat") != 0)
            return Fail("The variable HV fixture could not be imported.");

        IDSOwner variableHVQuery = ParseIDSOwned(u8"\u2FF1<var=1>\u2FF0<var=1><var=1>");
        if(variableHVQuery == nullptr || !HasIdeograph(variableHVDatabase.MatchQuery(variableHVQuery.get()), u8"\uE151"))
            return Fail("A repeated variable did not match its contiguous HV expansion.");

        const std::vector<IDSMatchDetail> variableDetails = variableHVDatabase.MatchDetailed(variableHVQuery.get());
        const auto variableDetail = std::find_if(variableDetails.begin(), variableDetails.end(), [](const IDSMatchDetail& detail) {
            return detail.glyph == Ideograph(u8"\uE151");
        });
        const bool hasBoundRange = variableDetail != variableDetails.end() &&
            std::any_of(variableDetail->matchPaths.begin(), variableDetail->matchPaths.end(), [](const IDSMatchPath& path) {
                return path.queryPath == "/child[0:1]" && path.path == "/child[0:3]";
            });
        const bool hasRepeatedRange = variableDetail != variableDetails.end() &&
            std::any_of(variableDetail->matchPaths.begin(), variableDetail->matchPaths.end(), [](const IDSMatchPath& path) {
                return path.queryPath == "/child[1]/child[0:1]" && path.path == "/child[3]/child[0:1]";
            });
        if(!hasBoundRange || !hasRepeatedRange)
            return Fail("Variable HV matching did not expose the bound and repeated match paths.");
    }
    std::remove("db/variable-hv.dat");

    // A four-variable normalized arrangement must reject short candidates without
    // constructing an out-of-range child interval.
    IDSOwner shortVariableQuery = ParseIDSOwned(u8"\u2FF2\u2FF0<var=1><var=1><var=1><var=1>");
    IDSdatabase shortVariableDatabase("variable-hv");
    if(shortVariableQuery == nullptr || !shortVariableDatabase.MatchQuery(shortVariableQuery.get()).empty())
        return Fail("A short candidate crashed or matched a four-variable arrangement.");
    std::remove("db/variable-hv.sqlite");

    // Stroke-neutral composition cache: build 斤 from a lowercase stroke variant.
    std::remove("db/stroke-neutral.sqlite");
    {
        std::ofstream source("db/stroke-neutral.dat");
        source << u8"斤\t⿸𠂆s丅\n";
        source << u8"丘\t⿱⿸𠂆s丅一\n";
    }
    {
        IDSdatabase compositionDatabase("stroke-neutral");
        if(compositionDatabase.ImportDB("db/stroke-neutral.dat") != 0)
            return Fail("The stroke-neutral composition fixture could not be imported.");

        if(!ExpectMatch(compositionDatabase, u8"⿱斤一", u8"丘") ||
            !ExpectComponentSearch(compositionDatabase, u8"斤", u8"丘"))
            return Fail("The stroke-neutral composition cache did not support matching and search.");

        IDSOwner compositionQuery = ParseIDSOwned(u8"⿱斤一");
        if(compositionQuery == nullptr)
            return Fail("The stroke-neutral composition query did not parse.");
        const std::vector<IDSMatchDetail> details = compositionDatabase.MatchDetailed(compositionQuery.get());
        const auto detail = std::find_if(details.begin(), details.end(),
            [](const IDSMatchDetail& value) { return value.glyph == Ideograph(u8"丘"); });
        if(detail == details.end())
            return Fail("The stroke-neutral composition detail did not identify its cache source.");
    }
    {
        IDSdatabase reloadedCompositionDatabase("stroke-neutral");
        if(!ExpectMatch(reloadedCompositionDatabase, u8"⿱斤一", u8"丘"))
            return Fail("The persisted stroke-neutral composition cache did not reload.");
    }
    std::remove("db/stroke-neutral.dat");
    std::remove("db/stroke-neutral.sqlite");

    {
        std::ofstream source("db/yibai-stroke.dat");
        source << u8"\u4E28\t#(S)\n";
    }
    std::remove("db/yibai-stroke.sqlite");
    IDSdatabase yibaiStrokeDatabase("yibai-stroke");
    const int yibaiStrokeResult = yibaiStrokeDatabase.ImportDB("db/yibai-stroke.dat", IDSDB_YIBAI);
    const bool yibaiStrokeImported = yibaiStrokeResult == 0 && !yibaiStrokeDatabase.isEmpty();
    std::remove("db/yibai-stroke.dat");
    std::remove("db/yibai-stroke.sqlite");
    if(!yibaiStrokeImported)
        return Fail("A YiBai stroke expression did not import.");

    std::remove("db/yibai-variants.sqlite");
    {
        std::ofstream source("db/yibai-variants.dat");
        source << u8"\uE2A0\t⿰一二(.,T)\t⿱一二(J,J);⿱二一(.,T)\n";
    }
    auto checkYiBaiVariants = []() {
        IDSdatabase database("yibai-variants");
        const IDSOwnerList base = database.GetRawIDSOwned(Ideograph(u8"\uE2A0"));
        const IDSOwnerList t = database.GetRawIDSOwned(Ideograph(u8"\uE2A0T"));
        const IDSOwnerList j = database.GetRawIDSOwned(Ideograph(u8"\uE2A0J"));
        return base.size() == 2 && t.size() == 2 && j.size() == 1 &&
            base[0]->toString() == u8"⿰一二" && !base[0]->IsAlternativeDefinition() &&
            base[1]->toString() == u8"⿱二一" && base[1]->IsAlternativeDefinition() &&
            t[0]->toString() == u8"⿰一二" && !t[0]->IsAlternativeDefinition() &&
            t[1]->toString() == u8"⿱二一" && t[1]->IsAlternativeDefinition() &&
            j[0]->toString() == u8"⿱一二" && j[0]->IsAlternativeDefinition();
    };
    {
        IDSdatabase database("yibai-variants");
        if(database.ImportDB("db/yibai-variants.dat", IDSDB_YIBAI) != 0 || !checkYiBaiVariants())
            return Fail("YiBai comma-separated variants or definition-group flags were lost during import.");
    }
    if(!checkYiBaiVariants()) return Fail("YiBai definition-group flags were lost after reopening SQLite.");
    sqlite3* variantsSqlite = nullptr;
    if(sqlite3_open("db/yibai-variants.sqlite", &variantsSqlite) != SQLITE_OK)
        return Fail("Could not open the YiBai variant fixture database.");
    sqlite3_stmt* variantsStatement = nullptr;
    const bool hasThreeAlternativeRows = sqlite3_prepare_v2(variantsSqlite,
        "SELECT COUNT(*) FROM ids_entries WHERE is_alternative = 1", -1, &variantsStatement, nullptr) == SQLITE_OK &&
        sqlite3_step(variantsStatement) == SQLITE_ROW && sqlite3_column_int(variantsStatement, 0) == 3;
    if(variantsStatement != nullptr) sqlite3_finalize(variantsStatement);
    sqlite3_close(variantsSqlite);
    if(!hasThreeAlternativeRows) return Fail("YiBai alternative-definition metadata was not saved in SQLite.");
    std::remove("db/yibai-variants.dat");
    std::remove("db/yibai-variants.sqlite");
    {
        std::ofstream source("db/yibai-empty-variant.dat");
        source << u8"\uE2A1\t⿰一二(.,)\n";
    }
    {
        IDSdatabase database("yibai-empty-variant");
        if(database.ImportDB("db/yibai-empty-variant.dat", IDSDB_YIBAI) == 0 ||
            database.GetLastError().find("line 1, IDS #1") == std::string::npos)
            return Fail("An empty YiBai variant identifier was not reported with its source location.");
    }
    std::remove("db/yibai-empty-variant.dat");

    // YiBai 私有库可能使用单独的 CR 换行；相邻字形不能因此合并。
    std::remove("db/yibai-cr-private.sqlite");
    {
        std::ofstream base("db/yibai-cr-base.dat", std::ios::binary);
        base << u8"基\t⿰一一\n";
        std::ofstream privateSource("db/yibai-cr-private.dat", std::ios::binary);
        privateSource << u8"㩂C\t⿰扌斛.\t⿰捔.斗\r";
        privateSource << u8"㪱C\t⿰文.d奂\r";
        privateSource << u8"㫆C\t⿰方.尒.\t⿸㫃.小.\r";
    }
    {
        IDSdatabase crPrivateDatabase("yibai-cr-private");
        if(crPrivateDatabase.ImportDB("db/yibai-cr-base.dat") != 0 ||
            crPrivateDatabase.ImportPrivateDB("db/yibai-cr-private.dat", IDSDB_YIBAI) != 0)
            return Fail("A CR-separated private YiBai IDS library could not be imported.");
        const IDSOwnerList firstGlyph = crPrivateDatabase.GetRawIDSOwned(Ideograph(u8"㩂C"));
        const IDSOwnerList secondGlyph = crPrivateDatabase.GetRawIDSOwned(Ideograph(u8"㪱C"));
        const IDSOwnerList thirdGlyph = crPrivateDatabase.GetRawIDSOwned(Ideograph(u8"㫆C"));
        if(firstGlyph.size() != 2 || secondGlyph.size() != 1 || thirdGlyph.size() != 2 ||
            !ExpectMatch(crPrivateDatabase, u8"⿰文奂", u8"㪱C"))
            return Fail("CR-separated YiBai records were merged into the wrong C-suffixed glyph.");
    }
    std::remove("db/yibai-cr-base.dat");
    std::remove("db/yibai-cr-private.dat");
    std::remove("db/yibai-cr-private.sqlite");

    std::remove("db/locale-order.sqlite");
    {
        std::ofstream source("db/locale-order.dat");
        source << u8"甲C\t⿰一一\n";
        source << u8"甲G\t⿰一一\n";
        source << u8"甲\t⿰一一\n";
        source << u8"甲H\t⿰一一\n";
        source << u8"甲T\t⿰一一\n";
        source << u8"乙X\t⿰二二\n";
        source << u8"丁C\t⿰三三\n";
        source << u8"丁G\t⿰四四\n";
        source << u8"丙\t⿰四四\n";
        source << u8"丙J\t⿰一一\n";
        source << u8"乙T\t⿰二二\n";
    }
    {
        IDSdatabase localeDatabase("locale-order");
        if(localeDatabase.ImportDB("db/locale-order.dat", IDSDB_YIBAI) != 0)
            return Fail("The locale suffix fallback fixture could not be imported.");
        IDSOwner firstLocaleQuery = ParseIDSOwned(u8"⿰一一");
        IDSOwner secondLocaleQuery = ParseIDSOwned(u8"⿰二二");
        if(firstLocaleQuery == nullptr || secondLocaleQuery == nullptr)
            return Fail("The locale suffix fallback queries did not parse.");
        IDSqueryOptions localeOptions;
        localeOptions.filter.resultFilter = IDS_RESULT_IGNORE_OTHER_LOCALES_BASE_ONLY;
        if(!ParseLocaleSuffixFallbackOrder("C>G>.>H>T", localeOptions.filter.localeSuffixFallbackOrder))
            return Fail("The locale suffix fallback test order did not parse.");
        const IDSOwnerList defaultIDS = localeDatabase.GetIDSOwned(Ideograph(u8"丁"));
        if(defaultIDS.size() != 2)
            return Fail("FindIDS changed its default suffix fallback behavior.");
        localeDatabase.config.fuzzyMatch.localeSuffixFallbackOrder = {"G", "C"};
        const IDSOwnerList preferredIDS = localeDatabase.GetIDSOwned(Ideograph(u8"丁"));
        if(preferredIDS.size() != 1 || preferredIDS.front()->toString() != u8"▥(四|四)")
            return Fail("FindIDS did not apply the configured suffix fallback order.");
        localeDatabase.config.fuzzyMatch.localeSuffixFallbackOrder = {"C=G"};
        const IDSOwnerList sameLevelIDS = localeDatabase.GetIDSOwned(Ideograph(u8"丁"));
        if(sameLevelIDS.size() != 2)
            return Fail("FindIDS did not try same-level suffixes together.");
        localeDatabase.config.fuzzyMatch.localeSuffixFallbackOrder = {"G", "C"};
        const std::vector<Ideograph> firstLocaleMatches =
            localeDatabase.MatchQuery(firstLocaleQuery.get(), localeOptions);
        const std::vector<Ideograph> secondLocaleMatches =
            localeDatabase.MatchQuery(secondLocaleQuery.get(), localeOptions);
        if(firstLocaleMatches.size() != 1 || !HasIdeograph(firstLocaleMatches, u8"甲C") ||
            HasIdeograph(firstLocaleMatches, u8"丙J") || secondLocaleMatches.size() != 1 ||
            !HasIdeograph(secondLocaleMatches, u8"乙T"))
            return Fail(
                "Locale filtering did not preserve a matched base, reject a nonmatching base variant, and fall back to 乙T when the base is absent.");
        IDSqueryOptions noLocaleFallbackOptions = localeOptions;
        noLocaleFallbackOptions.filter.localeSuffixFallbackOrder.clear();
        if(!localeDatabase.MatchQuery(secondLocaleQuery.get(), noLocaleFallbackOptions).empty())
            return Fail("Strict locale filtering used a locale variant without an explicit fallback order.");
        std::remove("db/locale-order.dat");
        std::remove("db/locale-order.sqlite");
    }
    std::remove("db/locale-ivs.sqlite");
    {
        IDSdatabase localeIVSDatabase("locale-ivs");
        IDSImportReader reader = [](const IDSImportRecordCallback& emit, std::string&) {
            auto add = [&emit](const char* glyph) {
                IDSImportRecord record;
                record.line       = 1;
                record.idsIndex   = 1;
                record.glyphs     = {glyph};
                record.expression = "#(H)";
                record.ids        = record.expression;
                return emit(record);
            };
            return add(u8"一") && add(u8"一B") &&
                add(u8"一︀") && add(u8"一︀B") && add(u8"二︀C");
        };

        if(localeIVSDatabase.ImportDB(reader) != 0)
            return Fail("The locale IVS fixture could not be imported.");

        IDSOwner query = ParseIDSOwned("#(H)");
        if(query == nullptr) return Fail("The locale IVS query did not parse.");

        IDSqueryOptions baseOnlyOptions;
        baseOnlyOptions.filter.resultFilter = IDS_RESULT_IGNORE_OTHER_LOCALES_BASE_ONLY;
        const std::vector<Ideograph> baseOnlyMatches = localeIVSDatabase.MatchQuery(query.get(), baseOnlyOptions);
        if(baseOnlyMatches.size() != 1 || !HasIdeograph(baseOnlyMatches, u8"一") ||
            HasIdeograph(baseOnlyMatches, u8"一︀"))
            return Fail("The base-only locale filter did not collapse IVS variants.");

        IDSqueryOptions keepIVSOptions;
        keepIVSOptions.filter.resultFilter = IDS_RESULT_IGNORE_OTHER_LOCALES_KEEP_IVS;
        const std::vector<Ideograph> keepIVSMatches =
            localeIVSDatabase.MatchQuery(query.get(), keepIVSOptions);
        if(keepIVSMatches.size() != 3 || !HasIdeograph(keepIVSMatches, u8"一") ||
            !HasIdeograph(keepIVSMatches, u8"一︀") || !HasIdeograph(keepIVSMatches, u8"二︀C") ||
            HasIdeograph(keepIVSMatches, u8"一B") ||
            HasIdeograph(keepIVSMatches, u8"一︀B"))
            return Fail("The IVS-preserving locale filter did not keep independent base+IVS results.");
    }
    std::remove("db/locale-ivs.sqlite");
    std::remove("db/yibai-compat.sqlite");
    {
        std::ofstream source("db/yibai-compat.dat");
        source << u8"\u8863\t\u2FF1\u4EA0.\U00027607.(.)\n";
        source << u8"\u54C0\t\u2FF4\u8863.\u53E3.(.)\n";
        source << u8"\u887E\t\u2FF4\u8863.\u516C.(.)\n";
    }
    {
        IDSdatabase yibaiCompatibilityDatabase("yibai-compat");
        if(yibaiCompatibilityDatabase.ImportDB("db/yibai-compat.dat", IDSDB_YIBAI) != 0)
            return Fail("The YiBai yibai-compatibility fixture could not be imported.");
        std::remove("db/yibai-compat.dat");

        IDSOwner yibaiQuery = ParseIDSOwned(u8"\u2FF3\u4EA0\u2B1A\U00027607");
        if(yibaiQuery == nullptr)
            return Fail("The YiBai yibai-compatibility query did not parse.");
        const std::vector<Ideograph> yibaiMatches = yibaiCompatibilityDatabase.MatchQuery(yibaiQuery.get());
        if(!HasIdeograph(yibaiMatches, u8"\u54C0") || !HasIdeograph(yibaiMatches, u8"\u887E"))
            return Fail("The YiBai ⿳ABC compatibility query did not match ⿴衣B entries.");

        const std::vector<std::string> equivalentQueries =
            yibaiCompatibilityDatabase.GetEquivalentQueries(yibaiQuery.get());
        if(std::find(equivalentQueries.begin(), equivalentQueries.end(), u8"\u2FF4\u8863\u2B1A") ==
            equivalentQueries.end())
            return Fail("The YiBai compatibility query did not expose ⿴衣⬚ as an equivalent query.");
    }
    std::remove("db/yibai-compat.sqlite");
    std::remove("db/hv-origin.sqlite");
    {
        std::ofstream source("db/hv-origin.dat");
        source << u8"土\t⿱十一\n";
        source << u8"士\t{士}⿱十一\n";
        source << u8"吉\t⿱士口\n";
        source << u8"干\t⿱一十\n";
        source << u8"王\t⿱一土\t⿱干一\n";
        source << u8"日\t⿴囗一\n";
        source << u8"曰\t{曰}⿴囗一\n";
        source << u8"欥\t⿰曰欠\n";
        source << u8"丙\t{?0}⿱一二\n";
        source << u8"丁\t⿱一二\n";
        source << u8"㞷\t⿱屮王\n";
        source << u8"折\t⿰扌斤\n";
        source << u8"二\t{二}⿱一一\n";
        source << u8"亍\t⿱一一\n";
        source << u8"三\t⿱二一\n";
        source << u8"亠\t⿱丶一\n";
        source << u8"言\t⿳亠二口\t⿳丶三口\n";
        source << u8"誓\t⿱折言\n";
        source << u8"丆\t⿱一丿\n";
        source << u8"爿\t⿰⿱𠃊丆丨\n";
        source << u8"壯\t⿰爿士\n";
        source << u8"奘\t⿱壯大\n";
        source << u8"壬H\t⿱一士\n";
        source << u8"任H\t⿰亻壬H\n";
        source << u8"火\t⿻人丷\n";
        source << u8"𤇲T\t⿱任H火\n";
    }
    {
        IDSdatabase hvOriginDatabase("hv-origin");
        if(hvOriginDatabase.ImportDB("db/hv-origin.dat") != 0)
            return Fail("The HV origin-range fixture could not be imported.");
        for(const char* text: {u8"<search=王>", u8"<search=王,丷>", u8"<search=丷,王>"}) {
            IDSOwner query = ParseIDSOwned(text);
            IDSqueryOptions fullScan;
            fullScan.useComponentIndex = false;
            if(HasIdeograph(hvOriginDatabase.MatchQuery(query.get(), fullScan), u8"𤇲T"))
                return Fail("Multi-term search confused the 士 source in 壬H with 土 in 王.");
        }
        if(!ExpectMatch(hvOriginDatabase, u8"<search=士,丷>", u8"𤇲T"))
            return Fail("HV source protection lost the real 士 component.");
        IDSOwner sameIDSQuery = ParseIDSOwned(u8"⿱一二");
        if(sameIDSQuery == nullptr)
            return Fail("The same-IDS prefix fixture query did not parse.");
        const std::vector<Ideograph> sameIDSMatches = hvOriginDatabase.MatchQuery(sameIDSQuery.get());
        if(!HasIdeograph(sameIDSMatches, u8"丙") || !HasIdeograph(sameIDSMatches, u8"丁"))
            return Fail("{?0} incorrectly disabled same-IDS preprocessing.");

        const IDSOwnerList cachedJi = hvOriginDatabase.GetIDSOwned(Ideograph(u8"吉"));
        if(cachedJi.size() != 1 || cachedJi.front()->toString().find(u8"[士=0:2]") == std::string::npos)
            return Fail("HVExtract did not preserve the ambiguous source glyph range.");
        if(!ExpectMatch(hvOriginDatabase, u8"<search=士>", u8"吉"))
            return Fail("An HV origin range did not preserve matching of the original ambiguous glyph.");
        if(ExpectMatch(hvOriginDatabase, u8"<search=土>", u8"吉"))
            return Fail("An HV origin range still confused 士 with 土 after expansion.");
        if(!ExpectMatch(hvOriginDatabase, u8"<search=爿>", u8"奘") ||
            !ExpectMatch(hvOriginDatabase, u8"<search=<any=爿,欠>>", u8"奘"))
            return Fail("Single-term search lost a nested raw component behind HV origin ranges.");
        if(ExpectMatch(hvOriginDatabase, u8"<search=土>", u8"奘"))
            return Fail("Nested raw fallback confused the explicit 士 source with 土.");
        IDSOwner nestedWallQuery = ParseIDSOwned(u8"<search=爿>");
        const auto nestedWallDetails = hvOriginDatabase.MatchDetailed(nestedWallQuery.get());
        const auto nestedWall = std::find_if(nestedWallDetails.begin(), nestedWallDetails.end(),
            [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"奘"); });
        if(nestedWall == nestedWallDetails.end() || nestedWall->matchPaths.empty() ||
            std::all_of(nestedWall->matchPaths.begin(), nestedWall->matchPaths.end(),
                [](const IDSMatchPath& path) { return path.path.empty() || path.path == "/"; }))
            return Fail("Nested raw component search did not report its matching path.");
        const IDSOwnerList cachedHu = hvOriginDatabase.GetIDSOwned(Ideograph(u8"㞷"));
        if(cachedHu.empty()) return Fail("HVExtract did not produce any cached expansion for the ambiguous glyph.");
        if(ExpectMatch(hvOriginDatabase, u8"<search=士>", u8"㞷"))
            return Fail("A not-equivalent same-IDS source still matched its unique counterpart.");
        bool foundFlattenedHu = false;
        for(const IDSOwner& cached: cachedHu) {
            if(cached->toString().find(u8"十一") == std::string::npos) continue;
            foundFlattenedHu = true;
            if(cached->toString().find(u8"[土=2:4]") == std::string::npos)
                return Fail("An alternate HV path lost the ambiguous same-IDS source range.");
        }
        if(!foundFlattenedHu)
            return Fail("The HV origin fixture did not produce the alternate flattened path.");
        if(!ExpectMatch(hvOriginDatabase, u8"<search=土>", u8"㞷"))
            return Fail("The original ambiguous same-IDS source no longer matched its HV expansion.");
        if(ExpectMatch(hvOriginDatabase, u8"<search=日,欠>", u8"欥"))
            return Fail("HV recursion ignored the unique source of 曰.");
        if(!ExpectMatch(hvOriginDatabase, u8"<search=曰,欠>", u8"欥"))
            return Fail("HV recursion rejected the actual unique source 曰.");
        if(!ExpectMatch(hvOriginDatabase, u8"<search=言,斤>", u8"誓") ||
            !ExpectMatch(hvOriginDatabase, u8"<search=斤,言>", u8"誓"))
            return Fail("Search lost a raw IDS component after HV expansion.");
        if(!ExpectMatch(hvOriginDatabase, u8"<search=口,亠>", u8"言") ||
            !ExpectMatch(hvOriginDatabase, u8"<search=口,二,亠>", u8"言"))
            return Fail("Search did not consume distinct components in one raw 言 definition.");
        if(!ExpectMatch(hvOriginDatabase, u8"<search=口,亠,斤>", u8"誓") ||
            !ExpectMatch(hvOriginDatabase, u8"<search=口,二,亠,斤>", u8"誓"))
            return Fail("Search lost nested raw IDS components across 誓 and 言.");
        IDSOwner nestedOathQuery = ParseIDSOwned(u8"<search=口,亠,斤>");
        const std::vector<IDSMatchDetail> nestedOathDetails = hvOriginDatabase.MatchDetailed(nestedOathQuery.get());
        const auto nestedOath =
            std::find_if(nestedOathDetails.begin(), nestedOathDetails.end(), [](const IDSMatchDetail& detail) {
                return detail.glyph == Ideograph(u8"誓");
            });
        if(nestedOath == nestedOathDetails.end() || nestedOath->matchSource != IDS_MATCH_SOURCE_RAW_IDS)
            return Fail("Nested raw IDS search did not preserve its match detail source.");
        IDSOwner oathQuery = ParseIDSOwned(u8"<search=言,斤>");
        const std::vector<IDSMatchDetail> oathDetails = hvOriginDatabase.MatchDetailed(oathQuery.get());
        const auto oath = std::find_if(oathDetails.begin(), oathDetails.end(), [](const IDSMatchDetail& detail) {
            return detail.glyph == Ideograph(u8"誓");
        });
        if(oath == oathDetails.end() || oath->matchSource != IDS_MATCH_SOURCE_RAW_IDS)
            return Fail("The restored raw IDS match did not report its actual source.");
        hvOriginDatabase.config.fuzzyMatch.excludeNonEquivalentSameIDS = false;
        if(!ExpectMatch(hvOriginDatabase, u8"<search=日,欠>", u8"欥"))
            return Fail("Disabling same-IDS exclusion did not restore the variant match.");
        hvOriginDatabase.config.fuzzyMatch.excludeNonEquivalentSameIDS = true;
    }
    std::remove("db/hv-origin.dat");
    {
        std::ofstream source("db/hv-origin-overlap.dat");
        source << u8"一\t#(H)\n十\t⿻丨一\n𬂛\t{𬂛}⿻丨一\n"
            u8"土\t⿱十一\t⿻丄一\n士\t{士}⿱十一\t{士}⿻丄一\n"
            u8"干\t⿱一十\t⿻丅一\n王\t⿱一土\t⿱干一;⿻工一\n"
            u8"壬H\t⿱一士\n任H\t⿰亻壬H\n火\t⿻人丷\n𤇲T\t⿱任H火\n";
        source.close();
        IDSdatabase fixture("hv-origin-overlap",IDSdbOpenMode::StartEmpty);
        if(fixture.ImportDB("db/hv-origin-overlap.dat") != 0) return Fail("Could not import HV overlap fixture.");
        for(const char* q: {u8"<search=王,丷>",u8"<search=丷,王>"}) {
            IDSqueryOptions options; options.useComponentIndex=false;
            if(HasIdeograph(fixture.MatchQuery(ParseIDSOwned(q).get(),options),u8"𤇲T"))
                return Fail("An alternate overlay bypassed a conflicting HV origin.");
        }
        if(!ExpectMatch(fixture,u8"<search=士,丷>",u8"𤇲T"))
            return Fail("HV conflict protection rejected the original 士 component.");
        std::remove("db/hv-origin-overlap.dat");
        std::remove("db/hv-origin-overlap.sqlite");
    }
    {
        IDSdatabase reloadedHVOriginDatabase("hv-origin");
        if(!ExpectMatch(reloadedHVOriginDatabase, u8"<search=爿>", u8"奘"))
            return Fail("Nested raw component search changed after SQLite reload.");
        const IDSOwnerList cachedJi = reloadedHVOriginDatabase.GetIDSOwned(Ideograph(u8"吉"));
        if(cachedJi.size() != 1 || cachedJi.front()->toString().find(u8"[士=0:2]") == std::string::npos)
            return Fail("HV origin-range metadata did not survive SQLite reload.");
        if(ExpectMatch(reloadedHVOriginDatabase, u8"<search=土>", u8"吉"))
            return Fail("HV origin-range matching changed after SQLite reload.");
        const IDSOwnerList cachedHu = reloadedHVOriginDatabase.GetIDSOwned(Ideograph(u8"㞷"));
        bool foundReloadedFlattenedHu = false;
        for(const IDSOwner& cached: cachedHu) {
            if(cached->toString().find(u8"十一") == std::string::npos) continue;
            foundReloadedFlattenedHu = true;
            if(cached->toString().find(u8"[土=2:4]") == std::string::npos)
                return Fail("An alternate HV path lost its range after SQLite reload.");
        }
        if(!foundReloadedFlattenedHu)
            return Fail("The alternate flattened HV path did not survive SQLite reload.");
        for(const char* text: {u8"<search=士>", u8"<search=土>", u8"<search=言,斤>"}) {
            IDSOwner query = ParseIDSOwned(text);
            IDSqueryOptions indexed, fullScan;
            fullScan.useComponentIndex = false;
            const auto actual = reloadedHVOriginDatabase.MatchDetailed(query.get(), indexed);
            const auto expected = reloadedHVOriginDatabase.MatchDetailed(query.get(), fullScan);
            if(actual.size() != expected.size()) return Fail("Original-glyph candidates changed HV results.");
            for(size_t i = 0; i < actual.size(); ++i) {
                if(!(actual[i].glyph == expected[i].glyph) || actual[i].matchedIDS != expected[i].matchedIDS ||
                    actual[i].matchPaths.size() != expected[i].matchPaths.size())
                    return Fail("Original-glyph candidates changed HV result details.");
                for(size_t j = 0; j < actual[i].matchPaths.size(); ++j) {
                    const auto& a = actual[i].matchPaths[j];
                    const auto& b = expected[i].matchPaths[j];
                    if(a.kind != b.kind || a.index != b.index || a.queryExpressionIndex != b.queryExpressionIndex ||
                        a.queryPath != b.queryPath || a.path != b.path)
                        return Fail("Original-glyph candidates changed an HV match path.");
                }
            }
        }
    }
    std::remove("db/hv-origin.sqlite");

    std::remove("db/replace-query.sqlite");
    {
        IDSdatabase importedDatabase("replace-query");
        std::vector<IDSimportStage> stages;
        if(importedDatabase.ImportDB("db/replace-query.dat", IDSDB_DEFAULT,
                [&](IDSimportStage stage) { stages.push_back(stage); }) != 0)
            return Fail("The SQLite test database could not be imported.");
        if(stages != std::vector<IDSimportStage>({IDSimportStage::Reading, IDSimportStage::HVCache,
                IDSimportStage::StrokeNeutralCache, IDSimportStage::ComponentIndex,
                IDSimportStage::StrokeCache, IDSimportStage::Saving, IDSimportStage::StructureViews, IDSimportStage::Complete}))
            return Fail("The database import did not report its stages in order.");
    }
    IDSdatabase emptyImportTarget("replace-query", IDSdbOpenMode::StartEmpty);
    if(!emptyImportTarget.isEmpty())
        return Fail("A full-import target unexpectedly loaded the database it will replace.");
    IDSdatabase database("replace-query");
    if(database.isEmpty()) return Fail("The SQLite test database did not reload.");

    IDSOwner profileQuery = ParseIDSOwned(u8"<search=木>");
    if(profileQuery == nullptr) return Fail("The query profiling fixture did not parse.");
    const std::vector<Ideograph> unprofiledMatches = database.MatchQuery(profileQuery.get());
    IDSQueryProfile profile;
    IDSqueryOptions profileOptions;
    std::vector<std::string> queryStages;
    profileOptions.progress = [&](const std::string& stage,size_t done,size_t total) {
        if(total && done>total) throw std::runtime_error("Query progress exceeds its stage total.");
        queryStages.push_back(stage);
    };
    profileOptions.profile = &profile;
    const std::vector<Ideograph> profiledMatches = database.MatchQuery(profileQuery.get(), profileOptions);
    if(profiledMatches != unprofiledMatches || profile.equivalentQueries == 0 || profile.indexAttempts == 0 ||
        profile.visitedGlyphs == 0 || profile.evaluatedGlyphs == 0 || profile.entryMatchAttempts == 0)
        return Fail("Query profiling changed matches or omitted scan counters.");
    profile = IDSQueryProfile();
    const std::vector<IDSMatchDetail> profiledDetails = database.MatchDetailed(profileQuery.get(), profileOptions);
    if(queryStages.empty() || queryStages.back()!="Complete" ||
        std::find(queryStages.begin(),queryStages.end(),"Scanning")==queryStages.end() ||
        std::find(queryStages.begin(),queryStages.end(),"Building details")==queryStages.end())
        return Fail("Detailed query progress did not report scan, detail and completion stages.");
    if(profile.detailedGlyphs != unprofiledMatches.size() || profiledDetails.size() != unprofiledMatches.size())
        return Fail("Detailed query profiling did not account for every matched glyph.");

    IDSOwner presenceProfileQuery = ParseIDSOwned(u8"<search=木,目>");
    if(presenceProfileQuery == nullptr) return Fail("The search-presence profile query did not parse.");
    IDSQueryProfile presenceProfile;
    IDSqueryOptions presenceOptions;
    presenceOptions.profile = &presenceProfile;
    database.MatchQuery(presenceProfileQuery.get(), presenceOptions);
    if(presenceProfile.searchTermPrefilterAttempts == 0 ||
        presenceProfile.searchTermPresenceChecks == 0 || presenceProfile.recursiveSearchCalls == 0 ||
        presenceProfile.recursiveMatchCalls == 0)
        return Fail("Search profiling did not count the presence prefilter and exact recursive matcher.");

    IDSOwner structuredComponentQuery = ParseIDSOwned(u8"<search=合>");
    if(structuredComponentQuery == nullptr) return Fail("The structured-component index fixture did not parse.");
    IDSQueryProfile structuredProfile;
    IDSqueryOptions structuredOptions;
    structuredOptions.profile = &structuredProfile;
    structuredOptions.useSearchViewIndex = true;
    const std::vector<IDSMatchDetail> structuredDetails =
        database.MatchDetailed(structuredComponentQuery.get(), structuredOptions);
    const auto hvMatch = std::find_if(structuredDetails.begin(), structuredDetails.end(), [](const IDSMatchDetail& detail) {
        return detail.glyph == Ideograph(u8"㐑") && detail.matchSource == IDS_MATCH_SOURCE_HV_CACHE;
    });
    if(structuredProfile.indexedPasses == 0 || hvMatch == structuredDetails.end())
        return Fail("A structured search component was not indexed without losing its HV match.");
    if(std::none_of(structuredProfile.indexDiagnostics.begin(), structuredProfile.indexDiagnostics.end(),
            [](const std::string& item) { return item.find("view-index sources=") == 0; }))
        return Fail("The experimental view ownership and fallback ledger was not built.");
    if(std::none_of(structuredProfile.indexDiagnostics.begin(), structuredProfile.indexDiagnostics.end(),
            [](const std::string& item) { return item.find("interval-index keys=") == 0; }) ||
       std::none_of(structuredProfile.indexDiagnostics.begin(), structuredProfile.indexDiagnostics.end(),
            [](const std::string& item) { return item.find(u8"合: interval-index direct_hits=") == 0; }))
        return Fail("The experimental contiguous HV interval index was not built or queried.");
    if(std::none_of(structuredProfile.indexDiagnostics.begin(), structuredProfile.indexDiagnostics.end(),
            [](const std::string& item) { return item.find("recursive component candidates=") == 0; }))
        return Fail("The recursive component candidate stage did not report its candidate count.");

    // 多条件取交集时，无法索引的条件必须保守跳过，路径也必须与全扫描一致。
    for(const char* text: {u8"<search=木,目>", u8"<search=木,木>", u8"<search=<any=木,目>,口>",
            u8"<search=合,木>", u8"<search=㇄,㇄>", u8"<search=木,<residue=0>>",
            u8"<search=<var=a>,<var=a>>"}) {
        IDSOwner query = ParseIDSOwned(text);
        if(query == nullptr) return Fail("An index comparison query did not parse.");
        IDSqueryOptions indexed, fullScan;
        indexed.cacheSearchStates = true;
        indexed.useSearchViewIndex = true;
        indexed.earlySearchStrokePrune = true;
        fullScan.useComponentIndex = false;
        fullScan.cacheSearchStates = false;
        fullScan.useSearchPresencePrefilter = false;
        const auto actual = database.MatchDetailed(query.get(), indexed);
        const auto expected = database.MatchDetailed(query.get(), fullScan);
        if(actual.size() != expected.size()) return Fail("Index filtering changed the number of detailed results.");
        for(size_t i = 0; i < actual.size(); ++i) {
            if(!(actual[i].glyph == expected[i].glyph) || actual[i].matchedIDS != expected[i].matchedIDS ||
                actual[i].rawIDS != expected[i].rawIDS || actual[i].matchPaths.size() != expected[i].matchPaths.size())
                return Fail("Index filtering changed detailed search results.");
            for(size_t j = 0; j < actual[i].matchPaths.size(); ++j) {
                const auto& a = actual[i].matchPaths[j];
                const auto& b = expected[i].matchPaths[j];
                if(a.kind != b.kind || a.index != b.index || a.queryExpressionIndex != b.queryExpressionIndex ||
                    a.queryPath != b.queryPath || a.path != b.path)
                    return Fail("Index filtering changed a match path.");
            }
        }
    }

    sqlite3* sameExpressionDatabase = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &sameExpressionDatabase, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        return Fail("The SQLite database containing the strict IDS index could not be opened.");
    auto QueryParameterizedCount = [](sqlite3* databaseHandle, const char* sql, const char* parameter) {
        sqlite3_stmt* statement = nullptr;
        if(sqlite3_prepare_v2(databaseHandle, sql, -1, &statement, nullptr) != SQLITE_OK) return -1;
        if(parameter != nullptr)
            sqlite3_bind_text(statement, 1, parameter, -1, SQLITE_TRANSIENT);
        const int result = sqlite3_step(statement) == SQLITE_ROW ? sqlite3_column_int(statement, 0) : -1;
        sqlite3_finalize(statement);
        return result;
    };
    const int sameExpressionRowCount = QueryParameterizedCount(
        sameExpressionDatabase, "SELECT COUNT(*) FROM ids_same_expression", nullptr);
    const int repeatedExpressionRowCount = QueryParameterizedCount(
        sameExpressionDatabase, "SELECT COUNT(*) FROM ids_same_expression WHERE ids_text = ?", u8"⿱一一");
    const int uniqueExpressionRowCount = QueryParameterizedCount(
        sameExpressionDatabase, "SELECT COUNT(*) FROM ids_same_expression WHERE ids_text = ?", "#(S)");
    const int combinedComponentCount = QueryParameterizedCount(sameExpressionDatabase,
        "SELECT COUNT(*) FROM query_component_postings AS p JOIN glyphs AS g ON g.id = p.glyph_id "
        "WHERE (p.source_mask & 3) = 3 AND p.component_key = ? AND g.glyph_key = '相'", u8"木");
    const int strokeComponentCount = QueryParameterizedCount(sameExpressionDatabase,
        "SELECT COUNT(*) FROM query_component_postings AS p JOIN glyphs AS g ON g.id = p.glyph_id "
        "WHERE (p.source_mask & 1) != 0 AND p.component_key = ? AND g.glyph_key = '㔾'", u8"乙");
    const int compactIndexVersion = QueryParameterizedCount(sameExpressionDatabase,
        "SELECT COUNT(*) FROM metadata WHERE key = 'component_index_version' AND value = '2'", nullptr);
    sqlite3_close(sameExpressionDatabase);
    if(sameExpressionRowCount < 3 || repeatedExpressionRowCount < 3 || uniqueExpressionRowCount != 0)
        return Fail("The strict IDS hash table did not store only repeated raw expressions.");
    if(combinedComponentCount != 1 || strokeComponentCount != 1 || compactIndexVersion != 1)
        return Fail("The compact component index did not merge raw, HV, and stroke postings.");

    sqlite3* legacyIndexDatabase = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &legacyIndexDatabase, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        return Fail("The SQLite fixture could not be opened for legacy-index conversion.");
    const int legacyConversion = sqlite3_exec(legacyIndexDatabase,
        "BEGIN;"
        "CREATE TABLE legacy_postings(source_kind INTEGER NOT NULL, component_key TEXT NOT NULL, "
        "glyph_id INTEGER NOT NULL, PRIMARY KEY(source_kind, component_key, glyph_id));"
        "INSERT INTO legacy_postings SELECT 0, component_key, glyph_id FROM query_component_postings "
        "WHERE (source_mask & 1) != 0;"
        "INSERT INTO legacy_postings SELECT 1, component_key, glyph_id FROM query_component_postings "
        "WHERE (source_mask & 2) != 0;"
        "INSERT INTO legacy_postings SELECT 2, component_key, glyph_id FROM query_component_postings "
        "WHERE (source_mask & 4) != 0;"
        "DROP TABLE query_component_postings;"
        "ALTER TABLE legacy_postings RENAME TO query_component_postings;"
        "UPDATE metadata SET value = '1' WHERE key = 'component_index_version';"
        "COMMIT;", nullptr, nullptr, nullptr);
    sqlite3_close(legacyIndexDatabase);
    if(legacyConversion != SQLITE_OK) return Fail("The test could not construct a legacy component index.");

    IDSdatabase upgradedDatabase("replace-query");
    if(upgradedDatabase.isEmpty() || !ExpectMatch(upgradedDatabase, u8"<search=木>", u8"相"))
        return Fail("Legacy component-index migration changed query results.");
    sqlite3* upgradedIndexDatabase = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &upgradedIndexDatabase, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        return Fail("The migrated component-index database could not be opened.");
    const int upgradedVersion = QueryParameterizedCount(upgradedIndexDatabase,
        "SELECT COUNT(*) FROM metadata WHERE key = 'component_index_version' AND value = '2'", nullptr);
    const int upgradedComponentCount = QueryParameterizedCount(upgradedIndexDatabase,
        "SELECT COUNT(*) FROM query_component_postings AS p JOIN glyphs AS g ON g.id = p.glyph_id "
        "WHERE (p.source_mask & 3) = 3 AND p.component_key = ? AND g.glyph_key = '相'", u8"木");
    sqlite3_close(upgradedIndexDatabase);
    if(upgradedVersion != 1 || upgradedComponentCount != 1)
        return Fail("The legacy component index was not migrated to compact v2 storage.");

    sqlite3* missingIndexDatabase = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &missingIndexDatabase, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        return Fail("The SQLite fixture could not be opened for missing-index conversion.");
    const int missingIndexConversion = sqlite3_exec(missingIndexDatabase,
        "BEGIN; DROP TABLE query_component_postings; "
        "DELETE FROM metadata WHERE key = 'component_index_version'; COMMIT;", nullptr, nullptr, nullptr);
    sqlite3_close(missingIndexDatabase);
    if(missingIndexConversion != SQLITE_OK) return Fail("The test could not remove the derived index.");
    IDSdatabase rebuiltIndexDatabase("replace-query");
    if(rebuiltIndexDatabase.isEmpty() || !ExpectMatch(rebuiltIndexDatabase, u8"<search=木>", u8"相"))
        return Fail("A missing component index could not be rebuilt from IDS data.");
    sqlite3* rebuiltIndexFile = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &rebuiltIndexFile, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        return Fail("The rebuilt component-index database could not be opened.");
    const int rebuiltVersion = QueryParameterizedCount(rebuiltIndexFile,
        "SELECT COUNT(*) FROM metadata WHERE key = 'component_index_version' AND value = '2'", nullptr);
    sqlite3_close(rebuiltIndexFile);
    if(rebuiltVersion != 1) return Fail("A missing component index was not persisted independently.");

    sqlite3* futureIndexDatabase = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &futureIndexDatabase, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK)
        return Fail("The SQLite fixture could not be opened for future-version verification.");
    const int futureVersionUpdate = sqlite3_exec(futureIndexDatabase,
        "UPDATE metadata SET value = '999' WHERE key = 'component_index_version';", nullptr, nullptr, nullptr);
    sqlite3_close(futureIndexDatabase);
    if(futureVersionUpdate != SQLITE_OK) return Fail("The test could not set a future index version.");
    IDSdatabase futureIndexReader("replace-query");
    if(futureIndexReader.isEmpty() || !ExpectMatch(futureIndexReader, u8"<search=木>", u8"相"))
        return Fail("A future component-index version prevented in-memory fallback.");
    sqlite3* futureIndexFile = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &futureIndexFile, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        return Fail("The future-version component-index database could not be reopened.");
    const int preservedFutureVersion = QueryParameterizedCount(futureIndexFile,
        "SELECT COUNT(*) FROM metadata WHERE key = 'component_index_version' AND value = '999'", nullptr);
    sqlite3_close(futureIndexFile);
    if(preservedFutureVersion != 1) return Fail("A future component-index version was overwritten.");

    const std::vector<Ideograph> repeatedExpressionMatches = database.MatchQuery(ParseIDSOwned(u8"⿱一一").get());
    if(!HasIdeograph(repeatedExpressionMatches, u8"二") || !HasIdeograph(repeatedExpressionMatches, u8"亍") ||
        !HasIdeograph(repeatedExpressionMatches, u8"㐍"))
        return Fail("Strict IDS preprocessing did not return all glyphs sharing one raw expression.");

    std::remove("db/unifiable.sqlite");
    if(!database.ImportIWDSXml("db/iwds-srcseparation.xml"))
        return Fail("The IWDS SourceCodeSeparation fixture could not be imported.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_NONE;
    if(ExpectMatch(database, "⿰乙一", "由") || ExpectMatch(database, "⿰丙一", "由"))
        return Fail("IWDS unification leaked into strict matching.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_SOURCE_CODE_SEPARATION;
    if(!ExpectMatch(database, "⿰乙一", "由") || !ExpectMatch(database, "⿰丙一", "由"))
        return Fail("SourceCodeSeparation did not match direct and transitive groups.");
    IDSOwner sourceSeparationDetailQuery = ParseIDSOwned(u8"⿰乙一");
    if(sourceSeparationDetailQuery == nullptr)
        return Fail("The SourceCodeSeparation detail query did not parse.");
    const std::vector<IDSMatchDetail> sourceSeparationDetails =
        database.MatchDetailed(sourceSeparationDetailQuery.get());
    const auto detailForYou = std::find_if(sourceSeparationDetails.begin(), sourceSeparationDetails.end(),
        [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"由"); });
    const bool hasSourceSeparationRule = detailForYou != sourceSeparationDetails.end() &&
        std::find(detailForYou->preprocessRules.begin(), detailForYou->preprocessRules.end(),
            IDS_PREPROCESS_IWDS_SOURCE_CODE_SEPARATION) != detailForYou->preprocessRules.end();
    if(!hasSourceSeparationRule)
        return Fail("Match details did not record SourceCodeSeparation as a preprocessing rule.");
    IDSOwner sourceSeparationSearchQuery = ParseIDSOwned(u8"<search=乙>");
    if(sourceSeparationSearchQuery == nullptr)
        return Fail("The SourceCodeSeparation search query did not parse.");
    const std::vector<IDSMatchDetail> sourceSeparationSearchDetails =
        database.MatchDetailed(sourceSeparationSearchQuery.get());
    const auto searchDetailForYou = std::find_if(sourceSeparationSearchDetails.begin(),
        sourceSeparationSearchDetails.end(), [](const IDSMatchDetail& detail) {
            return detail.glyph == Ideograph(u8"由");
        });
    const bool hasNestedSourceSeparationRule = searchDetailForYou != sourceSeparationSearchDetails.end() &&
        std::find(searchDetailForYou->preprocessRules.begin(), searchDetailForYou->preprocessRules.end(),
            IDS_PREPROCESS_IWDS_SOURCE_CODE_SEPARATION) != searchDetailForYou->preprocessRules.end();
    if(!hasNestedSourceSeparationRule)
        return Fail("Nested any/search preprocessing did not preserve SourceCodeSeparation.");
    IDSOwner exactSourceSeparationSearchQuery = ParseIDSOwned(u8"<search=甲>");
    if(exactSourceSeparationSearchQuery == nullptr)
        return Fail("The exact SourceCodeSeparation search query did not parse.");
    const std::vector<IDSMatchDetail> exactSourceSeparationDetails =
        database.MatchDetailed(exactSourceSeparationSearchQuery.get());
    const auto exactSearchDetailForYou = std::find_if(exactSourceSeparationDetails.begin(),
        exactSourceSeparationDetails.end(), [](const IDSMatchDetail& detail) {
            return detail.glyph == Ideograph(u8"由");
        });
    const bool exactBranchHasSourceSeparationRule = exactSearchDetailForYou != exactSourceSeparationDetails.end() &&
        std::find(exactSearchDetailForYou->preprocessRules.begin(), exactSearchDetailForYou->preprocessRules.end(),
            IDS_PREPROCESS_IWDS_SOURCE_CODE_SEPARATION) != exactSearchDetailForYou->preprocessRules.end();
    if(exactBranchHasSourceSeparationRule)
        return Fail("An exact any/search branch was incorrectly marked as SourceCodeSeparation.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_LV1;
    if(ExpectMatch(database, u8"\u2ff0\u6c34\u706b", u8"\uE005"))
        return Fail("A concrete lv1 query matched an unrelated structure.");
    IDSdatabase reloadedIWDSDatabase("replace-query");
    reloadedIWDSDatabase.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_SOURCE_CODE_SEPARATION;
    if(!ExpectMatch(reloadedIWDSDatabase, "⿰丙一", "由"))
        return Fail("The IWDS SourceCodeSeparation cache did not persist after SQLite reload.");
    sqlite3* unifiableSqlite = nullptr;
    if(sqlite3_open_v2("db/unifiable.sqlite", &unifiableSqlite, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        return Fail("The IWDS unification database could not be opened.");
    auto QueryUnifiableCount = [unifiableSqlite](const char* sql) {
        sqlite3_stmt* statement = nullptr;
        if(sqlite3_prepare_v2(unifiableSqlite, sql, -1, &statement, nullptr) != SQLITE_OK) return -1;
        const int result = sqlite3_step(statement) == SQLITE_ROW ? sqlite3_column_int(statement, 0) : -1;
        sqlite3_finalize(statement);
        return result;
    };
    const int unificationGroupCount =
        QueryUnifiableCount("SELECT COUNT(*) FROM unifiable_groups WHERE level = 1");
    const int componentGroupCount =
        QueryUnifiableCount("SELECT COUNT(*) FROM unifiable_groups WHERE level = 2");
    const int unificationMemberCount = QueryUnifiableCount("SELECT COUNT(*) FROM unifiable_group_members");
    const int legacyPairTableCount =
        QueryUnifiableCount("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = 'unifiable_pairs'");
    sqlite3_close(unifiableSqlite);
    if(unificationGroupCount != 1 || componentGroupCount != 1 || unificationMemberCount != 6 || legacyPairTableCount != 0)
        return Fail("IWDS unification was not stored as one group with its members.");
    if(!database.ImportIWDSXml("db/iwds-levels.xml"))
        return Fail("The IWDS level 1/2 fixture could not be imported.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_NONE;
    if(ExpectMatch(database, "⿰一一", "三") || ExpectMatch(database, "⿱一一", "三"))
        return Fail("IWDS component data leaked into strict matching.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_SOURCE_CODE_SEPARATION;
    if(ExpectMatch(database, "⿰一一", "三") || ExpectMatch(database, "⿱一一", "三"))
        return Fail("IWDS component data leaked into SourceCodeSeparation matching.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_LV1;
    if(!ExpectMatch(database, "⿰一一", "三") || ExpectMatch(database, "⿱一一", "三"))
        return Fail("IWDS lv1 did not match an IDS component equivalence.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_LV2;
    if(!ExpectMatch(database, "⿰一一", "三") || !ExpectMatch(database, "⿱一一", "三"))
        return Fail("IWDS lv2 did not inherit lv1 or apply level 2 components.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_NONE;
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_NONE;
    const IDSOwnerList rawHVFixture    = database.GetRawIDSOwned(Ideograph(u8"\u340C"));
    const IDSOwnerList cachedHVFixture = database.GetIDSOwned(Ideograph(u8"\u340C"));
    if(rawHVFixture.size() != 1 || cachedHVFixture.size() != 2)
        return Fail("The HV query cache did not preserve all alternatives of one raw IDS.");
    const IDSOwnerList extractedHVFixture = database.HVExtractOwned(rawHVFixture.front().get());
    if(extractedHVFixture.size() != 2) return Fail("HVExtractOwned did not expose every valid HV alternative.");
    const Ideograph privateGlyph(u8"\uE000");
    const Ideograph reimportedPrivateGlyph(u8"\uE001");
    const Ideograph invalidPrivateGlyph(u8"\uE002");
    const Ideograph affectedBaseGlyph(u8"\u3412");
    const IDSOwnerList cacheBeforePrivateImport = database.GetIDSOwned(affectedBaseGlyph);
    if(cacheBeforePrivateImport.size() != 1 ||
        cacheBeforePrivateImport.front()->toString() != u8"\u25A4(\uE000|\u7532)")
        return Fail("The private-extension base cache fixture did not load.");
    if(database.ImportPrivateDB("db/private-extension-invalid.dat") == 0 ||
        !database.GetRawIDSOwned(invalidPrivateGlyph).empty())
        return Fail("An invalid private IDS import changed the database.");

    std::vector<IDSimportStage> privateImportStages;
    if(database.ImportPrivateDB("db/private-extension.dat", IDSDB_DEFAULT,
            [&](IDSimportStage stage) { privateImportStages.push_back(stage); }) != 0)
        return Fail("A valid private IDS library could not be imported.");
    const std::vector<IDSimportStage> expectedImportStages = {IDSimportStage::Reading, IDSimportStage::HVCache,
        IDSimportStage::StrokeNeutralCache, IDSimportStage::ComponentIndex, IDSimportStage::StrokeCache,
        IDSimportStage::Saving, IDSimportStage::StructureViews, IDSimportStage::Complete};
    if(privateImportStages != expectedImportStages)
        return Fail("Private IDS import did not report its stages in order.");
    if(database.GetLastImportReport().rebuiltCacheGlyphs != 2)
        return Fail("Private IDS import rebuilt an unexpected number of HV cache entries.");
    const IDSOwnerList privateRaw = database.GetRawIDSOwned(privateGlyph);
    const IDSOwnerList privateCache = database.GetIDSOwned(privateGlyph);
    const IDSOwnerList affectedCache = database.GetIDSOwned(affectedBaseGlyph);
    if(privateRaw.size() != 1 || privateRaw.front()->toString() != u8"\u2FF1\u4E00\u4E59" ||
        privateCache.size() != 1 || privateCache.front()->toString() != u8"\u25A4(\u4E00|\u4E59)" ||
        affectedCache.size() != 1 || affectedCache.front()->toString() != u8"\u25A4(\u4E00\u4E59|\u7532)")
        return Fail("Private IDS import did not update raw IDS and affected HV cache entries.");
    if(!ExpectMatch(database, u8"\u2FF3\u4E00\u4E59\u7532", u8"\u3412"))
        return Fail("A base glyph did not use its private component's rebuilt HV cache.");

    std::vector<IDSimportStage> privateReimportStages;
    if(database.ReimportPrivateDB("db/private-extension-reimport.dat", IDSDB_DEFAULT,
            [&](IDSimportStage stage) { privateReimportStages.push_back(stage); }) != 0)
        return Fail("The private IDS library could not be reimported.");
    if(privateReimportStages != expectedImportStages)
        return Fail("Private IDS reimport did not report its stages in order.");
    const IDSOwnerList revertedCache = database.GetIDSOwned(affectedBaseGlyph);
    if(!database.GetRawIDSOwned(privateGlyph).empty() ||
        database.GetRawIDSOwned(reimportedPrivateGlyph).size() != 1 ||
        revertedCache.size() != 1 || revertedCache.front()->toString() != u8"\u25A4(\uE000|\u7532)")
        return Fail("Reimporting a private IDS library did not replace old private entries and caches.");

    sqlite3* privateIndexDatabase = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &privateIndexDatabase, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        return Fail("The reimported private database could not be opened for index verification.");
    const int replacementPostingCount = QueryParameterizedCount(privateIndexDatabase,
        "SELECT COUNT(*) FROM query_component_postings AS p JOIN glyphs AS g ON g.id = p.glyph_id "
        "WHERE (p.source_mask & 1) != 0 AND p.component_key = '乙' AND g.glyph_key = ?", u8"\uE001");
    const int removedPostingCount = QueryParameterizedCount(privateIndexDatabase,
        "SELECT COUNT(*) FROM query_component_postings AS p JOIN glyphs AS g ON g.id = p.glyph_id "
        "WHERE (p.source_mask & 1) != 0 AND g.glyph_key = ?", u8"\uE000");
    sqlite3_close(privateIndexDatabase);
    if(replacementPostingCount != 1 || removedPostingCount != 0)
        return Fail("Private reimport did not replace the direct component postings.");

    IDSdatabase reloadedPrivateDatabase("replace-query");
    if(reloadedPrivateDatabase.isEmpty() || !reloadedPrivateDatabase.GetRawIDSOwned(privateGlyph).empty() ||
        reloadedPrivateDatabase.GetRawIDSOwned(reimportedPrivateGlyph).size() != 1 ||
        !ExpectMatch(reloadedPrivateDatabase, u8"\u2FF0\u7532\u4E59", u8"\uE001"))
        return Fail("Private IDS metadata or cache did not persist after SQLite reload.");

    if(database.ImportPrivateDB("db/iwds-variable-extension.dat") != 0)
        return Fail("The IWDS variable matching fixture could not be imported.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_LV1;
    if(!ExpectMatch(database, u8"⿰礼目", u8"祺") || !ExpectMatch(database, u8"⿱礼目", u8"\uE00A"))
        return Fail("IWDS lv1 did not perform the requested ⿰/⿱ structure transformation.");
    if(!ExpectMatch(database, u8"⿺礼目", u8"祺") || !ExpectMatch(database, u8"⿸礼目", u8"\uE00A"))
        return Fail("IWDS lv1 did not perform the reverse enclosure structure transformation.");
    if(!ExpectMatch(database, u8"<search=⿱龴田>", u8"\uE00B"))
        return Fail("A fixed IDS search term did not match its indexed component.");
    if(ExpectMatch(database, u8"\u2ff0\u6c34\u706b", u8"\uE005"))
        return Fail("IWDS lv1 variables were not substituted according to the concrete query.");
    if(ExpectMatch(database, u8"⿱⿰<var=a>隹灬", u8"雷"))
        return Fail("A variable query was widened by an unrelated lv1 structure template.");
    if(ExpectMatch(database, u8"⿱⿰⬚隹灬", u8"雷"))
        return Fail("A wildcard query was widened by an unrelated lv1 structure template.");
    if(!ExpectMatch(database, u8"⿱⿰<var=a>隹灬", u8"\U0002448F") ||
        !ExpectMatch(database, u8"⿱⿰⬚隹灬", u8"\U0002448F"))
        return Fail("Variable and wildcard queries did not match the same expanded component.");
    IDSOwner nestedGlyphQuery = ParseIDSOwned(u8"⿱睢灬");
    if(nestedGlyphQuery == nullptr)
        return Fail("The concrete nested IWDS query did not parse.");
    const std::vector<Ideograph> nestedGlyphMatches = database.MatchQuery(nestedGlyphQuery.get());
    if(nestedGlyphMatches.size() != 1 || !HasIdeograph(nestedGlyphMatches, u8"\u77a7"))
        return Fail("A concrete nested IWDS query did not remain constrained to its concrete equivalent.");
    if(!ExpectMatch(database, u8"⿱⿰⬚隹灬", u8"\uE008") ||
        !ExpectMatch(database, u8"⿱⿰<var=a>隹灬", u8"\uE008") ||
        !ExpectMatch(database, u8"⿱⿰⬚隹灬", u8"\uE009"))
        return Fail("The nested IWDS variable template did not match its intended structures.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_LV2;
    IDSOwner combinedStructureQuery = ParseIDSOwned(u8"⿱⬚一");
    if(combinedStructureQuery == nullptr)
        return Fail("The combined IWDS structure query did not parse.");
    const std::vector<std::string> combinedStructureEquivalents =
        database.GetEquivalentQueries(combinedStructureQuery.get());
    if(std::find(combinedStructureEquivalents.begin(), combinedStructureEquivalents.end(), u8"⿸⬚二") ==
        combinedStructureEquivalents.end())
        return Fail("IWDS lv2 did not combine structure and component alternatives.");
    if(!ExpectMatch(database, u8"⿰礼目", u8"祺") || !ExpectMatch(database, u8"⿱礼目", u8"\uE00A"))
        return Fail("IWDS lv2 did not preserve the requested ⿰/⿱ structure transformation.");
    if(!ExpectMatch(database, u8"⿺礼目", u8"祺") || !ExpectMatch(database, u8"⿸礼目", u8"\uE00A"))
        return Fail("IWDS lv2 did not preserve the reverse enclosure structure transformation.");
    if(ExpectMatch(database, u8"\u2ff0\u4e8c\u6c34", u8"\uE003") ||
        ExpectMatch(database, u8"\u2ff0\u4e8c\u6c34", u8"\uE004") ||
        !ExpectMatch(database, u8"\u2ff0\u4e8c\u2b1a", u8"\uE003") ||
        !ExpectMatch(database, u8"\u2ff0\u4e8c\u2b1a", u8"\uE004") ||
        ExpectMatch(database, u8"\u2ff0\u6c34\u706b", u8"\uE005") ||
        ExpectMatch(database, u8"\u2ff0\u6c34\u706b", u8"\uE004") ||
        !ExpectMatch(database, u8"\u2ff0\u2b1a\u2b1a", u8"\uE005") ||
        !ExpectMatch(database, u8"\u2ff0\u2b1a\u2b1a", u8"\uE004") ||
        !ExpectMatch(database, u8"\u2ff1\u96e8\u2ff0\u2b1a\u2b1a", u8"\uE006") ||
        !ExpectMatch(database, u8"\u2ff1\u96e8\u2ff0\u2b1a\u2b1a", u8"\uE007"))
        return Fail("IWDS lv2 variables did not preserve concrete substitutions.");
    const std::vector<Ideograph> nestedGlyphMatchesLv2 = database.MatchQuery(nestedGlyphQuery.get());
    if(nestedGlyphMatchesLv2.size() != 1 || !HasIdeograph(nestedGlyphMatchesLv2, u8"\u77a7"))
        return Fail("The lv2 concrete nested IWDS query became unconstrained.");
    IDSOwner groupedSearchQuery = ParseIDSOwned(u8"<search=\u2FF1\u4E8C\u4E00>");
    if(groupedSearchQuery == nullptr)
        return Fail("The grouped search query did not parse.");
    const std::vector<std::string> equivalentSearchQueries =
        database.GetEquivalentQueries(groupedSearchQuery.get());
    bool hasNestedAny = false;
    for(const std::string& equivalentQuery: equivalentSearchQueries)
        if(equivalentQuery.find("<any=") != std::string::npos) hasNestedAny = true;
    if(equivalentSearchQueries.size() != 1 || !hasNestedAny)
        return Fail("IWDS search preprocessing did not group alternatives in a nested any expression.");
    database.config.fuzzyMatch.unificationLevel = IWDS_UNIFICATION_NONE;
    IDSOwner repeatedVariable = ParseIDSOwned(u8"\u2FF1<var=part_1><var=part_1>");
    if(repeatedVariable == nullptr || repeatedVariable->toString() != u8"\u2FF1<var=part_1><var=part_1>")
        return Fail("A repeated IDS variable did not parse or round-trip.");
    if(!HasIdeograph(database.MatchQuery(repeatedVariable.get()), u8"\u340D") ||
        HasIdeograph(database.MatchQuery(repeatedVariable.get()), u8"\u340F"))
        return Fail("A repeated IDS variable did not retain the first subtree binding.");
    if(!ExpectMatch(database, u8"\u2FF1<var=left><var=right>", u8"\u340F"))
        return Fail("Distinct IDS variables did not bind independently.");
    if(!ExpectMatch(database, u8"<search=\u2FF1<var=part><var=part>>", u8"\u340D") ||
        ExpectMatch(database, u8"<search=\u2FF1<var=part><var=part>>", u8"\u340F"))
        return Fail("IDS variables did not retain bindings inside a search expression.");
    if(!ExpectMatch(database, u8"\u2FF0<var=suffix><var=suffix>", u8"\u3410"))
        return Fail("IDS variables did not ignore equivalent glyph suffixes.");
    if(!ExpectMatch(database, u8"\u2FF0<var=component><var=component>", u8"\U0002020C"))
        return Fail("IDS variables did not match the U+2020C suffix variants.");
    if(ParseIDSOwned("<var=>") != nullptr || ParseIDSOwned("<var=a!>") != nullptr ||
        ParseIDSOwned(u8"<var=\uFF21>") != nullptr)
        return Fail("An IDS variable accepted an invalid or fullwidth identifier.");
    const char* middleSearch = u8"<search=\u4E2D>";
    if(!ExpectMatch(database, middleSearch, u8"\u3402") || !ExpectMatch(database, middleSearch, u8"\u3403"))
        return Fail("The overlay query fixtures did not match before filtering.");
    IDSqueryOptions ignoreOverlay;
    ignoreOverlay.filter.ignoreOverlayStructure = true;
    IDSqueryOptions extA;
    extA.filter.glyphDomain  = IDS_GLYPH_DOMAIN_UNICODE;
    extA.filter.unicodeBlocks = {IDS_UNICODE_BLOCK_CJK_EXT_A};
    if(!ExpectMatchWithOptions(database, middleSearch, extA, u8"㐂") ||
        ExpectMatchWithOptions(database, middleSearch, extA, u8"勒"))
        return Fail("Unicode block filtering did not retain only CJK Extension A results.");
    IDSqueryOptions multipleBlocks;
    multipleBlocks.filter.glyphDomain = IDS_GLYPH_DOMAIN_UNICODE;
    multipleBlocks.filter.unicodeBlocks = {IDS_UNICODE_BLOCK_CJK_EXT_A, IDS_UNICODE_BLOCK_CJK_BASIC};
    if(!ExpectMatchWithOptions(database, middleSearch, multipleBlocks, u8"㐂") ||
        !ExpectMatchWithOptions(database, middleSearch, multipleBlocks, u8"勒"))
        return Fail("Multiple Unicode block filtering did not union selected blocks.");
    IDSCustomGlyphRange dictionaryRange;
    dictionaryRange.name = "dictionary-sample";
    dictionaryRange.exactGlyphs = {u8"㐂"};
    if(!database.RegisterGlyphRange(dictionaryRange)) return Fail("A custom glyph range could not be registered.");
    IDSqueryOptions dictionaryFilter;
    dictionaryFilter.filter.customRanges = {"dictionary-sample"};
    if(!ExpectMatchWithOptions(database, middleSearch, dictionaryFilter, u8"㐂") ||
        ExpectMatchWithOptions(database, middleSearch, dictionaryFilter, u8"勒"))
        return Fail("A registered custom glyph range did not filter results.");
    IDSCustomGlyphRange suffixRange;
    suffixRange.name = "lowercase-suffix";
    suffixRange.suffixes = {"a"};
    if(!database.RegisterGlyphRange(suffixRange)) return Fail("A suffix-only glyph range could not be registered.");
    IDSqueryOptions suffixFilter;
    suffixFilter.filter.customRanges = {"lowercase-suffix"};
    if(!ExpectMatchWithOptions(database, middleSearch, suffixFilter, u8"㐀a"))
        return Fail("A suffix-list custom glyph range did not match the expected glyph.");
    IDSqueryOptions privateGlyphs;
    privateGlyphs.filter.glyphDomain = IDS_GLYPH_DOMAIN_PRIVATE;
    IDSqueryOptions unicodeGlyphs;
    unicodeGlyphs.filter.glyphDomain = IDS_GLYPH_DOMAIN_UNICODE;
    if(!ExpectMatchWithOptions(database, u8"⿰二一", privateGlyphs, u8"\uE003") ||
        ExpectMatchWithOptions(database, u8"⿰二一", unicodeGlyphs, u8"\uE003"))
        return Fail("Unicode/private glyph-domain filtering did not separate PUA results.");
    if(ExpectMatchWithOptions(database, middleSearch, ignoreOverlay, u8"\u3402") ||
        !ExpectMatchWithOptions(database, middleSearch, ignoreOverlay, u8"\u3403") ||
        !ExpectMatchWithOptions(database, middleSearch, ignoreOverlay, u8"\u3404"))
        return Fail("Overlay filtering did not skip only overlay IDS entries.");
    if(!ExpectMatch(database, middleSearch, u8"\u52D2") ||
        ExpectMatchWithOptions(database, middleSearch, ignoreOverlay, u8"\u52D2"))
        return Fail("Overlay filtering did not reject a match that required recursive component expansion.");

    IDSqueryOptions ignoreLcSuffix;
    ignoreLcSuffix.filter.resultFilter = IDS_RESULT_IGNORE_LC_SUFFIX;
    if(!ExpectMatchWithOptions(database, middleSearch, ignoreLcSuffix, u8"\u3400") ||
        ExpectMatchWithOptions(database, middleSearch, ignoreLcSuffix, u8"\u3400a") ||
        !ExpectMatchWithOptions(database, middleSearch, ignoreLcSuffix, u8"\u3400B") ||
        !ExpectMatchWithOptions(database, middleSearch, ignoreLcSuffix, u8"\u3400C"))
        return Fail("Lowercase suffix filtering did not run in the database matcher.");

    IDSqueryOptions ignoreOtherLocales;
    ignoreOtherLocales.filter.resultFilter = IDS_RESULT_IGNORE_OTHER_LOCALES_BASE_ONLY;
    if(!ExpectMatchWithOptions(database, middleSearch, ignoreOtherLocales, u8"\u3400") ||
        ExpectMatchWithOptions(database, middleSearch, ignoreOtherLocales, u8"\u3400a") ||
        ExpectMatchWithOptions(database, middleSearch, ignoreOtherLocales, u8"\u3400B") ||
        ExpectMatchWithOptions(database, middleSearch, ignoreOtherLocales, u8"\u3400C") ||
        ExpectMatchWithOptions(database, middleSearch, ignoreOtherLocales, u8"\u3401B") ||
        ExpectMatchWithOptions(database, middleSearch, ignoreOtherLocales, u8"\u3401C"))
        return Fail("Strict locale filtering kept a variant without a matched base glyph.");
    if(!ExpectMatch(database, "⿰礻⬚", "祺"))
        return Fail("An enclosing radical did not expand for an open horizontal query.");
    if(ExpectMatch(database, "⿰⬚目", "祺"))
        return Fail("An enclosing radical matched a constrained horizontal query.");
    if(!ExpectMatch(database, u8"<search=㇯谁讠>", u8"隹"))
        return Fail("A subtract query nested inside <search=...> did not reduce to 隹.");

    IDSOwner subtractQuery = ParseIDSOwned(u8"㇯㐌五");
    if(subtractQuery == nullptr || subtractQuery->toString() != u8"㇯㐌五")
        return Fail("A subtract query did not parse.");
    if(!ExpectMatch(database, u8"㇯㐌五", u8"㐋")) return Fail("A subtract query did not match the reduced result.");

    if(!ExpectMatch(database, u8"⿰甲⬚", u8"由")) return Fail("A forced-HV left-right query did not match 由.");
    if(!ExpectMatch(database, u8"⿱二⬚", u8"三")) return Fail("A forced-HV above-below query did not match 三.");
    if(!ExpectMatch(database, u8"⿱⬚合", u8"㐑") || !ExpectMatch(database, u8"⿱不合", u8"㐑"))
        return Fail("A vertical query did not match a suffix-ambiguous expanded component.");
    if(!ExpectMatch(database, u8"⿲一二⬚", u8"横"))
        return Fail("A forced-HV left-middle-right query did not match 横.");
    if(!ExpectMatch(database, u8"⿳一二⬚", u8"竖"))
        return Fail("A forced-HV above-middle-below query did not match 竖.");
    IDSOwner suffixVariantQuery = ParseIDSOwned(u8"\u2FF1\u96E8\u2FFA\u9B3C\u2B1A");
    if(suffixVariantQuery == nullptr) return Fail("A suffix-variant query did not parse.");
    IDSOwnerList unpreservedSuffixVariants = database.HVExtractOwned(suffixVariantQuery.get());
    if(unpreservedSuffixVariants.empty()) return Fail("The suffix-variant query did not produce an HV candidate.");
    for(const auto& variant: unpreservedSuffixVariants)
        if(HasIdeograph(database.Match(variant.get()), u8"\u96F7"))
            return Fail("The suffix-variant regression fixture did not require ambiguous-glyph preservation.");
    if(!ExpectMatch(database, u8"\u2FF1\u96E8\u2FFA\u9B3C\u2B1A", u8"\u96F7"))
        return Fail("A suffixless glyph did not match its suffix variant in an HV query.");
    IDSOwner detailQuery = ParseIDSOwned(u8"⿱一一");
    if(detailQuery == nullptr)
        return Fail("The detail query did not parse.");
    const std::vector<IDSMatchDetail> details = database.MatchDetailed(detailQuery.get());
    const auto detailForEr = std::find_if(details.begin(), details.end(), [](const IDSMatchDetail& detail) {
        return detail.glyph == Ideograph(u8"二");
    });
    if(detailForEr == details.end() || detailForEr->matchedIDS.empty() || detailForEr->rawIDS.empty() ||
        detailForEr->matchPaths.empty())
        return Fail("Match details did not preserve the matched and raw IDS information.");

    IDSqueryOptions noPathTracking;
    noPathTracking.trackMatchPaths = false;
    const std::vector<IDSMatchDetail> noPathDetails = database.MatchDetailed(detailQuery.get(), noPathTracking);
    const auto noPathDetailForEr = std::find_if(noPathDetails.begin(), noPathDetails.end(), [](const IDSMatchDetail& detail) {
        return detail.glyph == Ideograph(u8"二");
    });
    if(noPathDetailForEr == noPathDetails.end() || !noPathDetailForEr->matchPaths.empty())
        return Fail("Disabling match-path tracking did not suppress structured paths.");

    IDSOwner indexedPathQuery = ParseIDSOwned(u8"⿰<any=一,中>一");
    if(indexedPathQuery == nullptr)
        return Fail("The indexed match-path query did not parse.");
    const std::vector<IDSMatchDetail> indexedPathDetails = database.MatchDetailed(indexedPathQuery.get());
    const auto detailForZao = std::find_if(indexedPathDetails.begin(), indexedPathDetails.end(),
        [](const IDSMatchDetail& detail) { return detail.glyph == Ideograph(u8"㐃"); });
    if(detailForZao == indexedPathDetails.end() || detailForZao->matchPaths.size() != 2)
        return Fail("Equivalent match paths were not deduplicated.");
    for(const IDSMatchPath& path: detailForZao->matchPaths)
        if(path.queryExpressionIndex != 0)
            return Fail("A deduplicated match path did not reference equivalent_syntax.");
    for(size_t left = 0; left < detailForZao->matchPaths.size(); left++)
        for(size_t right = left + 1; right < detailForZao->matchPaths.size(); right++) {
            const IDSMatchPath& first  = detailForZao->matchPaths[left];
            const IDSMatchPath& second = detailForZao->matchPaths[right];
            if(first.kind == second.kind && first.index == second.index && first.queryPath == second.queryPath &&
                first.path == second.path)
                return Fail("matchPaths still contains duplicate semantic paths.");
        }
    if(!HasIdeograph(database.GetSameIDSCharacters(Ideograph(u8"二")), u8"亍") ||
        !HasIdeograph(database.GetContainingCharacters(Ideograph(u8"一")), u8"二"))
        return Fail("Strict same-expression or reverse component lookup did not return expected glyphs.");
    IDSOwner hvRangeQuery = ParseIDSOwned(u8"⿱⬚合");
    if(hvRangeQuery == nullptr)
        return Fail("The HV range query did not parse.");
    const std::vector<IDSMatchDetail> hvRangeDetails = database.MatchDetailed(hvRangeQuery.get());
    const auto detailForQumu = std::find_if(hvRangeDetails.begin(), hvRangeDetails.end(), [](const IDSMatchDetail& detail) {
        return detail.glyph == Ideograph(u8"㐑");
    });
    const bool hasHeRange = detailForQumu != hvRangeDetails.end() &&
        std::any_of(detailForQumu->matchPaths.begin(), detailForQumu->matchPaths.end(), [](const IDSMatchPath& path) {
            return path.kind == IDS_MATCH_PATH_NODE && path.queryPath == "/child[1:2]" && path.path == "/child[1:3]";
        });
    if(!hasHeRange)
        return Fail("HVExtract component matching did not expose the concrete replacement range in matchPaths.");
    if(ParseIDSOwned(u8"⿰贝⬚") == nullptr) return Fail("A normal open IDS query no longer parsed.");
    IDSOwner shortSearch = ParseIDSOwned(u8"<search=⺆,二>");
    if(shortSearch == nullptr || shortSearch->toString() != u8"<search=⺆,二>")
        return Fail("An unquoted unified search expression did not parse or round-trip.");
    IDSOwner quotedSearch = ParseIDSOwned(u8"<search=\"⿻[a,b]一二\",'三'>");
    if(quotedSearch == nullptr || quotedSearch->toString() != u8"<search=\"⿻[a,b]一二\",三>")
        return Fail("Quoted unified search terms did not parse or round-trip.");
    IDSOwner anySearch = ParseIDSOwned(u8"<any=\u4E00,\u4E8C>");
    if(anySearch == nullptr || anySearch->toString() != u8"<any=\u4E00,\u4E8C>")
        return Fail("An any expression did not parse or round-trip.");
    if(ParseIDSOwned(u8"<any=\u4E00,<residue=1>>") != nullptr ||
        ParseIDSOwned(u8"<any=\u2FF1\u4E00<residue=1>,\u4E8C>") != nullptr)
        return Fail("An any expression accepted a residue condition.");
    if(!ExpectMatch(database, "<stroke=2>", "二")) return Fail("An exact stroke-count IDS query did not match 二.");
    if(!ExpectMatch(database, "⿱<stroke=1><stroke=1>", "二"))
        return Fail("A nested stroke-count IDS query did not match 二.");
    if(!ExpectMatch(database, "<stroke=1>", "〇"))
        return Fail("Continuous curve fragments were not counted as one stroke.");
    if(!ExpectMatch(database, "<stroke=1>", "字") || ExpectMatch(database, "<stroke=2>", "字"))
        return Fail("A pure letter stroke expression was not counted as one stroke.");
    IDSOwner negatedStroke = ParseIDSOwned(u8"#(-\U000200CC\u4E59)");
    if(negatedStroke == nullptr || negatedStroke->toString() != u8"#(-\U000200CC\u4E59)")
        return Fail("A negated non-ASCII stroke token did not round-trip.");
    if(!ExpectMatch(database, "<stroke=2>", u8"\u353E"))
        return Fail("The stroke count for U+353E was not calculated as two.");
    if(!ExpectMatch(database, "<stroke=1>", u8"\u66F2") || ExpectMatch(database, "<stroke=2>", u8"\u66F2"))
        return Fail("Curve fragments did not connect adjacent stroke segments.");
    if(!ExpectMatch(database, "<stroke=2>", u8"\u65AD"))
        return Fail("A break marker did not separate curve-connected stroke segments.");
    if(!(Ideograph(u8"\u7532") == Ideograph(u8"\u7532.")) || !ExpectMatch(database, "<stroke=2>", u8"\u7531"))
        return Fail("A standalone dot suffix was not normalized to the base glyph for stroke counting.");
    if(!ExpectComponentSearch(database, "<stroke=1>", "多") || !ExpectComponentSearch(database, "<stroke=2>", "多"))
        return Fail("A glyph with multiple IDS values did not retain all stroke counts.");
    if(!ExpectComponentSearch(database, "<stroke=2>", "二"))
        return Fail("An exact component stroke query did not match 二.");
    if(!ExpectMatch(database, u8"<search=\u4E8C,<residue=0>>", u8"\u4E8C") ||
        !ExpectMatch(database, u8"<search=\u4E8C,<residue=0>>", u8"\u4E8D"))
        return Fail("A zero-residue glyph search did not match identical IDS entries.");
    if(ExpectMatch(database, u8"<search=\u4E8C,<residue=2>>", u8"\u4E8C") ||
        ExpectMatch(database, u8"<search=\u4E8C,<residue=1>>", u8"\u4E8C"))
        return Fail("A whole-glyph match incorrectly retained its own strokes as residue.");
    if(!ExpectComponentSearch(database, u8"\u4E00<residue=1>", u8"\u4E8C"))
        return Fail("A residue query did not count the remaining component strokes.");
    if(!ExpectComponentSearch(database, u8"\u4E00<residue=2>", u8"\u4E09"))
        return Fail("A residue query did not ignore the remaining IDS structure.");
    if(!ParseComponentSearchTerms(u8"\u4E00<residue=1><residue=2>").empty())
        return Fail("A component search accepted multiple residue conditions.");
    if(!ExpectComponentSearch(database, "<stroke=-2>", "一"))
        return Fail("An upper-bounded component stroke query did not match 一.");
    if(!ExpectComponentSearch(database, "<stroke=2->", "三"))
        return Fail("A lower-bounded component stroke query did not match 三.");
    if(!ExpectComponentSearch(database, "<stroke=2-3>", "二"))
        return Fail("A ranged component stroke query did not match 二.");
    // ~N 在解析阶段归一化为以中心值为基准的闭区间。
    IDSOwner strokeDelta = ParseIDSOwned("<stroke=21~1>");
    IDSOwner residueDelta = ParseIDSOwned("<residue=12~2>");
    if(strokeDelta == nullptr || strokeDelta->toString() != "<stroke=20-22>" || residueDelta == nullptr ||
        residueDelta->toString() != "<residue=10-14>" || ParseIDSOwned("<stroke=21~1-2>") != nullptr)
        return Fail("Stroke and residue delta syntax was not normalized or validated correctly.");
    if(!ExpectComponentSearch(database, "<stroke=2~1>", "一") ||
        !ExpectComponentSearch(database, "<stroke=2~1>", "二"))
        return Fail("A stroke delta query did not match the normalized interval.");
    if(!ExpectComponentSearch(database, "一<stroke=2>", "二"))
        return Fail("A mixed component and stroke query did not stop after all terms matched.");

    if(!ExpectComponentSearch(database, u8"一二", u8"三"))
        return Fail("A legacy two-component search did not match 三.");
    if(!ExpectMatch(database, u8"<search=一,二>", u8"三"))
        return Fail("A top-level unified search expression did not match 三.");
    IDSOwner repeatedSearch = ParseIDSOwned(u8"<search=一,一>");
    if(repeatedSearch == nullptr) return Fail("The repeated-component search query did not parse.");
    const std::vector<IDSMatchDetail> repeatedDetails = database.MatchDetailed(repeatedSearch.get());
    const auto detailForErRepeated = std::find_if(repeatedDetails.begin(), repeatedDetails.end(), [](const IDSMatchDetail& detail) {
        return detail.glyph == Ideograph(u8"二");
    });
    const bool hasFirstRepeatedPath = detailForErRepeated != repeatedDetails.end() &&
        std::any_of(detailForErRepeated->matchPaths.begin(), detailForErRepeated->matchPaths.end(), [](const IDSMatchPath& path) {
            return path.kind == IDS_MATCH_PATH_ALL_TERM && path.index == 0 && path.path == "/child[0]";
        });
    const bool hasSecondRepeatedPath = detailForErRepeated != repeatedDetails.end() &&
        std::any_of(detailForErRepeated->matchPaths.begin(), detailForErRepeated->matchPaths.end(), [](const IDSMatchPath& path) {
            return path.kind == IDS_MATCH_PATH_ALL_TERM && path.index == 1 && path.path == "/child[1]";
        });
    if(!hasFirstRepeatedPath || !hasSecondRepeatedPath)
        return Fail("Repeated search terms did not receive distinct match paths.");
    if(ExpectMatch(database, u8"<search=一,一,一>", u8"二"))
        return Fail("Repeated search terms incorrectly reused one matched component.");
    IDSOwner exceptSearch = ParseIDSOwned(u8"<search=\u7532,<except=\u4E59,\u4E19>>");
    if(exceptSearch == nullptr || exceptSearch->toString() != u8"<search=\u7532,<except=\u4E59,\u4E19>>")
        return Fail("An except expression did not parse or round-trip.");
    IDSOwner rootExcept = ParseIDSOwned(u8"<except=\u4E59>");
    if(rootExcept == nullptr || rootExcept->toString() != u8"<except=\u4E59>")
        return Fail("A root exception did not parse or round-trip.");
    if(ParseIDSOwned(u8"<search=\u7532,<except=\u4E59>,<except=\u4E19>>") != nullptr ||
        ParseIDSOwned(u8"<search=<except=\u4E59>>") != nullptr ||
        ParseIDSOwned(u8"<any=\u7532,<except=<residue=1>>>") != nullptr ||
        ParseIDSOwned(u8"\u2FF0<except=\u7532>\u4E59") != nullptr)
        return Fail("An except expression was accepted outside its allowed search context.");
    if(!ExpectMatch(database, u8"<search=\u7532,<except=\u4E59>>", u8"\u3408") ||
        ExpectMatch(database, u8"<search=\u7532,<except=\u4E59>>", u8"\u3407"))
        return Fail("A search exception did not exclude matching component terms.");
    if(!ExpectMatch(database, u8"<except=\u4E59>", u8"\u3408") ||
        ExpectMatch(database, u8"<except=\u4E59>", u8"\u3407") ||
        ExpectMatch(database, u8"<except=\u4E59>", u8"\u3409"))
        return Fail("A root exception did not exclude matching ideographs across all IDS entries.");
    if(!ExpectMatch(database, u8"<search=\u4E59,\u4E19>", u8"\u340A"))
        return Fail("The conjunction exception fixture did not load.");
    if(ExpectMatch(database, u8"<search=\u7532,<except=\u4E59,\u4E19>>", u8"\u3407") ||
        ExpectMatch(database, u8"<search=\u7532,<except=\u4E59,\u4E19>>", u8"\u3408") ||
        ExpectMatch(database, u8"<search=\u7532,<except=\u4E59,\u4E19>>", u8"\u3409") ||
        ExpectMatch(database, u8"<search=\u7532,<except=\u4E59,\u4E19>>", u8"\u340A"))
        return Fail("Direct exception terms were not treated as alternatives.");
    if(!ExpectMatch(database, u8"<search=\u7532,<except=<search=\u4E59,\u4E19>>>", u8"\u3407") ||
        !ExpectMatch(database, u8"<search=\u7532,<except=<search=\u4E59,\u4E19>>>", u8"\u3408") ||
        !ExpectMatch(database, u8"<search=\u7532,<except=<search=\u4E59,\u4E19>>>", u8"\u3409") ||
        ExpectMatch(database, u8"<search=\u7532,<except=<search=\u4E59,\u4E19>>>", u8"\u340A"))
        return Fail("A nested search exception did not require every component.");
    if(!ExpectMatch(database, u8"<except=<search=\u4E59,\u4E19>>", u8"\u3407") ||
        !ExpectMatch(database, u8"<except=<search=\u4E59,\u4E19>>", u8"\u3408") ||
        !ExpectMatch(database, u8"<except=<search=\u4E59,\u4E19>>", u8"\u3409") ||
        ExpectMatch(database, u8"<except=<search=\u4E59,\u4E19>>", u8"\u340A"))
        return Fail("A root nested search exception did not require every component.");
    if(!ExpectMatch(database, u8"<any=\u3407,\u3408,<except=\u4E59>>", u8"\u3408") ||
        ExpectMatch(database, u8"<any=\u3407,\u3408,<except=\u4E59>>", u8"\u3407"))
        return Fail("An any exception did not exclude a direct OR match.");
    if(!ExpectMatch(database, u8"<search=<any=\u7532,\u4E19,<except=\u4E59>>>", u8"\u3408") ||
        ExpectMatch(database, u8"<search=<any=\u7532,\u4E19,<except=\u4E59>>>", u8"\u3407"))
        return Fail("A nested any exception did not preserve its exclusion condition.");
    if(!ExpectMatch(database, u8"<any=\u7532,\u4E8C>", u8"\u4E8C") ||
        ExpectMatch(database, u8"<any=\u7532,\u4E8C>", u8"\u7531") ||
        ExpectMatch(database, u8"<any=\u7532,\u4E8C>", u8"\u4E09"))
        return Fail("An any expression did not use direct OR matching.");
    IDSOwner nestedAnySearch = ParseIDSOwned(u8"<search=<any=\u7532,\u4E8C>>");
    if(nestedAnySearch == nullptr) return Fail("A nested any expression did not parse.");
    if(!ExpectMatch(database, u8"<search=<any=\u7532,\u4E8C>>", u8"\u7531"))
        return Fail("A nested any expression did not match the first component alternative.");
    if(!ExpectMatch(database, u8"<search=<any=\u7532,\u4E8C>>", u8"\u4E09"))
        return Fail("A nested any expression did not match the second component alternative.");
    if(ExpectMatch(database, u8"<search=<any=\u7532,\u4E8C>>", u8"\u3007"))
        return Fail("A nested any expression matched a non-member character.");
    if(!ExpectMatch(database, u8"<search=<any=\u7532,\u2FF1\u4E00\u4E00>>", u8"\u7531") ||
        !ExpectMatch(database, u8"<search=<any=\u7532,\u2FF1\u4E00\u4E00>>", u8"\u4E8C") ||
        ExpectMatch(database, u8"<search=<any=\u7532,\u2FF1\u4E00\u4E00>>", u8"\u3007"))
        return Fail("A mixed glyph/IDS any search lost a branch or accepted an unrelated glyph.");
    if(!ExpectMatch(database, u8"<any=\u2FF1\u4E00\u4E00,\u2FF0\u7532\u4E00>", u8"\u4E8C"))
        return Fail("An any expression did not accept an IDS term.");
    if(!ExpectMatch(database, u8"⿱<search=一>一", u8"二"))
        return Fail("A nested unified search expression did not match 二.");
    if(!ExpectMatch(database, u8"<search=⿱一一>", u8"二"))
        return Fail("An IDS term inside a unified search expression did not match 二.");
    if(!ExpectMatch(database, "<search=\\u4E00,\\u4E8C>", u8"三"))
        return Fail("Unicode escapes were not expanded before unified search parsing.");
    if(!ExpectMatch(database, "\\u2FF1\\u4E00\\u4E00", u8"二"))
        return Fail("Unicode escapes were not expanded before IDS matching.");
    if(ParseIDSOwned("\\uD800") != nullptr || ParseIDSOwned("\\U00110000") != nullptr ||
        ParseIDSOwned("\\U0010FFFF") == nullptr)
        return Fail("Unicode escape validation accepted an invalid scalar value or rejected U+10FFFF.");

    if(ParseIDSOwned("#(丨b一𠃍)") == nullptr) return Fail("A basic stroke chain did not parse.");
    if(ParseIDSOwned("#(-(一𠃍-丨b一)𠂭𰀄)") == nullptr) return Fail("A grouped stroke chain did not parse.");
    if(ParseIDSOwned("⿺乚#(丨b一𠃍)") == nullptr)
        return Fail("A surrounding structure containing a stroke chain did not parse.");
    if(ParseIDSOwned("⿻[1:]⿺乚#(丨b一𠃍)#(-(一𠃍-丨b一)𠂭𰀄)") == nullptr)
        return Fail("An overlay structure containing grouped strokes did not parse.");
    if(ParseIDSOwned("⿹⺈⿴⿻[1:]⿺乚#(丨b一𠃍)#(-(一𠃍-丨b一)𠂭𰀄)#(一)") == nullptr)
        return Fail("A nested surrounding structure containing grouped strokes did not parse.");
    if(ParseIDSOwned("▥(禾▤(⿹⺈⿴⿻[1:]⿺乚#(丨b一𠃍)#(-(一𠃍-丨b一)𠂭𰀄)#(一))|火)") == nullptr)
        return Fail("An arrangement containing grouped strokes did not parse.");
    IDSOwner complexStrokeIds = ParseIDSOwned("▤(▥(禾▤(⿹⺈⿴⿻[1:]⿺乚#(丨b一𠃍)#(-(一𠃍-丨b一)𠂭𰀄)#(一))|火))");
    if(complexStrokeIds == nullptr) return Fail("A nested stroke IDS did not parse.");
    if(ParseIDSOwned(complexStrokeIds->toString()) == nullptr) return Fail("A nested stroke IDS did not round-trip.");

    if(!ExpectMatch(database, u8"\U0001F504\u8D62\u8D1D\u2B1A", u8"\u8D62") ||
        !ExpectMatch(database, u8"\U0001F504\u8D62\u8D1D\u2B1A", u8"\u5B34"))
        return Fail("A wildcard replacement query did not match all replacement values.");
    if(!ExpectMatch(database, "🔄赢贝女", "嬴")) return Fail("The leaf-component replacement query did not find 嬴.");
    if(!ExpectMatch(database, "🔄湘相先", "洗"))
        return Fail("The horizontal compound replacement query did not find 洗.");
    if(!ExpectMatch(database, "🔄湘沐木", "相"))
        return Fail("The horizontal prefix replacement query did not find 相.");
    if(!ExpectMatch(database, "🔄纵复丁", "结"))
        return Fail("The vertical compound replacement query did not find 结.");

    IDSOwner originalQuery = ParseIDSOwned("🔄赢贝女");
    if(HasIdeograph(database.Match(originalQuery.get()), "赢"))
        return Fail("The source character matched its replacement query.");
    if(!database.GetIDSOwned(Ideograph("坏")).empty())
        return Fail("A query-only replacement operator was stored in the database.");

    sqlite3* sqlite = nullptr;
    if(sqlite3_open_v2("db/replace-query.sqlite", &sqlite, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        return Fail("The SQLite test database could not be opened.");
    sqlite3_stmt* columnStatement = nullptr;
    const bool    hasStrokeCount =
        sqlite3_prepare_v2(sqlite, "SELECT 1 FROM pragma_table_info('glyphs') WHERE name = 'stroke_count'", -1,
            &columnStatement, nullptr) == SQLITE_OK &&
        sqlite3_step(columnStatement) == SQLITE_ROW;
    if(columnStatement != nullptr) sqlite3_finalize(columnStatement);
    sqlite3_stmt* countStatement = nullptr;
    std::string   cachedStrokeCounts;
    const bool    hasCachedStrokeCount =
        sqlite3_prepare_v2(sqlite, "SELECT stroke_count FROM glyphs WHERE glyph_key = '二'", -1, &countStatement,
            nullptr) == SQLITE_OK &&
        sqlite3_step(countStatement) == SQLITE_ROW;
    if(hasCachedStrokeCount) {
        const unsigned char* text = sqlite3_column_text(countStatement, 0);
        if(text != nullptr) cachedStrokeCounts = reinterpret_cast<const char*>(text);
    }
    if(countStatement != nullptr) sqlite3_finalize(countStatement);
    auto QueryCount = [sqlite](const char* sql) {
        sqlite3_stmt* statement = nullptr;
        if(sqlite3_prepare_v2(sqlite, sql, -1, &statement, nullptr) != SQLITE_OK) return -1;
        const int result = sqlite3_step(statement) == SQLITE_ROW ? sqlite3_column_int(statement, 0) : -1;
        sqlite3_finalize(statement);
        return result;
    };
    const int idsEntryStrokeColumn =
        QueryCount("SELECT COUNT(*) FROM pragma_table_info('ids_entries') WHERE name = 'stroke_count'");
    const int idsEntryStrokeCount = QueryCount(
        "SELECT COUNT(*) FROM ids_entries JOIN glyphs ON glyphs.id = ids_entries.glyph_id " "WHERE glyphs.glyph_key = '二' AND ids_entries.stroke_count = '[2]'");
    const int multiEntryCounts = QueryCount(
        "SELECT COUNT(*) FROM ids_entries JOIN glyphs ON glyphs.id = ids_entries.glyph_id " "WHERE glyphs.glyph_key = '多' AND ids_entries.stroke_count IN ('[1]', '[2]')");
    const int multiGlyphCounts =
        QueryCount("SELECT COUNT(*) FROM glyphs WHERE glyph_key = '多' AND stroke_count = '[1,2]'");
    const int u353eStorage = QueryCount(
        u8"SELECT COUNT(*) FROM ids_entries JOIN glyphs ON glyphs.id = ids_entries.glyph_id "
        "WHERE glyphs.glyph_key = '\u353E' AND ids_entries.raw_ids_text = '#(-\U000200CC\u4E59)' "
        "AND glyphs.stroke_count = '[2]' AND ids_entries.stroke_count = '[2]'");
    const int queryCacheTable =
        QueryCount("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = 'query_ids_entries'");    const int privateGlyphTable =
        QueryCount("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = 'private_glyphs'");
    const int iwdsIndexKeyTable =
        QueryCount("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = 'iwds_subtree_index_keys'");
    const int iwdsIndexEntryTable =
        QueryCount("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = 'iwds_subtree_index_entries'");
    const int reimportedPrivateGlyphRow = QueryCount(
        u8"SELECT COUNT(*) FROM private_glyphs JOIN glyphs ON glyphs.id = private_glyphs.glyph_id "
        "WHERE glyphs.glyph_key = '\uE001'");
    const int schemaVersion8 =
        QueryCount("SELECT COUNT(*) FROM metadata WHERE key = 'schema_version' AND value = '8'");
    const int rawHVFixtureEntries = QueryCount(
        "SELECT COUNT(*) FROM ids_entries JOIN glyphs ON glyphs.id = ids_entries.glyph_id " "WHERE glyphs.glyph_key = '\u340C'");
    const int cachedHVFixtureEntries = QueryCount(
        "SELECT COUNT(*) FROM query_ids_entries JOIN glyphs ON glyphs.id = query_ids_entries.glyph_id " "WHERE glyphs.glyph_key = '\u340C'");
    const int legacyStrokeTables = QueryCount(
        "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' " "AND name IN ('ids_entry_stroke_counts', 'glyph_stroke_counts')");
    const int nullStrokeCounts = QueryCount(
        "SELECT (SELECT COUNT(*) FROM glyphs WHERE stroke_count IS NULL OR stroke_count = '') + " "(SELECT COUNT(*) FROM ids_entries WHERE stroke_count IS NULL OR stroke_count = '')");
    sqlite3_close(sqlite);
    if(!hasStrokeCount) return Fail("The SQLite glyph schema does not reserve stroke_count.");
    if(!hasCachedStrokeCount || cachedStrokeCounts != "[2]")
        return Fail("The SQLite glyph cache did not persist 二 as a JSON stroke-count array.");
    if(idsEntryStrokeColumn != 1 || idsEntryStrokeCount != 1)
        return Fail("The SQLite IDS entry stroke_count was not persisted as a JSON array.");
    if(multiEntryCounts != 2 || multiGlyphCounts != 1)
        return Fail("The SQLite primary tables did not preserve all IDS stroke-count values.");
    if(queryCacheTable != 1 || rawHVFixtureEntries != 1 || cachedHVFixtureEntries != 2)
        return Fail("The SQLite schema did not persist raw IDS and all HV query-cache alternatives.");
    if(privateGlyphTable != 1 || reimportedPrivateGlyphRow != 1 || schemaVersion8 != 1)
        return Fail("The SQLite schema did not persist private IDS glyph metadata.");
    if(iwdsIndexKeyTable != 0 || iwdsIndexEntryTable != 0)
        return Fail("The main IDS SQLite database unexpectedly contains an IWDS inverted cache.");
    if(legacyStrokeTables != 0 || nullStrokeCounts != 0)
        return Fail("The SQLite schema retained redundant stroke tables or empty stroke_count fields.");
    if(u353eStorage != 1)
        return Fail("The SQLite raw IDS text or stroke cache for U+353E did not match the source data.");

    IDSOwner missingComponentQuery = ParseIDSOwned("🔄赢木女");
    if(missingComponentQuery == nullptr) return Fail("The missing-component query did not parse.");
    if(!database.Match(missingComponentQuery.get()).empty())
        return Fail("A replacement query matched without the requested component.");

    std::remove("db/same-ids-components.sqlite");
    {
        IDSdatabase sameIDSDatabase("same-ids-components");
        IDSImportReader reader = [](const IDSImportRecordCallback& emit, std::string&) {
            auto add = [&emit](const char* glyph, const char* expression) {
                IDSImportRecord record;
                record.line       = 1;
                record.idsIndex   = 1;
                record.glyphs     = {glyph};
                record.expression = expression;
                record.ids        = expression;
                return emit(record);
            };

            return add(u8"\uE110", "#(S)") &&
                add(u8"\uE111", "#(S)") &&
                add(u8"\uE112", u8"\u2FF1\uE110\u4E09") &&
                add(u8"\uE113", u8"\u2FF1\uE111\u4E09") &&
                add(u8"\uE114", "#(T)");
        };
        if(sameIDSDatabase.ImportDB(reader) != 0)
            return Fail("The same-IDS component fixture could not be imported.");

        IDSOwner sameIDSQuery = ParseIDSOwned(u8"\u2FF1\uE110\u4E09");
        if(sameIDSQuery == nullptr)
            return Fail("The same-IDS component query did not parse.");

        const std::vector<std::string> equivalentQueries =
            sameIDSDatabase.GetEquivalentQueries(sameIDSQuery.get());
        bool hasSameIDSVariant = false;
        for(const std::string& equivalentQuery: equivalentQueries)
            if(equivalentQuery.find(u8"\uE111") != std::string::npos) hasSameIDSVariant = true;
        if(!hasSameIDSVariant)
            return Fail("Same-IDS component preprocessing did not expose the alternate glyph.");

        const std::vector<Ideograph> matches = sameIDSDatabase.MatchQuery(sameIDSQuery.get());
        if(!HasIdeograph(matches, u8"\uE112") || !HasIdeograph(matches, u8"\uE113") ||
            HasIdeograph(matches, u8"\uE114"))
            return Fail("Same-IDS component matching did not preserve the exact set boundary.");
    }
    std::remove("db/same-ids-components.sqlite");

    std::remove("db/single-stroke-suffix.sqlite");
    {
        IDSdatabase singleStrokeDatabase("single-stroke-suffix");
        IDSImportReader reader = [](const IDSImportRecordCallback& emit, std::string&) {
            auto add = [&emit](const char* glyph, const char* expression) {
                IDSImportRecord record;
                record.line       = 1;
                record.idsIndex   = 1;
                record.glyphs     = {glyph};
                record.expression = expression;
                record.ids        = expression;
                return emit(record);
            };

            return add(u8"\uE120", u8"\u2FF0\u4E00\u4E36") &&
                add(u8"\uE121", u8"\u2FF0\u4E00t\u4E36") &&
                add(u8"\u4E00", "#(T)") &&
                add(u8"\u4E00t", "#(T)");
        };
        if(singleStrokeDatabase.ImportDB(reader) != 0)
            return Fail("The single-stroke suffix fixture could not be imported.");

        IDSOwner singleStrokeQuery = ParseIDSOwned(u8"\u2FF0\u31D0\u4E36");
        if(singleStrokeQuery == nullptr)
            return Fail("The single-stroke query did not parse.");

        const std::vector<Ideograph> matches = singleStrokeDatabase.MatchQuery(singleStrokeQuery.get());
        if(!HasIdeograph(matches, u8"\uE120") || !HasIdeograph(matches, u8"\uE121"))
            return Fail("Structural CJK stroke aliases lost same-base suffix equivalence.");

        IDSOwner ordinaryStrokeQuery = ParseIDSOwned(u8"\u2FF0\u4E00\u4E36");
        if(ordinaryStrokeQuery == nullptr)
            return Fail("The ordinary single-stroke query did not parse.");

        const std::vector<Ideograph> ordinaryMatches = singleStrokeDatabase.MatchQuery(ordinaryStrokeQuery.get());
        if(!HasIdeograph(ordinaryMatches, u8"\uE120") || !HasIdeograph(ordinaryMatches, u8"\uE121"))
            return Fail("Structural stroke components lost same-base suffix equivalence.");
    }
    std::remove("db/single-stroke-suffix.sqlite");

    std::remove("db/single-stroke-same-ids.sqlite");
    {
        IDSdatabase singleStrokeSameIDSDatabase("single-stroke-same-ids");
        IDSImportReader reader = [](const IDSImportRecordCallback& emit, std::string&) {
            auto add = [&emit](const char* glyph, const char* expression) {
                IDSImportRecord record;
                record.line       = 1;
                record.idsIndex   = 1;
                record.glyphs     = {glyph};
                record.expression = expression;
                record.ids        = record.expression;
                return emit(record);
            };

            return add(u8"\u31CD", "#(HSHw)") &&
                add(u8"\u31C8w", "#(HSHw)") &&
                add(u8"\u31C8", "#(HSHw)") &&
                add(u8"\uE131", u8"\u2FF0\u31CD\u4E00") &&
                add(u8"\uE132", u8"\u2FF0\u31C8w\u4E00") &&
                add(u8"\uE133", u8"\u2FF0\u31C8\u4E00");
        };
        if(singleStrokeSameIDSDatabase.ImportDB(reader) != 0)
            return Fail("The same-IDS single-stroke fixture could not be imported.");

        IDSOwner query = ParseIDSOwned(u8"<search=\u31CD>");
        if(query == nullptr)
            return Fail("The same-IDS single-stroke query did not parse.");

        for(const std::string& equivalentQuery: singleStrokeSameIDSDatabase.GetEquivalentQueries(query.get()))
            if(equivalentQuery.find(u8"\u31C8w") != std::string::npos)
                return Fail("Single-stroke preprocessing exposed a suffixed same-IDS variant.");

        const std::vector<Ideograph> matches = singleStrokeSameIDSDatabase.MatchQuery(query.get());
        if(!HasIdeograph(matches, u8"\uE131") || !HasIdeograph(matches, u8"\uE133") ||
            !HasIdeograph(matches, u8"\uE132"))
            return Fail("Exact single-stroke signatures did not recognize a suffixed identical shape.");
    }
    std::remove("db/single-stroke-same-ids.sqlite");

    std::remove("db/cjk-symbol-fallback.sqlite");
    {
        IDSdatabase cjkSymbolDatabase("cjk-symbol-fallback");
        IDSImportReader reader = [](const IDSImportRecordCallback& emit, std::string&) {
            auto add = [&emit](const char* glyph, const char* expression) {
                IDSImportRecord record;
                record.line       = 1;
                record.idsIndex   = 1;
                record.glyphs     = {glyph};
                record.expression = expression;
                record.ids        = expression;
                return emit(record);
            };

            return add(u8"\uE130", u8"\u2FF0\u2E84\u4E00") &&
                add(u8"\uE131", u8"\u2FF0\u31C8n\u4E00") &&
                add(u8"\uE132", u8"\u2FF0\u4E59\u4E00") &&
                add(u8"\U00020628", u8"#(-丿⺄)") &&
                add(u8"\u2E84", "#(HNg)") &&
                add(u8"\u31C8n", "#(HNg)");
        };
        if(cjkSymbolDatabase.ImportDB(reader) != 0)
            return Fail("The CJK symbol fallback fixture could not be imported.");

        if(!ExpectMatch(cjkSymbolDatabase, u8"\u2FF0\u31E4\u4E00", u8"\uE130") ||
            !ExpectMatch(cjkSymbolDatabase, u8"<search=\u31E4>", u8"\uE130") ||
            !ExpectMatch(cjkSymbolDatabase, u8"<search=\u2E84>", u8"\uE130") ||
            !ExpectMatch(cjkSymbolDatabase, u8"<search=\u2E84>", u8"\uE131") ||
            !ExpectMatch(cjkSymbolDatabase, u8"<search=\u31E0>", u8"\uE132") ||
            !ExpectMatch(cjkSymbolDatabase, u8"<search=\u2E84>", u8"\U00020628") ||
            !ExpectMatch(cjkSymbolDatabase, u8"<search=\u31E4>", u8"\U00020628") ||
            !ExpectMatch(cjkSymbolDatabase, u8"<search=丿>", u8"\U00020628"))
            return Fail("U+31E4 did not match its CJK radical fallback U+2E84.");
    }
    std::remove("db/cjk-symbol-fallback.sqlite");

    return 0;
}
