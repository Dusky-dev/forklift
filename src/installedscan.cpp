// SPDX-License-Identifier: GPL-3.0-or-later
#include "installedscan.hpp"
#include "pi/alpm.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr auto AUTOMATIC_KEY = "scan/installed"_L1;
constexpr auto LAST_KEY      = "scan/installedLast"_L1;
constexpr auto FINDINGS_KEY  = "scan/installedFindings"_L1;
constexpr auto IGNORED_KEY   = "scan/installedIgnored"_L1;
constexpr qint64 WEEK        = 7 * 24 * 60 * 60;

qint64 changedAt(const QString& path) {
    return QFileInfo(path).lastModified().toSecsSinceEpoch();
}

InstalledFinding findingOf(const QString& kind, const QString& id, const QString& name, const QString& path) {
    InstalledFinding finding;
    finding.kind    = kind;
    finding.id      = id;
    finding.name    = name;
    finding.file    = path;
    finding.changed = changedAt(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (QFile file(path); file.open(QIODevice::ReadOnly) && hash.addData(&file)) {
        finding.sha256 = QString::fromLatin1(hash.result().toHex());
    }
    return finding;
}

}  // namespace

bool InstalledFinding::holds() const {
    return QFileInfo::exists(file) && changedAt(file) == changed;
}

InstalledScan::InstalledScan(QObject* parent) : QObject(parent) {
    const QSettings settings;
    m_automatic = settings.value(AUTOMATIC_KEY, true).toBool();
    m_last      = settings.value(LAST_KEY, 0).toLongLong();
    m_findings  = load(settings.value(FINDINGS_KEY).toByteArray());
    m_ignored   = settings.value(IGNORED_KEY).toStringList();
    connect(&m_watcher, &QFutureWatcher<Result>::finished, this, [this] {
        const auto result = m_watcher.result();
        if (!m_stopping && result.scanned) {
            m_findings = result.findings;
            m_last     = QDateTime::currentSecsSinceEpoch();
            QSettings written;
            written.setValue(LAST_KEY, m_last);
            written.setValue(FINDINGS_KEY, save(m_findings));
        }
        m_problem = m_stopping ? QString() : result.note;
        emit changed();
    });
}

InstalledScan::~InstalledScan() {
    m_watcher.disconnect(this);
    m_stopping = true;
    m_watcher.waitForFinished();
}

void InstalledScan::setAutomatic(bool automatic) {
    if (m_automatic != automatic) {
        m_automatic = automatic;
        QSettings().setValue(AUTOMATIC_KEY, automatic);
        emit changed();
    }
}

bool InstalledScan::isDue() const {
    const auto now = QDateTime::currentSecsSinceEpoch();
    return now - m_last >= WEEK || m_last > now;
}

QList<InstalledFinding> InstalledScan::findings() const {
    auto open = m_findings;
    for (auto& finding : open) {
        finding.hits.removeIf([&](const QString& hit) { return m_ignored.contains(finding.sha256 + u' ' + hit); });
    }
    open.removeIf([](const InstalledFinding& finding) { return finding.hits.isEmpty(); });
    return open;
}

void InstalledScan::start(const Wanted& wanted) {
    if (running()) {
        return;
    }
    m_stopping = false;
    m_problem.clear();
    m_watcher.setFuture(QtConcurrent::run([this, wanted] { return scan(wanted, [this] { return m_stopping.load(); }); }));
    emit changed();
}

void InstalledScan::stop() {
    m_stopping = true;
}

void InstalledScan::ignore(const InstalledFinding& finding) {
    for (const auto& hit : finding.hits) {
        m_ignored << finding.sha256 + u' ' + hit;
    }
    m_ignored.removeDuplicates();
    QSettings().setValue(IGNORED_KEY, m_ignored);
    emit changed();
}

void InstalledScan::prune() {
    if (m_findings.removeIf([](const InstalledFinding& finding) { return !finding.holds(); }) > 0) {
        QSettings().setValue(FINDINGS_KEY, save(m_findings));
        emit changed();
    }
}

InstalledScan::Result InstalledScan::scan(const Wanted& wanted, const std::function<bool()>& stopped) {
    Result result;
    QStringList paths;
    QHash<QString, InstalledFinding> owners;  // without the checksum, which only a finding needs
    if (const auto handle = wanted.packages.isEmpty() ? std::nullopt : std::optional(pi::alpm::Handle::open()); handle && *handle) {
        (*handle)->for_each_installed_file([&](std::string_view file, std::string_view package) {
            const auto name = QString::fromUtf8(package.data(), static_cast<qsizetype>(package.size()));
            if (file.ends_with('/') || !wanted.packages.contains(name)) {
                return;
            }
            const auto path = u'/' + QString::fromUtf8(file.data(), static_cast<qsizetype>(file.size()));
            paths << path;
            auto& owner = owners[path];
            owner.kind  = u"package"_s;
            owner.id = owner.name = name;
        });
    }
    for (const auto& app : wanted.apps) {
        // looked into below
        if (app.kind != "appimage"_L1) {
            paths << app.file;
            auto& owner = owners[app.file];
            owner.kind  = app.kind;
            owner.id    = app.file;
            owner.name  = app.name;
        }
    }
    const auto report = filescan::scanFiles(paths, stopped);
    result.scanned    = report.scanned;
    result.note       = report.note;
    for (const auto& hit : report.hits) {
        auto found = std::ranges::find(result.findings, hit.path, &InstalledFinding::file);
        if (found == result.findings.end()) {
            const auto owner = owners.value(hit.path);
            found            = result.findings.insert(result.findings.end(), findingOf(owner.kind, owner.id, owner.name, hit.path));
        }
        if (!found->hits.contains(hit.name)) {
            found->hits << hit.name;
        }
    }
    for (const auto& app : wanted.apps) {
        if (!result.scanned || stopped()) {
            break;
        }
        if (app.kind != "appimage"_L1 || !QFileInfo::exists(app.file)) {
            continue;
        }
        // one that can't be unpacked says so when it is added, and does not spoil the rest
        if (const auto inside = filescan::scan(app.file, stopped); !inside.hits.isEmpty()) {
            auto finding = findingOf(app.kind, app.file, app.name, app.file);
            finding.hits = inside.hits;
            result.findings << finding;
        }
    }
    return result;
}

QByteArray InstalledScan::save(const QList<InstalledFinding>& findings) {
    QJsonArray entries;
    for (const auto& finding : findings) {
        entries << QJsonObject{{u"kind"_s, finding.kind}, {u"id"_s, finding.id}, {u"name"_s, finding.name}, {u"file"_s, finding.file},
            {u"hits"_s, QJsonArray::fromStringList(finding.hits)}, {u"sha256"_s, finding.sha256}, {u"changed"_s, finding.changed}};
    }
    return QJsonDocument(entries).toJson(QJsonDocument::Compact);
}

QList<InstalledFinding> InstalledScan::load(const QByteArray& saved) {
    QList<InstalledFinding> findings;
    for (const auto& entry : QJsonDocument::fromJson(saved).array()) {
        const auto object = entry.toObject();
        InstalledFinding finding;
        finding.kind    = object.value("kind"_L1).toString();
        finding.id      = object.value("id"_L1).toString();
        finding.name    = object.value("name"_L1).toString();
        finding.file    = object.value("file"_L1).toString();
        finding.hits    = object.value("hits"_L1).toVariant().toStringList();
        finding.sha256  = object.value("sha256"_L1).toString();
        finding.changed = object.value("changed"_L1).toInteger();
        findings << finding;
    }
    return findings;
}
