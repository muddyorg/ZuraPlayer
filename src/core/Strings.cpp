#include "Strings.h"

#include <algorithm>
#include <cwctype>
#include <iterator>

#include "platform/Pal.h"

namespace {

struct Line {
    Str id;
    const wchar_t* text;
};

// L"" prefix turns the narrow literal from the .def file into a wide one.
constexpr Line kZh[] = {
#define ZURA_STR(name, text) {Str::name, L"" text},
#include "Strings.zh.def"
#undef ZURA_STR
};

constexpr Line kEn[] = {
#define ZURA_STR(name, text) {Str::name, L"" text},
#include "Strings.en.def"
#undef ZURA_STR
};

constexpr Line kJa[] = {
#define ZURA_STR(name, text) {Str::name, L"" text},
#include "Strings.ja.def"
#undef ZURA_STR
};

// Table position must equal enum value; tr() relies on it for O(1) lookup.
template <size_t N>
constexpr bool ordered(const Line (&table)[N]) {
    for (size_t i = 0; i < N; ++i) {
        if (size_t(table[i].id) != i) return false;
    }
    return true;
}

static_assert(ordered(kZh), "Strings.zh.def rows must stay in enum order");
static_assert(std::size(kEn) == std::size(kZh) && ordered(kEn),
              "Strings.en.def must list the same ids in the same order as Strings.zh.def");
static_assert(std::size(kJa) == std::size(kZh) && ordered(kJa),
              "Strings.ja.def must list the same ids in the same order as Strings.zh.def");
static_assert(std::size(kZh) == size_t(Str::Count), "Strings.zh.def changed without rebuilding the enum");

struct LanguagePack {
    const wchar_t* tag;
    const wchar_t* name;  // native name, shown in the language menu as-is
    const Line* lines;
    size_t count;
};

constexpr LanguagePack kLanguages[] = {
    {L"zh-CN", L"简体中文", kZh, std::size(kZh)},
    {L"en-US", L"English", kEn, std::size(kEn)},
    {L"ja-JP", L"日本語", kJa, std::size(kJa)},
};

constexpr const wchar_t* kAuto = L"auto";

// Chinese is the source language and the fallback for any gap.
constexpr size_t kFallback = 0;

int g_requested = -1;  // -1 means "follow the OS"
int g_resolved = int(kFallback);
std::wstring g_resolvedTag = L"zh-CN";

int indexOfTag(const std::wstring& tag) {
    for (size_t i = 0; i < std::size(kLanguages); ++i) {
        if (tag == kLanguages[i].tag) return int(i);
    }
    return -1;
}

// "zh-CN" / "zh_CN" / "zh_Hant_TW" / "en-US" -> primary subtag, lower-case.
std::wstring primarySubtag(const std::wstring& tag) {
    std::wstring out;
    for (wchar_t c : tag) {
        if (c == L'-' || c == L'_' || c == L'.' || c == L'@') break;
        out.push_back(wchar_t(std::towlower(c)));
    }
    return out;
}

int resolveAuto() {
    const std::wstring system = primarySubtag(pal::uiLanguage());
    for (size_t i = 0; i < std::size(kLanguages); ++i) {
        if (primarySubtag(kLanguages[i].tag) == system) return int(i);
    }
    // No pack for the OS language: fall back to English rather than firing the
    // UI at a reader who does not read the source language.
    const int english = indexOfTag(L"en-US");
    return english >= 0 ? english : int(kFallback);
}

}  // namespace

const wchar_t* languageTagAuto() { return kAuto; }

int languageCount() { return int(std::size(kLanguages)); }

const wchar_t* languageTagAt(int index) {
    if (index < 0 || index >= languageCount()) return kAuto;
    return kLanguages[size_t(index)].tag;
}

const wchar_t* languageNameAt(int index) {
    if (index < 0 || index >= languageCount()) return L"";
    return kLanguages[size_t(index)].name;
}

bool isValidLanguageTag(const std::wstring& tag) {
    if (tag == kAuto) return true;
    return indexOfTag(tag) >= 0;
}

void setLanguageByTag(const std::wstring& tag) {
    if (tag == kAuto) {
        g_requested = -1;
        g_resolved = resolveAuto();
    } else {
        const int index = indexOfTag(tag);
        g_requested = index;
        g_resolved = index >= 0 ? index : resolveAuto();
    }
    g_resolvedTag = languageTagAt(g_resolved);
}

const std::wstring& currentLanguageTag() { return g_resolvedTag; }

int currentLanguageIndex() { return g_resolved; }

const wchar_t* tr(Str id) {
    const size_t index = size_t(id);
    const LanguagePack& pack = kLanguages[size_t(g_resolved)];
    if (index < pack.count) {
        const Line& line = pack.lines[index];
        if (line.text && line.text[0] != L'\0') return line.text;
    }
    if (index < std::size(kZh)) return kZh[index].text;
    return L"";
}

const wchar_t* hardwareDecoderLabel(bool verbose) {
#if defined(_WIN32)
    return tr(verbose ? Str::Decoder_D3D11VAParen : Str::DecoderD3D11VA);
#else
    return tr(verbose ? Str::Decoder_VAAPIParen : Str::Decoder_VAAPI);
#endif
}

const wchar_t* uiFontFamily() {
    // Lead family per language; the platform picks a family that actually
    // exists (Windows: Segoe UI / Microsoft YaHei UI / Yu Gothic UI;
    // Linux: fontconfig-resolved Noto Sans CJK SC/JP).
    static std::wstring cached;
    static std::wstring cachedTag;
    const std::wstring tag = currentLanguageTag();
    if (cached.empty() || tag != cachedTag) {
        cachedTag = tag;
        cached = pal::uiFontFamilyForLanguage(tag);
    }
    return cached.c_str();
}