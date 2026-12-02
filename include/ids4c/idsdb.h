#ifndef _IDSDB_H
#define _IDSDB_H

#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <optional>
#include <stack>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "utf8.h"

#include "ids4c/ids4c.h"

/**
 * @file idsdb.h
 * @brief IDS 数据库导入、查询、筛选和结果详情接口。
 *
 * API 分层：稳定 API 是生命周期、配置、导入、查询和结果值类型；
 * C++ 扩展 API 是自定义读取器、缓存重建和进度回调；private 成员不属于 API。
 * IDSdatabase 不承诺同一实例上的并发修改或并发查询，上层应使用外部同步。
 */
typedef enum { IDSDB_DEFAULT, IDSDB_YIBAI } IDSdbFormat;

enum class IDSNormalizeEquivalence { Strict, IgnoreUnique, IgnoreSuffix, IgnoreIVS };
enum class IDSUnresolvedOperation { Keep, Drop };

struct IDSNormalizeOptions {
    IDSNormalizeEquivalence equivalence = IDSNormalizeEquivalence::Strict;
    bool findRoot = false;
    bool outputHVExtracted = false;
    size_t maxResults = 1;
    IDSUnresolvedOperation unresolvedOperation = IDSUnresolvedOperation::Keep;
};

struct IDSNormalizeResult {
    IDSOwnerList candidates;
    // false 表示内部组合上限阻止了穷尽；maxResults 仅限制最终返回数量。
    bool complete = true;
};

// 完整重新导入可跳过加载将被覆盖的旧库；私有库导入仍须加载现有库。
enum class IDSdbOpenMode { LoadExisting, StartEmpty };

typedef enum {
    IDS_RESULT_ALL,
    IDS_RESULT_IGNORE_LC_SUFFIX,
    // Strict locale filtering; all IVS variants of a base code point share one result.
    IDS_RESULT_IGNORE_OTHER_LOCALES_BASE_ONLY,
    // Strict locale filtering; different variation selectors are independent results.
    IDS_RESULT_IGNORE_OTHER_LOCALES_KEEP_IVS,
} IDSresultFilter;

// 解析地区后缀回退顺序；'>' 表示下一级，'=' 表示同级，例如 C=G>.=H；"." 表示无后缀。
// 顺序由上层程序提供，不在数据库或库内部写死。
bool ParseLocaleSuffixFallbackOrder(const std::string& value, std::vector<std::string>& order);

// IWDS 汉字统合的严格程度；目前只实现 SourceCodeSeparation。
typedef enum {
    IWDS_UNIFICATION_NONE,
    IWDS_UNIFICATION_SOURCE_CODE_SEPARATION,
    IWDS_UNIFICATION_LV1,
    IWDS_UNIFICATION_LV2,
    IWDS_UNIFICATION_LEVEL_COUNT,
} IWDSUnificationLevel;

const char* IWDSUnificationLevelName(IWDSUnificationLevel level);
bool        ParseIWDSUnificationLevel(const std::string& value, IWDSUnificationLevel& level);

typedef enum {
    IDS_PREPROCESS_NONE,
    IDS_PREPROCESS_CJK_SYMBOL_FALLBACK,
    IDS_PREPROCESS_SAME_IDS,
    IDS_PREPROCESS_HV_EXTRACT,
    IDS_PREPROCESS_YIBAI_COMPATIBILITY,
    IDS_PREPROCESS_IWDS_SOURCE_CODE_SEPARATION,
    IDS_PREPROCESS_IWDS_LV1_COMPONENT,
    IDS_PREPROCESS_IWDS_LV2_COMPONENT,
    // Derived cache that ignores lowercase stroke suffixes when composing components.
    IDS_PREPROCESS_STROKE_NEUTRAL_COMPOSITION,
} IDSPreprocessRule;

const char* IDSPreprocessRuleName(IDSPreprocessRule rule);

typedef enum {
    IDS_MATCH_KIND_EXACT_IDS,
    IDS_MATCH_KIND_STRUCTURAL_IDS,
    IDS_MATCH_KIND_COMPONENT_SEARCH,
    IDS_MATCH_KIND_SAME_IDS,
    IDS_MATCH_KIND_EXCEPT_CONDITION,
    IDS_MATCH_KIND_MATCHED,
} IDSMatchKind;

const char* IDSMatchKindName(IDSMatchKind kind);

typedef enum {
    IDS_MATCH_SOURCE_NONE,
    IDS_MATCH_SOURCE_RAW_IDS,
    IDS_MATCH_SOURCE_HV_CACHE,
    IDS_MATCH_SOURCE_STROKE_NEUTRAL_CACHE,
} IDSMatchSource;

const char* IDSMatchSourceName(IDSMatchSource source);

typedef enum {
    IDS_GLYPH_DOMAIN_ALL,
    IDS_GLYPH_DOMAIN_UNICODE,
    IDS_GLYPH_DOMAIN_PRIVATE,
    IDS_GLYPH_DOMAIN_ABSTRACT,
} IDSglyphDomain;

typedef enum {
    IDS_UNICODE_BLOCK_ALL,
    IDS_UNICODE_BLOCK_CJK,
    IDS_UNICODE_BLOCK_CJK_BASIC,
    IDS_UNICODE_BLOCK_CJK_EXT_A,
    IDS_UNICODE_BLOCK_CJK_EXT_B,
    IDS_UNICODE_BLOCK_CJK_EXT_C,
    IDS_UNICODE_BLOCK_CJK_EXT_D,
    IDS_UNICODE_BLOCK_CJK_EXT_E,
    IDS_UNICODE_BLOCK_CJK_EXT_F,
    IDS_UNICODE_BLOCK_CJK_EXT_G,
    IDS_UNICODE_BLOCK_CJK_EXT_H,
    IDS_UNICODE_BLOCK_CJK_EXT_I,
    IDS_UNICODE_BLOCK_CJK_EXT_J,
    IDS_UNICODE_BLOCK_CJK_COMPATIBILITY,
    IDS_UNICODE_BLOCK_CJK_RADICALS,
    IDS_UNICODE_BLOCK_CJK_STROKES,
    IDS_UNICODE_BLOCK_PRIVATE_BMP,
    IDS_UNICODE_BLOCK_PRIVATE_PLANE15,
    IDS_UNICODE_BLOCK_PRIVATE_PLANE16,
    IDS_UNICODE_BLOCK_ABSTRACT,
    IDS_UNICODE_BLOCK_OTHER,
} IDSunicodeBlock;

const char* IDSglyphDomainName(IDSglyphDomain domain);
bool        ParseIDSglyphDomain(const std::string& value, IDSglyphDomain& domain);
const char* IDSunicodeBlockName(IDSunicodeBlock block);
bool        ParseIDSunicodeBlock(const std::string& value, IDSunicodeBlock& block);
bool        ParseIDSunicodeBlocks(const std::string& value, std::vector<IDSunicodeBlock>& blocks);

struct IDSCodepointRange {
    uint32_t first = 0;
    uint32_t last  = 0;
};

struct IDSCustomGlyphRange {
    // 注册名；查询时通过 IDSFilterOptions::customRanges 选择。
    std::string name;
    // 支持一个名称对应多个 Unicode 区间。
    std::vector<IDSCodepointRange> codepointRanges;
    // 精确字形字符串，可包含变体选择器、后缀或抽象字形格式。
    std::vector<std::string> exactGlyphs;
    // 不含大括号的抽象字形名，例如“u-...”。
    std::vector<std::string> abstractGlyphs;
    // 后缀名单，例如“J”“G”“r”；空字符串表示无后缀。
    std::vector<std::string> suffixes;
};

/// 查询结果筛选条件；字段均为值语义，适合直接映射到绑定层。
struct IDSFilterOptions {
    bool                         ignoreOverlayStructure = false;
    IDSresultFilter              resultFilter           = IDS_RESULT_ALL;
    IDSglyphDomain               glyphDomain            = IDS_GLYPH_DOMAIN_ALL;
    std::vector<IDSunicodeBlock> unicodeBlocks;
    std::vector<std::string>     customRanges;
    // 仅在两种严格 locale 筛选模式下生效；未列出的后缀排在已列出的后缀之后。
    // 使用 '>' 表示回退到下一级，使用 '=' 表示同一级，例如 C=G>.=H。
    // 由于历史 API 使用 vector，解析后的同级组以一个字符串保存，如 {"C=G", ".=H"}。
    std::vector<std::string>     localeSuffixFallbackOrder;
};

enum IDSOverlapMatchMode {
    IDS_OVERLAP_MATCH_IGNORE,
    IDS_OVERLAP_MATCH_CONSTRAINED,
};

const char* IDSOverlapMatchModeName(IDSOverlapMatchMode mode);
bool ParseIDSOverlapMatchMode(const std::string& value, IDSOverlapMatchMode& mode);

// 可选的查询诊断；时间为累计微秒，计数在同一次 MatchQuery/MatchDetailed 调用中累加。
// 由调用方持有，查询期间通过 IDSqueryOptions::profile 借用；不启用时不读取时钟。
struct IDSQueryProfile {
    uint64_t preparedViewsLoadUs = 0;
    uint64_t preparedViewsSaveUs = 0;
    size_t preparedViewsLoaded = 0;
    uint64_t preparedViewsBuildUs = 0;
    size_t preparedViewEntries = 0;
    size_t preparedViewIncomplete = 0;
    size_t preparedMatches = 0;
    size_t preparedFallbacks = 0;
    size_t preparedMissingEntries = 0;
    size_t preparedIncompleteFallbacks = 0;
    size_t preparedMissingRaw = 0;
    size_t preparedMissingOrigin = 0;
    size_t preparedMissingSide = 0;
    size_t preparedMissingOther = 0;
    size_t preparedContextSkips = 0;
    size_t fixedGlyphMemoHits = 0;
    size_t fixedGlyphMemoMisses = 0;
    size_t databaseWriteAttempts = 0;
    uint64_t queryPlanBuildUs = 0;
    size_t queryPlanEntries = 0;
    size_t queryPlanViews = 0;
    size_t queryPlanHits = 0;
    size_t queryPlanFallbacks = 0;
    bool verbose = false;
    // 顺序：Structure、Full、Corner、Vertical、ThreeSided、Overlay。
    size_t queryLayoutHits[6] = {};
    size_t queryLayoutFallbacks[6] = {};
    size_t queryPlanNoUseful = 0, queryPlanContext = 0, queryPlanMissing = 0, queryPlanIncomplete = 0;
    std::vector<std::string> preparedProgramDiagnostics;
    size_t componentViewEntries = 0;
    size_t componentViewViews = 0;
    size_t componentViewHits = 0;
    size_t componentViewMisses = 0;
    size_t componentViewFallbacks = 0;
    size_t componentViewRootEntries = 0;
    size_t componentViewRootViews = 0;
    size_t componentViewRootHits = 0;
    uint64_t preprocessingUs = 0;
    uint64_t sameIDSUs = 0;
    uint64_t candidateIndexUs = 0;
    uint64_t candidateScanUs = 0;
    uint64_t resultFilterUs = 0;
    uint64_t detailSyntaxUs = 0;
    uint64_t detailBuildUs = 0;
    size_t equivalentQueries = 0;
    size_t indexAttempts = 0;
    size_t indexedPasses = 0;
    size_t indexedCandidates = 0;
    std::vector<std::string> indexDiagnostics;
    size_t visitedGlyphs = 0;
    size_t evaluatedGlyphs = 0;
    size_t entryMatchAttempts = 0;
    size_t earlyStrokePrunedEntries = 0;
    size_t searchTermPrefilterAttempts = 0;
    size_t searchTermPresenceChecks = 0;
    size_t searchTermPrefilterRejects = 0;
    size_t recursiveSearchCalls = 0;
    size_t recursiveMatchCalls = 0;
    size_t detailedGlyphs = 0;
};

typedef struct {
    IDSFilterOptions filter;
    IDSOverlapMatchMode overlapMatchMode = IDS_OVERLAP_MATCH_IGNORE;
    // 默认允许包围结构近似；开启后只保留精确匹配与等价重排，禁用新旧近似规则。
    bool strictEnclosureMatch = false;
    // 关闭后仍返回匹配详情，但跳过路径递归和 HV 范围追踪。
    bool trackMatchPaths = true;
    // 查询侧结构视图的内存预编译；关闭可与原匹配路径作对照。
    bool precompileQueryPlan = true;
    // 在数据库对象内复用精确部件／表达式的完整 H/V 视图，变更后失效。
    bool cacheComponentViews = true;
    // 为可证明覆盖完整的结构查询预建候选视图，匹配时不再重新推导这些规则。
    bool prepareStructureViews = true;
    // 关闭一级部件倒排，用于与完整扫描比较结果。
    bool useComponentIndex = true;
    // 实验性必要条件预筛，默认关闭；当前仅适用于 none 和多个固定字形。
    bool earlySearchStrokePrune = false;
    // 对照开关：关闭只跳过逐项 presence 预检，最终消费式 IDSsearch 不变。
    bool useSearchPresencePrefilter = true;
    // 同步在查询线程调用；total=0 表示不可量化阶段。回调不得重入数据库。
    std::function<void(const std::string&, size_t, size_t)> progress;
    // 实验性内存视图覆盖诊断；尚不额外排除候选，默认关闭。
    bool useSearchViewIndex = false;
    // 实验性的 search 条件/存在性/失败缓存；收益依查询而异，默认关闭。
    bool cacheSearchStates = false;
    IDSQueryProfile* profile = nullptr;
} IDSqueryOptions;

using StrokeCountSet = std::unordered_set<uint32_t>;

typedef enum {
    IDS_MATCH_PATH_NODE,
    IDS_MATCH_PATH_ALL_TERM,
    IDS_MATCH_PATH_ANY_TERM,
    IDS_MATCH_PATH_RESIDUE,
} IDSMatchPathKind;

/// 单条匹配分支的结构化路径；不依赖展示用字符串格式。
struct IDSMatchPath {
    IDSMatchPathKind kind = IDS_MATCH_PATH_NODE;
    size_t           index = std::numeric_limits<size_t>::max();
    // equivalent_syntax 中参与匹配的表达式下标；max() 表示原始输入。
    size_t queryExpressionIndex = std::numeric_limits<size_t>::max();
    // 查询表达式中的位置；根节点为 /，结构层使用 /，查询选择器使用 .。
    std::string queryPath = "/";
    // 数据库候选表达式中的位置；路径格式与 queryPath 相同。
    std::string path = "/";
};

const char* IDSMatchPathKindName(IDSMatchPathKind kind);

typedef struct {
    Ideograph                  glyph = Ideograph(0);
    std::string                matchedIDS;
    std::string                rawIDS;
    IDSMatchKind               matchKind   = IDS_MATCH_KIND_MATCHED;
    IDSMatchSource             matchSource = IDS_MATCH_SOURCE_NONE;

    // 每个匹配分支只输出结构化路径，避免同时维护字符串路径和解析结果。
    std::vector<IDSMatchPath>      matchPaths;
    std::vector<IDSPreprocessRule> preprocessRules;
} IDSMatchDetail;
typedef struct {
    uint32_t    vs;
    std::string suffix;
} VSandSuffix;


/// IWDS 和 YiBai 模糊匹配配置。
struct IDSFuzzyMatchOptions {
    IWDSUnificationLevel unificationLevel = IWDS_UNIFICATION_NONE;
    // Use the derived cache that treats lowercase stroke suffixes as neutral.
    // Raw and HV definitions remain unchanged.
    bool strokeNeutralComposition = true;
    // 默认尊重原始 IDS 中的 {字} 唯一化标记；关闭后 same-ids 变体可以互认。
    bool excludeNonEquivalentSameIDS = true;
    std::string          defaultRegion; // YiBai 部件 fallback 区域。
    // 可选的 FindIDS 地区后缀回退顺序；为空时保持现有 lv0/传统回退行为。
    // '>' 表示回退到下一级，'=' 表示同一级；无后缀可写作 '.'，例如 C=G>.=H。
    // 解析后的同级组以一个字符串保存，例如 {"C=G", ".=H"}。
    // 直接构造 vector 时，空字符串仍表示单独一级的无后缀。
    std::vector<std::string> localeSuffixFallbackOrder;
};

/// 与具体模糊等级无关的数据库选项。
struct IDSMiscOptions {
    bool enableCache      = true;
    bool symFallback      = true;
    bool suffixRisAltForm = false; // YiBai
};

typedef struct {
    IDSFuzzyMatchOptions fuzzyMatch;
    IDSMiscOptions        misc;
} IDSdbConfig;

typedef struct {
    size_t      line              = 0;
    size_t      idsIndex          = 0; // 1-based IDS expression index within the source line.
    size_t      characterIndex    = 0; // 1-based Unicode code-point position within the IDS expression.
    std::string unexpectedCharacter;
    std::string glyph;
    std::string expression;
    std::string message;
} IDSimportIssue;

typedef struct {
    size_t                      inputLines          = 0;
    size_t                      dataLines           = 0;
    size_t                      sourceExpressions   = 0;
    size_t                      acceptedExpressions = 0;
    size_t                      rejectedExpressions = 0;
    size_t                      queryCacheEntries   = 0;
    size_t                      rebuiltCacheGlyphs  = 0;
    size_t                      cacheTruncations    = 0;
    std::vector<IDSimportIssue> issues;

    bool        HasIssues() const { return !issues.empty(); }
    std::string Summary() const;
} IDSimportReport;

// 外部 IDS 读取器输出的统一记录。ids 为空时使用 expression 作为待解析表达式。
// glyphs 允许一个 IDS 同时归属于多个字形，用于兼容 YiBai 的后缀展开。
typedef struct {
    size_t                   line       = 0;
    size_t                   idsIndex   = 0; // 1-based IDS expression index within the source line.
    std::vector<std::string> glyphs;
    std::string              expression; // 原始表达式，用于错误报告。
    std::string              ids;        // 实际交给 IDS 解析器的表达式。
    bool                     isAlternative = false; // YiBai 第三个 TAB 栏的另类定义。
    // IDS.pdf 7.1 的根部唯一化分隔符，例如 {士}。为空表示没有明确区分。
    // 自定义读取器如果在预处理时保留了该标记，可以直接填写此字段。
    std::string              uniqueSeparator;
} IDSImportRecord;

using IDSImportRecordCallback = std::function<bool(const IDSImportRecord& record)>;
using IDSImportReader         = std::function<bool(
    const IDSImportRecordCallback& emit, std::string& error)>;

// 导入阶段按顺序同步通知；每个阶段不提供百分比进度。
enum class IDSimportStage {
    Reading,
    HVCache,
    StrokeNeutralCache,
    ComponentIndex,
    StrokeCache,
    Saving,
    StructureViews,
    Complete,
};
using IDSImportStageCallback = std::function<void(IDSimportStage)>;
const char* IDSImportStageName(IDSimportStage stage);

/**
 * @brief IDS 数据库的主要公共对象。
 *
 * 稳定绑定入口是构造/销毁、配置、导入、字形读取、MatchQuery、MatchDetailed 和
 * GetEquivalentQueries。数据库对象拥有查询缓存；调用者拥有传入的 IDSOwner。
 */
class IDSdatabase {
private:
    using IDSStorage       = std::unordered_map<Ideograph, IDSOwnerList, Ideograph_Hash>;
    // 与每个字形的原始 IDS 按 ordinal 对齐；空字符串表示该 IDS 没有 7.1 唯一化标记。
    using IDSUniqueSeparatorStorage = std::unordered_map<Ideograph, std::vector<std::string>, Ideograph_Hash>;
    using IdeographSet     = std::unordered_set<Ideograph, Ideograph_Hash>;
    struct StrokeCountRange {
        uint32_t minimum = 0;
        uint32_t maximum = std::numeric_limits<uint32_t>::max();
        bool     bounded = false;
    };
    // <var=...> 默认绑定一个 IDS 节点。在 ▥/▤ 的直接子项中，它也可以绑定
    // 一段同向的连续节点；arrangement 为 UNKNOWN 时表示普通单节点绑定。
    struct VariableBinding {
        IDCtype                  arrangement = IDC_UNKNOWN;
        std::vector<std::string> nodes;
    };
    using VariableBindings = std::unordered_map<std::string, VariableBinding>;
    struct SameIDSHashGroup {
        std::string            expression;
        std::vector<Ideograph> glyphs;
        // 仅记录明确写成 {字} 的字形；同一表达式组中的其他字形仍可能互认。
        IdeographSet           notEquivalentGlyphs;
    };
    using SameIDSHashIndex = std::unordered_map<uint64_t, std::vector<SameIDSHashGroup>>;
    // 一个字形可以有多个原始 IDS；集合之间不做传递合并。
    using SameIDSVariantIndex = std::unordered_map<Ideograph, std::vector<Ideograph>, Ideograph_Hash>;
    using DirectComponentIndex = std::unordered_map<std::string, IdeographSet>;

    // 原始 IDS 是可追溯的 lv0 基线，笔画数也只从这里推导。
    IDSStorage _rawIDSDB;
    // 根部 {字} 不是 IDS 树的部件；单独保存，避免与普通同式表达式自动归并。
    IDSUniqueSeparatorStorage _rawIDSUniqueSeparators;
    // 查询缓存保存每条原始 IDS 的一个或多个 HV 展开候选。
    // Derived cache used only by matching and component search, never by FindIDS/HV extraction.
    IDSStorage _strokeNeutralCompositionDB;
    IDSStorage _idsDB;
    // 原始/HV/笔画中性表达式的一级部件倒排；只用于保守候选筛选。
    std::array<DirectComponentIndex, 3> _directComponentIndex;
    bool _directComponentIndexReady = false;
    // 标记可被增量更新的私有扩展字形，基础 IDS 不可被私有导入覆盖。
    IdeographSet                                              _privateGlyphs;
    // Strict raw-IDS duplicate index. The expression text guards hash collisions.
    SameIDSHashIndex                                          _sameIDSHashIndex;
    // Same expression 的完整反向索引；在关闭唯一化排除时使用。
    SameIDSVariantIndex                                       _sameIDSAllVariantIndex;
    SameIDSVariantIndex                                       _sameIDSVariantIndex;
    std::unordered_map<std::string, std::vector<std::string>> _strokeDB;
    std::unordered_map<std::string, std::string>              _strokeRevDB;
    std::unordered_map<std::string, IDSCustomGlyphRange>        _customGlyphRanges;
    // 字形可能有多条 IDS；缓存必须保留每条可解析 IDS 推得的全部笔画数。
    std::unordered_map<Ideograph, StrokeCountSet, Ideograph_Hash> _strokeCountCache;
    std::unordered_set<Ideograph, Ideograph_Hash>                 _pendingStrokeCountCache;
    using UnifiableGroup           = std::vector<Ideograph>;
    using UnifiableGroups          = std::vector<UnifiableGroup>;
    using UnifiableGroupIndex      = std::unordered_map<Ideograph, size_t, Ideograph_Hash>;
    using UnifiableIDSGroup        = std::vector<std::string>;
    using UnifiableIDSGroups       = std::vector<UnifiableIDSGroup>;
    using UnifiableIDSGroupIndex   = std::unordered_map<std::string, size_t>;
    using UnifiableIDSParsedGroup  = std::vector<IDSOwner>;
    using UnifiableIDSParsedGroups = std::vector<UnifiableIDSParsedGroup>;
    using UnifiableIDSShapeIndex   = std::unordered_map<std::string, std::vector<size_t>>;
    using IWDSSubtreeIndex         = std::unordered_map<std::string, IdeographSet>;
    using IWDSSubtreeKeySet        = std::unordered_set<std::string>;
    // SourceCodeSeparation 主要是字形组；components 还可能包含完整 IDS 表达式。
    std::array<UnifiableGroups, IWDS_UNIFICATION_LEVEL_COUNT>          _unifiableIdeoGroups;
    std::array<UnifiableGroupIndex, IWDS_UNIFICATION_LEVEL_COUNT>      _unifiableIdeoGroupIndex;
    std::array<UnifiableIDSGroups, IWDS_UNIFICATION_LEVEL_COUNT>       _unifiableIDSGroups;
    std::array<UnifiableIDSGroupIndex, IWDS_UNIFICATION_LEVEL_COUNT>   _unifiableIDSGroupIndex;
    std::array<UnifiableIDSParsedGroups, IWDS_UNIFICATION_LEVEL_COUNT> _unifiableIDSParsedGroups;
    std::array<UnifiableIDSShapeIndex, IWDS_UNIFICATION_LEVEL_COUNT>   _unifiableIDSShapeIndex;
    // 按 IWDS 等价关系建立的子树倒排索引。索引只用于缩小候选集，最终结果仍由原匹配器确认。
    std::array<IWDSSubtreeIndex, IWDS_UNIFICATION_LEVEL_COUNT>  _iwdsSubtreeIndex;
    std::array<IWDSSubtreeKeySet, IWDS_UNIFICATION_LEVEL_COUNT> _iwdsSubtreeIndexBuiltKeys;
    std::string                                                 _iwdsSubtreeIndexSignature;
    IDSimportReport                                             _lastImportReport;
    std::string                                                 _lastError;

    std::unordered_set<Ideograph, Ideograph_Hash>                           _cache_BasicIdeo;
    // 仅由原始定义收集：完整部件（含后缀）在指定包围方向实际作为包围部件的实例。
    std::unordered_map<IDCtype, std::unordered_set<std::string>> _cache_EnclosureComponents;
    std::unordered_map<Ideograph, std::vector<VSandSuffix>, Ideograph_Hash> _cache_IdeoSuffixLookup;
    // 精确字形解析结果按 ignoreSuffix / noFallback / 忽略交叠分槽；只借用当前数据库节点。
    mutable std::array<std::unordered_map<Ideograph,std::vector<IDS*>,Ideograph_Hash>,8> _definitionLookupCache;
    mutable size_t _definitionLookupCount = 0;
    mutable bool _definitionLookupValid = false;
    mutable bool _definitionLookupSymFallback = true;
    mutable bool _definitionLookupSuffixR = false;
    mutable std::string _definitionLookupRegion;
    mutable std::vector<std::string> _definitionLookupOrder;
    mutable std::vector<std::vector<std::string>> _definitionLookupGroups;
    size_t _queryReadDepth = 0;

    std::unordered_set<Ideograph, Ideograph_Hash> _iterStack;
    // Query-local bindings for <var=...>. They are cleared for every candidate glyph.
    VariableBindings _variableBindings;
    // Query-local memoization for fixed single-term component searches.
    std::unordered_map<std::string, bool> _searchTermMemo;
    bool _cacheSearchStates = false;
    bool _useSearchPresencePrefilter = true;
    std::unordered_map<std::string, std::shared_ptr<std::vector<IDSOwnerList>>> _searchPlans;
    std::unordered_map<std::string, bool> _searchPresence;
    std::unordered_set<std::string> _searchFailures;
    std::unordered_map<std::string, size_t> _searchTermPrevalence;
    void ClearSearchStateCaches();
    std::string SearchStateKey(IDS* candidate, const IDSOwnerList& terms) const;
    bool MatchSearchTermsUncached(IDS* candidate, const IDSOwnerList& terms);
    struct FixedGlyphKey {
        Ideograph glyph;
        std::string origin;
        size_t query = 0, budget = 0;
        bool alternative = false, derived = false, structural = false;
        bool operator==(const FixedGlyphKey& other) const {
            return glyph == other.glyph && origin == other.origin && query == other.query &&
                budget == other.budget && alternative == other.alternative && derived == other.derived && structural == other.structural;
        }
    };
    struct FixedGlyphKeyHash {
        size_t operator()(const FixedGlyphKey& key) const {
            size_t value = Ideograph_Hash{}(key.glyph);
            const auto append = [&](size_t part) { value ^= part+0x9e3779b9+(value<<6)+(value>>2); };
            append(std::hash<std::string>{}(key.origin));
            append(key.query);
            append(key.budget);
            append(key.alternative);
            append(key.derived);
            append(key.structural);
            return value;
        }
    };
    // 查询编号不复用，避免查询计划淘汰后的指针地址复用污染判定。
    size_t _nextFixedQueryId = 1;
    // 固定结构子式的独立字形判定；第二个值还原原判定留下的展开预算。
    std::unordered_map<FixedGlyphKey,std::pair<bool,size_t>,FixedGlyphKeyHash> _fixedGlyphMatches;
    // 等价查询预处理的临时溯源；按表达式文本索引，不写入 SQLite。
    std::unordered_map<std::string, std::vector<IDSPreprocessRule>> _queryPreprocessRules;
    // 无统合时用于快速判断“候选树的最大笔画数不足以满足查询下界”。
    std::unordered_map<std::string, uint32_t>        _strokeMaximumCache;
    std::unordered_map<std::string, uint32_t>        _searchStrokeMinimumCache;
    std::unordered_map<std::string, StrokeCountRange> _strokeRangeCache;
    // Active only while Match() evaluates a query with overlay filtering enabled.
    bool        _ignoreOverlayStructureForMatch = false;
    bool        _constrainOverlapForMatch = false;
    bool        _strictEnclosureMatchForMatch = false;
    bool        _matchingHVEnclosureView = false;
    bool        _structuralPartMatch = false;
    // 临时交叠视图可逐层组合，但循环定义不能再次进入同一交叠节点。
    std::unordered_set<const Pattern*> _overlayLayoutStack;
    std::unordered_map<const Pattern*, std::string> _overlayLayoutSources;
    std::unordered_set<std::string> _structureLayoutStack;
    size_t _structureLayoutBudget = 0;
    struct QueryPlan;
    std::shared_ptr<QueryPlan> _queryPlan;
    bool _compilingQueryPlan = false;
    bool _queryPlanIncomplete = false;
    struct ComponentViewCache;
    std::shared_ptr<ComponentViewCache> _componentViewCache;
    std::shared_ptr<ComponentViewCache> _retainedComponentViews;
    struct PreparedStructureCache;
    struct PreparedStructureProgram;
    std::shared_ptr<PreparedStructureCache> _preparedStructureCache;
    std::shared_ptr<PreparedStructureProgram> _activePreparedProgram;
    std::unordered_map<const Pattern*,std::shared_ptr<PreparedStructureProgram>> _activePreparedNodes;
    IDS* _activePreparedQuery = nullptr;
    IDSQueryProfile* _activePreparedProfile = nullptr;
    bool _buildingPreparedViews = false;
    bool _preparedViewIncomplete = false;
    IDSdbFormat _format                         = IDSDB_DEFAULT;
    std::string _idsDataSignature;
    std::string _structureViewDataSignature;

    bool LoadSqliteDatabase(const std::string& filename);
    bool SaveSqliteDatabase(const std::string& filename);
    bool UpgradeComponentIndexSqlite(const std::string& filename, bool hasLegacyIndex);
    bool SaveStrokeCountCache(const std::string& filename);
    bool CheckDatabaseWriteAllowed();
    bool LoadUnifiableSqlite(const std::string& filename);
    bool SaveUnifiableSqlite(const std::string& filename);
    void BuildUnificationGroupIndexes();
    void BuildUnificationIDSGroupIndexes();
    void BuildDirectComponentIndex();
    bool FindIndexedSearchCandidates(IDS* query, IdeographSet& candidates, IDSQueryProfile* profile = nullptr,
        bool useViews = false);
    bool FindViewSearchCandidates(IDS* query, IdeographSet& candidates, IDSQueryProfile* profile);
    bool FindRawLiteralSearchCandidates(IDS* query, IdeographSet& candidates);
    size_t EstimateSearchTermPrevalence(IDS* term);
    std::vector<Ideograph> ComponentSearchSeeds(const Ideograph& glyph);

    void           MakeStrokeDB();
    void           MakeStrokeRevDB();
    void           MakeStrokeCountCache();
    StrokeCountSet CalculateStrokeCounts(IDS* ids, std::unordered_set<Ideograph, Ideograph_Hash>& recursionStack);
    StrokeCountSet   GetStrokeCounts(IDS* ids);
    StrokeCountRange GetStrokeRange(IDS* ids);
    uint32_t         GetSearchMatchStrokeMinimum(IDS* ids);
    bool             HasDisjointStrokeRange(IDS* candidate, IDS* query);
    bool             MatchStrokeCount(IDS* ids, SearchParam* query);
    bool           AddRawIDS(Ideograph ideo, IDSOwner ids, std::string uniqueSeparator = "");
    void           BuildSameIDSHashIndex();
    const SameIDSVariantIndex& GetSameIDSVariantIndex() const;
    IDSOwnerList ExpandSameIDSQuery(IDS* ids, size_t maximum = 64);
    void           ResetRuntimeCaches();
    bool           IsHVAmbiguousOrigin(Ideograph glyph) const;
    bool           IsNonEquivalentSameIDS(Ideograph first, Ideograph second) const;
    bool           BuildQueryCacheFromRaw(const IDSImportStageCallback& progress = {});
    void           BuildQueryCacheForGlyphs(const IdeographSet& glyphs, IDSStorage& output);
    void           BuildStrokeNeutralCompositionCacheForGlyphs(const IdeographSet& glyphs, IDSStorage& output);
    void           CollectReferencedIdeographs(IDS* ids, IdeographSet& references) const;
    IdeographSet   FindAffectedCacheGlyphs(const IdeographSet& changedGlyphs) const;
    void           RebuildAffectedQueryCache(
        const IdeographSet& changedGlyphs, const IDSImportStageCallback& progress = {});
    bool           ParseIDSFile(const std::string& filename, IDSdbFormat dbformat, IDSStorage& output,
        IDSUniqueSeparatorStorage& uniqueSeparators);
    bool           ParseIDSReader(const IDSImportReader& reader, IDSStorage& output,
        IDSUniqueSeparatorStorage& uniqueSeparators);
    int            ImportPrivateDBImpl(IDSImportReader reader, IDSdbFormat dbformat, bool replaceExisting,
        const IDSImportStageCallback& progress);
    IDSOwnerList   HVExtractAlternativesInternal(
        IDS* ids, bool firstLayer, bool preserveAmbiguousGlyphs, size_t maximum, bool& truncated);
    // 从当前查询缓存中查找；构建缓存时会临时指向原始 IDS。
    std::vector<IDS*> FindIDS(Ideograph ideo, bool ignoreSuffix = false, bool noFallback = false) const;
    std::vector<IDS*> ResolveIDSUncached(Ideograph ideo, bool ignoreSuffix, bool noFallback) const;
    void ClearDefinitionLookupCache() const;
    bool              HasSuffixVariants(Ideograph ideo);
    bool              MatchesCustomGlyphRange(
        const Ideograph& ideograph, const IDSCustomGlyphRange& range) const;

    bool     IdeoEqual(
        Ideograph ideo1, Ideograph ideo2, bool cpOnly, bool strictStrokeSuffix = true);
    bool     MatchIWDSUnificationPattern(IDS* candidate, IDS* pattern, bool querySide);
    uint32_t CJKsymFallback(uint32_t cp) const;
    bool     IsSingleStrokeIdeograph(const Ideograph& ideograph);
    // <search=单笔画> 可以命中 #(...) 中作为独立 token 出现的笔画字形。
    bool     MatchSingleStrokeToken(const Stroke_Data& token, const Ideograph& query);
    std::unordered_map<Ideograph,std::unordered_set<std::string>,Ideograph_Hash> _singleStrokeSignatures;
    std::unordered_map<Ideograph,std::vector<Ideograph>,Ideograph_Hash> _singleStrokeAliases;
    void ClearSingleStrokeCaches();
    std::unordered_set<std::string> SingleStrokeSignatures(const Ideograph& glyph);
    std::unordered_set<std::string> StrokeSignatures(Stroke* stroke);
    std::vector<Ideograph> SingleStrokeAliases(const Ideograph& glyph);
    bool     MatchSingleStrokeSearchTerm(Stroke* stroke, const Ideograph& query);
    bool     ContainsOverlay(IDS* ids) const;
    void     AppendSameIDSMatches(IDS* ids, const IDSqueryOptions& options, std::vector<Ideograph>& output);
    bool     ShouldIncludeResult(Ideograph ideograph, const IDSqueryOptions& options) const;
    void     ApplyResultFilter(std::vector<Ideograph>& result, const IDSqueryOptions& options) const;

    bool IDSarrayMatch(const std::vector<IDS*>& s, const std::vector<IDS*>& p, IDCtype arrangement,
        size_t sIdx = 0, size_t pIdx = 0, const std::vector<HVOriginRange>* sourceOrigins = nullptr);
    bool IDSmatch(IDS* idsInDB, IDS* ids, bool surroundEqual = true);
    bool MatchIDSUnscoped(IDS* idsInDB, IDS* ids, bool surroundEqual = true);
    bool MatchVariable(IDS* idsInDB, IDSVariable* variable);
    bool MatchVariableRange(const std::vector<IDS*>& candidates, IDSVariable* variable, IDCtype arrangement);
    bool VariableBindingEquivalent(const VariableBinding& binding, IDS* candidate);
    bool VariableBindingEquivalent(
        const VariableBinding& binding, const std::vector<IDS*>& candidates, IDCtype arrangement);
    bool VariableEquivalent(IDS* bound, IDS* candidate);
    bool MatchesSameIDS(IDS* idsInDB, Ideograph query, bool ignoreSuffix = false);
    bool MatchSearchExpression(IDS* idsInDB, SearchExpression* search);
    bool MatchAnyExpression(IDS* idsInDB, SearchExpression* search);
    bool MatchExceptTerms(IDS* idsInDB, const IDSOwnerList& terms);
    bool MatchSearchTermsWithAny(IDS* idsInDB, const IDSOwnerList& terms);
    bool MatchSearchTerms(IDS* idsInDB, const IDSOwnerList& terms);
    bool CanMatchIWDSShape(IDS* idsInDB, IDS* term) const;
    bool MatchSearchTermCached(IDS* idsInDB, IDS* term);
    bool HasMatchingHVOrigin(const Pattern* candidate, const Ideograph& query) const;
    bool HasForeignHVOrigin(const Pattern* candidate, const Ideograph& query) const;
    bool MatchIdeograph(IDS* idsInDB, IDS* ids);
    bool MatchStroke(IDS* idsInDB, IDS* ids);
    bool MatchPattern(IDS* idsInDB, IDS* ids, bool surroundEqual);
    bool MatchPatternPair(Pattern* pidsInDB, Pattern* pids, bool surroundEqual);
    bool MatchReassociatedEnclosure(Pattern* pidsInDB, Pattern* pids,
        std::vector<IDSMatchPath>* paths = nullptr, const std::string& candidatePath = "root",
        const std::string& queryPath = "root");
    bool MatchInternalEnclosureReassociation(Pattern* pidsInDB, Pattern* pids,
        std::vector<IDSMatchPath>* paths = nullptr, const std::string& candidatePath = "root",
        const std::string& queryPath = "root");
    bool IsEnclosureBoundaryStroke(IDS* ids) const;
    IDSOwner UnwrapOwnEnclosureOrigin(IDS* wrapper, Pattern* inner, IDCtype axis) const;
    // 全包围逆推优先选择重复／例外外框的三段视图，否则才考虑单笔画外提。
    bool IsFullEnclosureBridge(IDS* wrapper, IDS* a, IDS* b, IDCtype axis) const;
    bool HasEnclosureUnitCode(IDS* unit, uint32_t codepoint) const;
    bool IsRepeatEnclosureFrame(IDS* unit) const;
    struct EnclosurePathMapping {
        std::string from;
        std::vector<std::string> to;
    };
    using EnclosureViewVisitor = std::function<bool(Pattern*, const std::vector<EnclosurePathMapping>&)>;
    enum class QueryLayoutKind { Structure, Full, Corner, Vertical, ThreeSided, Overlay };
    struct ComponentView {
        IDSOwner tree;
        std::vector<EnclosurePathMapping> mapping;
        std::vector<std::string> structureContext;
        std::vector<std::string> overlayContext;
        size_t costBeforeEmit = 0;
        bool replayable = true;
    };
    struct ComponentViewScope {
        IDSdatabase& database;
        std::shared_ptr<ComponentViewCache> previous;
        ComponentViewScope(IDSdatabase& database, const IDSqueryOptions& options);
        ~ComponentViewScope();
    };
    struct PreparedStructureScope {
        IDSdatabase& database;
        IDS* previousQuery;
        IDSQueryProfile* previousProfile;
        std::shared_ptr<PreparedStructureProgram> previousProgram;
        std::unordered_map<const Pattern*,std::shared_ptr<PreparedStructureProgram>> previousNodes;
        PreparedStructureScope(IDSdatabase& database, IDS* query, const IDSqueryOptions& options);
        ~PreparedStructureScope();
    };
    void BuildPreparedStructureAxis(IDCtype axis, IDSQueryProfile* profile,
        const std::function<void(int)>& progress = {});
    std::shared_ptr<PreparedStructureProgram> CompilePreparedStructureQuery(IDS* query);
    bool MatchSharedStructureQueries(const IDSOwnerList& alternatives, const IDSqueryOptions& options,
        std::vector<Ideograph>& matches);
    bool MatchPreparedStructure(Pattern* candidate, Pattern* query, bool& handled);
    bool CanMemoizeFixedGlyphMatch() const;
    std::optional<FixedGlyphKey> FixedGlyphMatchKey(IDS* candidate,IDS* query) const;
    size_t ComponentViewEpoch() const;
    void DiscardPreparationScratchViews();
    std::string StructureViewCacheSignature(const IDSqueryOptions& options);
    bool LoadStructureViewCache(const std::string& signature, IDSQueryProfile* profile);
    bool SaveStructureViewCache(const std::string& signature, IDSQueryProfile* profile);
    std::vector<ComponentView> CollectComponentViews(IDS* node, IDCtype axis, bool inverse,
        const std::string& sourcePath, QueryLayoutKind kind = QueryLayoutKind::Structure,
        bool* complete = nullptr);
    bool VisitComponentLayouts(QueryLayoutKind kind, Pattern* node, IDCtype axis, bool inverse,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    bool GenerateComponentLayouts(QueryLayoutKind kind, IDS* node, IDCtype axis, bool inverse,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    IDS* ResolveComponentViewPath(IDS* node, const std::string& path) const;
    void NoteComponentViewNode(const std::string& key);
    void InvalidateComponentViewRecording();
    void ClearComponentViewCache();
    void PrepareComponentViews(IDS* query);
    bool HasCachedAtomicComponent(IDS* node, IDCtype axis, bool inverse) const;
    std::string ComponentViewKey(IDS* node, IDCtype axis, bool inverse) const;
    struct QueryPlanScope {
        IDSdatabase& database;
        std::shared_ptr<QueryPlan> previous;
        QueryPlanScope(IDSdatabase& database, bool enabled);
        ~QueryPlanScope();
    };
    void PrepareQueryPlan(IDS* query, const IDSqueryOptions& options);
    bool VisitQueryLayouts(QueryLayoutKind kind, Pattern* query, IDCtype axis,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    bool GenerateQueryLayouts(QueryLayoutKind kind, Pattern* query, IDCtype axis,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    std::string QueryLayoutKey(QueryLayoutKind kind, Pattern* query, IDCtype axis) const;
    // 定向、有限的多层视图组合；路径在每次组合后还原到原始定义。
    bool VisitStructureLayouts(IDS* node, IDCtype axis, bool inverse,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    bool RemapStructurePath(const std::string& path, const std::vector<EnclosurePathMapping>& mapping,
        std::vector<std::string>& targets) const;
    bool ComposeStructureMappings(std::vector<EnclosurePathMapping>& mapping,
        const std::vector<EnclosurePathMapping>& source) const;
    bool MatchStructureLayouts(Pattern* candidate, Pattern* query, std::vector<IDSMatchPath>* paths = nullptr,
        const std::string& candidatePath = "root", const std::string& queryPath = "root");
    // 三边包围的跨轴拆分共用于直接匹配和父层 HV 视图组合。
    bool VisitThreeSidedEnclosureLayouts(Pattern* enclosure, IDCtype axis, bool inverse,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    // 交叠的上下视图仅用于模糊布局；严格矩阵模式保留原始 ⿻ 关系。
    bool VisitOverlayLayouts(Pattern* overlay, const std::string& sourcePath,
        const EnclosureViewVisitor& visitor, IDS* wrapperIdentity = nullptr);
    bool MatchOverlayLayout(Pattern* candidate, Pattern* query,
        std::vector<IDSMatchPath>* paths = nullptr, const std::string& candidatePath = "root",
        const std::string& queryPath = "root");
    bool MatchOverlayQueryRange(const std::vector<IDS*>& candidates, const std::vector<IDS*>& query,
        IDCtype arrangement, size_t candidateIndex, size_t queryIndex, const std::vector<HVOriginRange>* origins);
    bool VisitVerticalEnclosureLayouts(Pattern* enclosure, bool inverse,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    bool MatchVerticalEnclosureLayout(Pattern* candidate, Pattern* query,
        std::vector<IDSMatchPath>* paths = nullptr, const std::string& candidatePath = "root",
        const std::string& queryPath = "root");
    bool MatchVerticalEnclosurePromotion(Pattern* candidate, Pattern* query,
        std::vector<IDSMatchPath>* paths, const std::string& candidatePath, const std::string& queryPath);
    bool VisitCornerEnclosureLayouts(Pattern* enclosure, IDCtype axis, bool inverse,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    bool MatchCornerEnclosureLayout(Pattern* candidate, Pattern* query,
        std::vector<IDSMatchPath>* paths = nullptr, const std::string& candidatePath = "root",
        const std::string& queryPath = "root");
    bool VisitFullEnclosureLayouts(Pattern* enclosure, IDCtype axis, bool inverse,
        const std::string& sourcePath, const EnclosureViewVisitor& visitor);
    void TraceEnclosureView(Pattern* actual, Pattern* wanted, const std::vector<EnclosurePathMapping>& mapping,
        bool candidateView, const std::string& candidatePath, const std::string& queryPath,
        std::vector<IDSMatchPath>& paths);
    bool MatchHVEnclosureViews(Pattern* candidate, Pattern* query,
        std::vector<IDSMatchPath>* paths = nullptr, const std::string& candidatePath = "root",
        const std::string& queryPath = "root");
    bool MatchFullEnclosureLayout(Pattern* candidate, Pattern* query,
        std::vector<IDSMatchPath>* paths = nullptr, const std::string& candidatePath = "root",
        const std::string& queryPath = "root");
    bool MatchThreeSidedEnclosureLayout(Pattern* candidate, Pattern* query,
        std::vector<IDSMatchPath>* paths = nullptr, const std::string& candidatePath = "root",
        const std::string& queryPath = "root");
    bool ContainsQueryOnlyOperator(IDS* ids);
    IDSOwnerList              BuildReplaceQueries(Pattern* replaceQuery);
    IDSOwnerList              BuildSubtractQueries(Pattern* subtractQuery);
    IDSOwnerList              ExpandQueryOnlyTerm(IDS* term);
    std::vector<IDSOwnerList> ExpandQueryOnlyTerms(const IDSOwnerList& terms);
    IDSOwner                   PreprocessReplaceSubtractQuery(IDS* ids, size_t maximum);
    IDSOwnerList              ExpandIWDSQuery(IDS* ids, size_t maximum = 64);
    IDSOwnerList              BuildEquivalentQueryOwners(IDS* ids, size_t maximum = 64);
    std::vector<Ideograph> MatchSingleExpression(
        IDS* ids, const IDSqueryOptions& options, std::function<void(int)> progressCallback);
    IDSOwnerList              BuildComponentVariants(Ideograph component);
    IDSOwner ReplaceComponent(IDS* ids, const Ideograph& sourceComponent, const IDSOwnerList& componentVariants,
        IDS* replacement, bool& replaced);
    IDSOwner ReplaceArrangementComponents(Pattern* pattern, const Ideograph& sourceComponent,
        const IDSOwnerList& componentVariants, IDS* replacement, bool& replaced);
    // 处理“⿰首部件⬚”与“⿺包围部件任意”的受限首部件展开匹配。
    bool   MatchEnclosingComponentExpansion(Pattern* pidsInDB, Pattern* pids);
    bool   MatchNormalizedPatterns(Pattern* pidsInDB, Pattern* pids);
    bool   IDSsurroundMatch(Pattern* pidsInDB, Pattern* pids);
    size_t IDSsubarray(const std::vector<IDS*>& s, const std::vector<IDS*>& ideo);
    bool   HasImpossibleStrokeLowerBound(IDS* remain, const std::vector<IDS*>& terms);
    bool   IDSsearch(IDS* idsInDB, std::vector<IDS*>& terms, IDSOwner* newRemain = nullptr);
    bool   FindMatchPath(IDS* candidate, IDS* query, const std::string& path, const std::string& queryPath,
        std::vector<IDSMatchPath>& result,
        const std::vector<std::string>* usedPaths = nullptr);
    bool   BuildMatchDetailForGlyph(
        Ideograph glyph, IDS* query, const IDSqueryOptions& options,
        const IDSOwnerList& alternatives, const std::unordered_map<std::string, size_t>& equivalentIndexes,
        IDSMatchDetail& detail);
    void   BuildHVMatchPaths(IDS* query, IDS* matched, const std::string& queryPath, const std::string& matchedPath,
        std::vector<IDSMatchPath>& paths);
    void   RecordQueryPreprocessRule(const std::string& expression, IDSPreprocessRule rule);
    void   MergeQueryPreprocessRules(const std::string& target, const std::string& source);
    void   MergeQueryPreprocessRulesTree(const std::string& target, IDS* source);
    void   CollectQueryPreprocessRulesTree(IDS* source, std::vector<IDSPreprocessRule>& rules) const;

public:
    // 兼容现有 C++ 调用；binding 建议将这两个字段包装为整体属性。
    std::string name;
    IDSdbConfig config;

    IDSdatabase(std::string name);
    IDSdatabase(std::string name, IDSdbOpenMode mode);
    ~IDSdatabase();

    // [稳定 API：筛选配置]
    // 注册供结果筛选使用的自定义字形范围；同名注册会替换旧定义。
    bool RegisterGlyphRange(const IDSCustomGlyphRange& range);
    bool RegisterUnicodeRange(const std::string& name, uint32_t first, uint32_t last);
    bool UnregisterGlyphRange(const std::string& name);
    std::vector<IDSCustomGlyphRange> GetGlyphRanges() const;

    // [C++ 扩展 API：缓存维护]
    void MakeCache();

    // [稳定 API：数据库导入]
    int ImportDB(std::string filename, IDSdbFormat dbformat = IDSDB_DEFAULT,
        IDSImportStageCallback progress = {});
    // 第三方可通过读取器导入任意格式；读取器只负责产生统一 IDSimportRecord。
    int ImportDB(IDSImportReader reader, IDSdbFormat dbformat = IDSDB_DEFAULT,
        IDSImportStageCallback progress = {});
    // 增量导入私有扩展字形；输入存在任一无效 IDS 时不修改数据库。
    int ImportPrivateDB(std::string filename, IDSdbFormat dbformat = IDSDB_DEFAULT,
        IDSImportStageCallback progress = {});
    int ImportPrivateDB(IDSImportReader reader, IDSdbFormat dbformat = IDSDB_DEFAULT,
        IDSImportStageCallback progress = {});
    // 以通过校验的文件替换数据库中全部既有私有扩展字形。
    int ReimportPrivateDB(std::string filename, IDSdbFormat dbformat = IDSDB_DEFAULT,
        IDSImportStageCallback progress = {});
    int ReimportPrivateDB(IDSImportReader reader, IDSdbFormat dbformat = IDSDB_DEFAULT,
        IDSImportStageCallback progress = {});

    // [稳定 API：导入状态]
    const IDSimportReport& GetLastImportReport() const { return _lastImportReport; }
    const std::string&     GetLastError() const { return _lastError; }
    // 根据原始 IDS 重新生成 HV 查询候选；调用者可随后保存数据库。
    bool RebuildQueryCache();
    /// 从当前原始定义重建并保存本 IDS 库的派生缓存；不重新读取源文件或 IWDS XML。
    bool RebuildAllCaches(const IDSqueryOptions& options = IDSqueryOptions(), IDSImportStageCallback progress = {});
    // [C++ 扩展 API：内存视图预构建] 不修改 SQLite；配置或数据库变更后失效。
    void PrepareComponentViewCache(const IDSqueryOptions& options = IDSqueryOptions(),
        std::function<void(int)> progress = {});
    /// 在查询之外加载或构建候选视图并持久化到本库 SQLite；只读库写失败时仍保留可用内存缓存。
    bool PreparePersistentComponentViewCache(const IDSqueryOptions& options = IDSqueryOptions(),
        std::function<void(int)> progress = {});
    /// 按等效查询计划判断是否需要候选视图；普通查询不因此加载整个磁盘缓存。
    bool PreparePersistentComponentViewCache(IDS* query, const IDSqueryOptions& options = IDSqueryOptions(),
        std::function<void(int)> progress = {});

    // [C++ 扩展 API：外部数据导入]
    // 从 IWDS XML 提取 SourceCodeSeparation 关系并保存到 db/unifiable.sqlite。
    bool ImportIWDSXml(std::string filename);

    // [稳定 API：字形与 IDS 读取]
    IDSOwnerList           GetRawIDSOwned(Ideograph ideo, bool ignoreSuffix = false, bool noFallback = false);
    IDSOwnerList           GetIDSOwned(Ideograph ideo, bool ignoreSuffix = false, bool noFallback = false);
    std::vector<IDS*>      GetIDS(Ideograph ideo, bool ignoreSuffix = false, bool noFallback = false);
    std::vector<Ideograph> GetChar(IDS* ids);
    std::vector<Ideograph> GetContainingCharacters(
        Ideograph ideo, const IDSqueryOptions& options = IDSqueryOptions());
    std::vector<Ideograph> GetSameIDSCharacters(Ideograph ideo) const;

    // [稳定 API：IDS/笔画工具]
    Stroke StrokeSimplify(Stroke stroke);
    /// 按精确定义合并子树和连续 HV 区间；包含另类定义，不采用查询近似规则。
    IDSNormalizeResult NormalizeIDS(IDS* ids, const IDSNormalizeOptions& options = {});
    // HV 展开并非总是唯一：返回全部去重后的候选；maximum 防止组合展开失控。
    IDSOwnerList             HVExtractOwned(IDS* ids, bool firstLayer = true, bool preserveAmbiguousGlyphs = false,
        size_t maximum = 64, bool* truncated = nullptr);
    // [稳定 API：查询与结果]
    /// 展开查询等效式后合并结果，并在合并后执行地区筛选。
    std::vector<Ideograph>   MatchQuery(IDS* ids, const IDSqueryOptions& options = IDSqueryOptions());
    std::vector<IDSMatchDetail> MatchDetailed(
        IDS* ids, const IDSqueryOptions& options = IDSqueryOptions());
    std::vector<std::string> GetEquivalentQueries(IDS* ids);
    // [兼容 API：旧版 Match/Search 调用]
    // Match 直接匹配单个表达式（仍处理替换和减法），不执行 MatchQuery 的等效式展开。
    std::vector<Ideograph>   Match(IDS* ids, std::function<void(int)> progressCallback = nullptr);
    std::vector<Ideograph>   Match(
        IDS* ids, const IDSqueryOptions& options, std::function<void(int)> progressCallback = nullptr);
    std::vector<Ideograph> Search(std::vector<Ideograph> ideo);
    std::vector<Ideograph> Search(const IDSOwnerList& terms);
    std::vector<Ideograph> IdeoSearchByCodepoint(Ideograph ideo);

    bool isEmpty();
};

#endif
