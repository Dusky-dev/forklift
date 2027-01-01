// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythoninstall.hpp"
#include "pythonrules.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("PythonInstall", text);
}

/// The names of the packages that could not be built, the one that failed first and then those
/// that need it. Empty when it is not about that.
QStringList unbuilt(const QString& output) {
    static const QRegularExpression failed(u"Failed to (?:download and )?build `([^`=@<> \\[]+)"_s);
    static const QRegularExpression because(u"`[^`]+` \\([^)]*\\) was included because (.*?)(?= hint: | help: |$)"_s);
    static const QRegularExpression quoted(u"`([^`=@<> \\[]+)[^`]*`"_s);
    const auto match = failed.match(output);
    if (!match.hasMatch()) {
        return {};
    }
    QStringList names{python::normalized(match.captured(1))};
    for (const auto& other : quoted.globalMatch(because.match(output).captured(1))) {
        names << python::normalized(other.captured(1));
    }
    return names;
}

}  // namespace

namespace python {

Install::Install(ProjectChange change) : m_change(std::move(change)) {
    collect();
}

void Install::collect() {
    m_items.clear();
    for (const auto& request : std::as_const(m_change.add)) {
        const auto known = parseRequirement(request);
        m_items.append({known ? known->key : normalized(request), request, {}, request});
    }
    auto newer = m_change.update.keys();
    newer.sort();
    for (const auto& id : std::as_const(newer)) {
        const auto part    = std::ranges::find(m_change.environment.inside, id, &PythonPart::id);
        const auto version = m_change.update.value(id);
        m_items.append({id, part != m_change.environment.inside.end() ? part->name : id, version, id + "=="_L1 + version});
    }
}

bool Install::begin() {
    return prepare();
}

bool Install::prepare() {
    m_search = Search::None;
    const auto& environment = m_change.environment;
    for (bool again = true; again;) {
        again            = false;
        const auto going = goingAlong(environment, m_change.remove + m_change.update.keys());
        for (qsizetype i = 0; i < m_items.size() && !again; ++i) {
            const auto& item = m_items.at(i);
            const auto part  = std::ranges::find(environment.inside, item.id, &PythonPart::id);
            if (item.version.isEmpty() || part == environment.inside.end()) {
                continue;
            }
            for (const auto& link : part->limits) {
                if (link.fits && !going.contains(normalized(link.name)) && !satisfies(item.version, link.wanted).value_or(true)) {
                    drop(i, link.name.isEmpty() ? tr("the project asks for %1.").arg(link.wanted) : tr("%1, which stays as it is, needs %2.").arg(link.name, link.wanted));
                    again = true;
                    break;
                }
            }
        }
    }
    if (m_items.isEmpty()) {
        return false;
    }
    QFile file(m_change.constraintsFile);
    if (!file.open(QIODevice::WriteOnly) || file.write(environmentConstraints(environment, m_change.remove + m_change.update.keys())) < 0) {
        qWarning("cannot write the constraints for uv");  // uv stops when the file is missing
    }
    return true;
}

QStringList Install::arguments() const {
    QStringList arguments{u"pip"_s, u"install"_s, u"--python"_s, m_change.environment.key + "/bin/python"_L1, u"--constraint"_s, m_change.constraintsFile};
    if (looking()) {
        arguments << u"--dry-run"_s;
    }
    for (const auto& item : m_items.first(looking() ? m_tried : m_items.size())) {
        arguments << item.request;
    }
    if (m_search == Search::Partner) {
        arguments << m_items.at(m_culprit).request;
    }
    return arguments;
}

void Install::drop(qsizetype index, const QString& reason) {
    const auto item = m_items.takeAt(index);
    m_skipped.append({m_change.environment.key, item.id, item.name, item.version, reason});
    if (item.version.isEmpty()) {
        m_change.add.removeOne(item.request);
    } else {
        m_change.update.remove(item.id);
    }
}

bool Install::halve() {
    if (m_fails - m_works > 1) {
        m_tried = (m_works + m_fails) / 2;
        return true;
    }
    return false;
}

bool Install::next(bool success, const QString& output) {
    if (m_items.isEmpty()) {
        return false;
    }
    if (success && !looking()) {
        m_done = true;
        return false;
    }
    if (!success) {
        const auto text = output.simplified();  // uv breaks its lines to fit a terminal
        if (const auto names = unbuilt(text); !names.isEmpty()) {
            for (const auto& name : names) {
                const auto found = std::ranges::find(m_items, name, &Item::id);
                if (found == m_items.end()) {
                    continue;
                }
                static const QRegularExpression module(u"ModuleNotFoundError: No module named '([^']+)'"_s);
                const auto missing = module.match(text).captured(1);
                const auto reason  = name != names.first() ? tr("it needs %1, which can't be built on this computer.").arg(names.first())
                     : missing.isEmpty()                   ? tr("there is no ready-made version for this computer, and building it failed.")
                                                           : tr("there is no ready-made version for this computer, and building it failed because it did not find %1.").arg(missing);
                drop(found - m_items.begin(), reason);
                return prepare();
            }
            return false;
        }
        if (!text.contains("No solution found"_L1)) {
            return false;  // without network, for example
        }
    }
    if (!looking()) {
        m_search = Search::Culprit;
        m_works  = 0;
        m_fails  = m_items.size();
    } else {
        (success ? m_works : m_fails) = m_tried;
    }
    if (halve()) {
        return true;
    }
    if (m_search == Search::Culprit) {
        m_search  = Search::Partner;
        m_culprit = m_fails - 1;
        m_works   = -1;  // it may not go in even alone
        m_fails   = m_culprit;
        if (halve()) {
            return true;
        }
    }
    const auto partner = m_fails > 0 ? m_items.at(m_fails - 1) : Item();
    drop(m_culprit, partner.name.isEmpty() ? tr("it does not go together with what is in there.")
                                          : tr("it does not go together with %1.").arg(partner.version.isEmpty() ? partner.name : partner.name + u' ' + partner.version));
    return prepare();
}

}  // namespace python
