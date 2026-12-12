// Localization.h
// eiffelbs-ui - identified-string lookup with a deterministic English fallback.
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// Applications hard-code their labels, tooltips and dialog texts as C++
// literals scattered over every panel. Extracting them into a second language
// later then means mining tens of thousands of lines for string literals and
// hoping none of them was a width calculation in disguise. This header is the
// smallest honest mechanism against that: a string ID at each call site, a
// per-locale catalogue the host registers once, and one lookup with a fixed
// fallback chain - current locale, then English, then the ID itself.
//
// The library owns NO strings. The catalogues belong to the host application
// (its words, its locales, its generation step); this header only stores them
// and answers lookups. Nothing here translates anything, picks a language for
// the user, or touches a component: the host decides the locale (persisted
// wherever it persists its other settings), registers its catalogues, and
// calls tr() where a literal used to stand. Formatting/plurals stay at the
// call site - the returned text is a plain const char* the host feeds to
// whatever builder it already uses.
//
// The fallback returning the ID itself is deliberate and is NOT a licence to
// ship missing keys: a wrong-language or blank label hides a catalogue hole,
// while the ID on screen is a loud development failure. Hosts guarantee
// completeness of their fallback locale by construction (a CI gate over the
// referenced IDs), so the last step of the chain never fires in a shipped
// build; it exists so a missing key is visible in development instead of
// silently empty.
//
// Message thread only, like the rest of this library: no locking, because
// every label is built and refreshed on the message thread. Registration
// replaces a locale's whole catalogue, so a host re-registering on editor
// construction (plugin format) never accumulates duplicates.

#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>

namespace ebs
{
namespace l10n
{

/** One identified string: a stable ID ("stems.separate") and its text in one
    locale. Both pointers must outlive the catalogue (string literals and
    generated static tables are the intended sources). */
struct Entry
{
    const char* id;
    const char* text;
};

namespace detail
{
    inline std::map<std::string,
                    std::unordered_map<std::string, const char*>>&
    catalogues()
    {
        static std::map<std::string,
                        std::unordered_map<std::string, const char*>> cats;
        return cats;
    }

    inline std::string& currentLocale()
    {
        static std::string locale { "en" };
        return locale;
    }

    inline const char* lookupIn (const std::string& locale, const char* id)
    {
        const auto& cats = catalogues();
        const auto cat = cats.find (locale);
        if (cat == cats.end())
            return nullptr;
        const auto found = cat->second.find (id);
        return found == cat->second.end() ? nullptr : found->second;
    }
}

/** Register (or REPLACE) one locale's whole catalogue. Other locales are
    untouched. Entries with a null id or text are skipped. */
inline void addCatalog (const char* locale, const Entry* entries,
                        std::size_t count)
{
    if (locale == nullptr || entries == nullptr)
        return;
    std::unordered_map<std::string, const char*> cat;
    cat.reserve (count);
    for (std::size_t i = 0; i < count; ++i)
        if (entries[i].id != nullptr && entries[i].text != nullptr)
            cat[entries[i].id] = entries[i].text;
    detail::catalogues()[locale] = std::move (cat);
}

/** Drop every catalogue and return to the default locale. Mostly for tests
    and for hosts that rebuild their strings module. */
inline void clearCatalogues()
{
    detail::catalogues().clear();
    detail::currentLocale() = "en";
}

/** The locale tr() answers from. A locale with no catalogue (or a sparse
    one) falls back to English per missing key. */
inline void setLocale (const char* newLocale)
{
    detail::currentLocale() = (newLocale != nullptr && *newLocale != '\0')
                                  ? newLocale : "en";
}

inline const char* locale()
{
    return detail::currentLocale().c_str();
}

/** The text for an ID: current locale, then English, then the ID itself
    (see the header contract). A null or empty ID reads as empty. */
inline const char* tr (const char* id)
{
    if (id == nullptr || *id == '\0')
        return "";
    if (const char* text = detail::lookupIn (detail::currentLocale(), id))
        return text;
    if (const char* text = detail::lookupIn ("en", id))
        return text;
    return id;
}

} // namespace l10n
} // namespace ebs
