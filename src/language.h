#pragma once

#include <QString>

enum class Language { French, English };

inline const char *languageCode(Language language)
{
    return language == Language::English ? "en" : "fr";
}

inline QString localized(Language language, const char *french, const char *english)
{
    return QString::fromUtf8(language == Language::English ? english : french);
}

inline QString defaultWaitingPhrase(Language language)
{
    return localized(language, "Je réfléchis, je te réponds dans un instant.",
                     "Let me think. I'll get back to you in a moment.");
}
