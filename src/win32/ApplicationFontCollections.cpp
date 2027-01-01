#include "ApplicationFontCollections.h"

namespace cellui::win32 {

void ApplicationFontCollections::load(IDWriteFactory & factory) {
  fonts_.clear();
  if (applicationFonts().empty()) return;
  Com<IDWriteFactory3> newer;
  if (FAILED(factory.QueryInterface(__uuidof(IDWriteFactory3), reinterpret_cast<void **>(newer.put())))) return;
  for (const ApplicationFont & file : applicationFonts()) {
    Loaded loaded;
    loaded.characters = file.characters;
    Com<IDWriteFontFaceReference> face;
    Com<IDWriteFontSetBuilder> builder;
    Com<IDWriteFontSet> set;
    if (FAILED(newer->CreateFontFaceReference(widen(file.path).c_str(), nullptr, 0, DWRITE_FONT_SIMULATIONS_NONE, face.put())) ||
        FAILED(newer->CreateFontSetBuilder(builder.put())) || FAILED(builder->AddFontFaceReference(face.get())) ||
        FAILED(builder->CreateFontSet(set.put())) || FAILED(newer->CreateFontCollectionFromFontSet(set.get(), loaded.collection.put())))
      continue;
    IDWriteFontCollection & collection = *loaded.collection.get();
    Com<IDWriteFontFamily> family;
    Com<IDWriteLocalizedStrings> names;
    if (collection.GetFontFamilyCount() == 0 || FAILED(collection.GetFontFamily(0, family.put())) || FAILED(family->GetFamilyNames(names.put())) ||
        FAILED(family->GetFont(0, loaded.font.put())))
      continue;
    UINT32 length = 0;
    if (FAILED(names->GetStringLength(0, &length))) continue;
    loaded.family.resize(length + 1);
    if (FAILED(names->GetString(0, loaded.family.data(), length + 1))) continue;
    loaded.family.resize(length);
    fonts_.push_back(std::move(loaded));
  }
}

bool ApplicationFontCollections::apply(IDWriteTextLayout & layout, const std::wstring & text) const {
  bool any = false;
  for (size_t at = 0; !fonts_.empty() && at < text.size();) {
    uint32_t cp = static_cast<uint16_t>(text[at]);
    UINT32 units = 1;
    if (cp >= 0xD800 && cp < 0xDC00 && at + 1 < text.size()) {
      cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<uint16_t>(text[at + 1]) - 0xDC00u);
      units = 2;
    }
    // The later of two fonts that claim a character wins.
    for (size_t i = fonts_.size(); i-- > 0;) {
      const Loaded & font = fonts_[i];
      BOOL has = FALSE;
      bool claimed = false;
      for (const CodepointRange & range : font.characters) claimed = claimed || (cp >= range.first && cp <= range.last);
      if (!claimed || FAILED(font.font->HasCharacter(cp, &has)) || !has) continue;
      const DWRITE_TEXT_RANGE here{ static_cast<UINT32>(at), units };
      layout.SetFontCollection(font.collection.get(), here);
      layout.SetFontFamilyName(font.family.c_str(), here);
      any = true;
      break;
    }
    at += units;
  }
  return any;
}

}  // namespace cellui::win32
