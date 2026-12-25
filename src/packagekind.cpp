// SPDX-License-Identifier: GPL-3.0-or-later
#include "packagekind.hpp"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace {

struct Rule {
    packagekind::Kind kind;
    QRegularExpression name;
    QRegularExpression description;
};

QRegularExpression pattern(const QString& text) {
    return QRegularExpression(text, QRegularExpression::CaseInsensitiveOption);
}

}  // namespace

namespace packagekind {

Kind of(const QString& name, const QString& description) {
    // The first that fits wins. All names go first: "nvidia-utils" has "libraries" in its description.
    static const Rule RULES[]{
        {Kind::Font, pattern(u"^(ttf|otf|woff2?)-|-fonts?(-|$)|^fonts?-"_s), pattern(u"\\b(fonts?|typefaces?)$"_s)},
        {Kind::Driver, pattern(u"^(lib32-)?(nvidia|mesa|vulkan-(radeon|intel|nouveau|swrast|virtio))(-|$)|^xf86-(video|input)-|-(dkms|firmware|ucode)(-|$)|(^|-)drivers?(-|$)"_s),
            pattern(u"\\b(drivers?|firmware|kernel modules?)\\b"_s)},
        {Kind::Plugin, pattern(u"(^|-)(plugins?|addons?|extensions?)(-|$)|^kio-"_s), pattern(u"\\b(plug-?ins?|add-?ons?|extension) (for|to)\\b|\\bplug-?ins?$"_s)},
        {Kind::Library, pattern(u"^lib(?!re)|^(python|perl|ruby|haskell|lua)[0-9]*-|-(libs?|headers)$"_s),
            pattern(u"\\b(library|libraries|bindings|headers|toolkit|framework)\\b"_s)},
        {Kind::CommandLine, pattern(u"-(cli|utils|tools)$"_s),
            pattern(u"\\b(command[ -]line|cli|terminal|shell|utility|utilities|tools?|daemon|compiler|interpreter|programming language)\\b"_s)},
    };
    for (const auto& rule : RULES) {
        if (rule.name.match(name).hasMatch()) {
            return rule.kind;
        }
    }
    for (const auto& rule : RULES) {
        if (rule.description.match(description).hasMatch()) {
            return rule.kind;
        }
    }
    return Kind::Unknown;
}

QString withoutVersion(const QString& name) {
    static const QRegularExpression version(u"[-_.]?\\d[\\d.]*$"_s);
    const auto match = version.match(name);
    return match.hasMatch() && match.capturedStart() >= 3 ? name.left(match.capturedStart()) : QString();
}

}  // namespace packagekind
