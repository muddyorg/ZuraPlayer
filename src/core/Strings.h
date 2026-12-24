#pragma once

#include <string>

// Localisation for every user-facing string.
//
// Layout (one file per language, so translators never touch code):
//   Strings.zh.def   master: defines the Str enum and the zh text
//   Strings.en.def    English
//   Strings.ja.def    Japanese
// Adding a language = drop a new Strings.<lang>.def with the same ids in the
// same order, then add one row to kLanguages in Strings.cpp; the count/order
// assertions catch any mismatch at compile time.
enum class Str : int {
#define ZURA_STR(name, text) name,
#include "Strings.zh.def"
#undef ZURA_STR
    Count
};

// Translatable text for `id` in the current language.
const wchar_t* tr(Str id);

// ---------------------------------------------------------------- registry --
// "auto" follows the OS UI language; it is not a translation.
const wchar_t* languageTagAuto();
int languageCount();
const wchar_t* languageTagAt(int index);   // "zh-CN" / "en-US" / "ja-JP"
const wchar_t* languageNameAt(int index);  // native name, untranslated

void setLanguageByTag(const std::wstring& tag);
bool isValidLanguageTag(const std::wstring& tag);

// Resolved language (never "auto"); index is always in [0, languageCount()).
const std::wstring& currentLanguageTag();
int currentLanguageIndex();

// Lead UI font for the current language.
const wchar_t* uiFontFamily();

// Platform-appropriate hardware decoder option text (D3D11VA on Windows,
// VAAPI on Linux). `verbose` includes the "Decoder:" prefix.
const wchar_t* hardwareDecoderLabel(bool verbose);