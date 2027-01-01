// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonchecks.hpp"
#include "pythonrules.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

/// Questions in one request. OSV takes up to a thousand.
constexpr qsizetype BATCH = 500;
/// A package has fewer pages of reports than that. OSV gives a thousand on each.
constexpr qsizetype MAX_ANSWER = 16 * 1024 * 1024;
/// How long an answer holds. A report can come weeks after the package.
constexpr std::chrono::hours HOLDS(6);
constexpr int PARALLEL_DATES = 4;

QNetworkRequest request(const QUrl& url) {
    QNetworkRequest made(url);
    made.setHeader(QNetworkRequest::UserAgentHeader, u"forklift/" PI_VERSION ""_s);
    made.setTransferTimeout(20000);
    return made;
}

void limit(QNetworkReply* reply) {
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > MAX_ANSWER) {
            reply->abort();
        }
    });
}

python::Release releaseOf(const QString& name, const QString& version) {
    return {.name = python::normalized(name), .version = version};
}

bool isIndexed(const PythonPackage& package) {
    return package.address.isEmpty() && !package.editable && !package.version.isEmpty();
}

}  // namespace

namespace python {

QByteArray askForReports(const QList<ReportQuestion>& questions) {
    QJsonArray queries;
    for (const auto& question : questions) {
        QJsonObject query{
            {u"package"_s, QJsonObject{{u"ecosystem"_s, u"PyPI"_s}, {u"name"_s, question.release.name}}},
            {u"version"_s, question.release.version},
        };
        if (!question.page.isEmpty()) {
            query.insert(u"page_token"_s, question.page);
        }
        queries << query;
    }
    return QJsonDocument(QJsonObject{{u"queries"_s, queries}}).toJson(QJsonDocument::Compact);
}

std::optional<QList<ReportAnswer>> readReports(const QByteArray& answer, qsizetype count) {
    const auto results = QJsonDocument::fromJson(answer).object().value("results"_L1).toArray();
    if (results.size() != count) {
        return std::nullopt;
    }
    QList<ReportAnswer> answers;
    for (const auto& result : results) {
        const auto object = result.toObject();
        ReportAnswer read{.reports = {}, .next = object.value("next_page_token"_L1).toString()};
        for (const auto& entry : object.value("vulns"_L1).toArray()) {
            // the others are about mistakes in packages that mean well
            if (const auto id = entry.toObject().value("id"_L1).toString(); id.startsWith("MAL-"_L1)) {
                read.reports << id;
            }
        }
        answers << read;
    }
    return answers;
}

qint64 publishedAt(const QByteArray& answer) {
    qint64 first = 0;
    for (const auto& file : QJsonDocument::fromJson(answer).object().value("urls"_L1).toArray()) {
        const auto when = QDateTime::fromString(file.toObject().value("upload_time_iso_8601"_L1).toString(), Qt::ISODateWithMs);
        if (when.isValid() && (first == 0 || when.toSecsSinceEpoch() < first)) {
            first = when.toSecsSinceEpoch();
        }
    }
    return first;
}

QSet<Release> indexedReleases(const QList<PythonPackage>& packages, const QList<PythonEnvironment>& environments) {
    QSet<Release> releases;
    const auto add = [&releases](const QList<PythonPart>& parts) {
        for (const auto& part : parts) {
            if (part.indexed && !part.version.isEmpty()) {
                releases << Release{.name = part.id, .version = part.version};
            }
        }
    };
    for (const auto& package : packages) {
        if (isIndexed(package)) {
            releases << releaseOf(package.name, package.version);
        }
        add(package.inside);
    }
    for (const auto& environment : environments) {
        add(environment.inside);
    }
    return releases;
}

QList<PythonFinding> findingsIn(const QList<PythonPackage>& packages, const QList<PythonEnvironment>& environments, const QHash<Release, QStringList>& reports) {
    QList<PythonFinding> findings;
    const auto add = [&](const QString& name, const QString& version, const QString& place, const QString& key, bool project) {
        if (const auto found = reports.value(releaseOf(name, version)); !found.isEmpty()) {
            findings << PythonFinding{.name = name, .version = version, .report = found.constFirst(), .place = place, .key = key, .project = project};
        }
    };
    for (const auto& package : packages) {
        if (isIndexed(package)) {
            add(package.name, package.version, {}, package.key, false);
        }
        for (const auto& part : package.inside) {
            // the app itself is in there too
            if (part.indexed && part.id != normalized(package.name)) {
                add(part.name, part.version, package.name, package.key, false);
            }
        }
    }
    for (const auto& environment : environments) {
        for (const auto& part : environment.inside) {
            if (part.indexed) {
                add(part.name, part.version, environment.name, environment.key, true);
            }
        }
    }
    return findings;
}

}  // namespace python

PythonChecks::PythonChecks(QObject* parent) : QObject(parent) {
    // what stays open for days hears of new reports as well
    m_again.setInterval(std::chrono::hours(1));
    connect(&m_again, &QTimer::timeout, this, [this] {
        m_published.removeIf([](const std::pair<const python::Release&, qint64&>& entry) { return entry.second == 0; });
        update();
    });
    m_again.start();
}

void PythonChecks::restore(std::optional<bool> enabled, const QStringList& ignored) {
    m_enabled = enabled;
    m_ignored = ignored;
}

void PythonChecks::setEnabled(bool enabled) {
    if (m_enabled == enabled) {
        return;
    }
    m_enabled = enabled;
    emit enabledChanged();
    if (!enabled) {
        ++m_round;
        m_answers.clear();
        m_questions.clear();
        m_asking = false;
        m_failed = false;
    }
    update();
    collect();
}

void PythonChecks::setInstalled(const QList<PythonPackage>& packages, const QList<PythonEnvironment>& environments) {
    m_packages     = packages;
    m_environments = environments;
    update();
    collect();
}

void PythonChecks::setOffered(const QSet<python::Release>& releases) {
    m_offered = releases;
    update();
}

void PythonChecks::checkAgain() {
    for (auto& answer : m_answers) {
        answer.asked = {};  // it holds until there is another one
    }
    update();
}

void PythonChecks::update() {
    for (const auto& release : std::as_const(m_offered)) {
        if (!m_published.contains(release) && !m_undated.contains(release)) {
            m_undated << release;
        }
    }
    askNextDate();

    if (!enabled() || m_asking) {
        return;  // what is new since is asked about afterwards
    }
    const auto now = QDateTime::currentDateTimeUtc();
    for (const auto& release : python::indexedReleases(m_packages, m_environments) + m_offered) {
        if (const auto known = m_answers.constFind(release); known == m_answers.cend() || !known->asked.isValid() || known->asked + HOLDS < now) {
            m_questions.append({.release = release, .page = {}, .reports = {}});
        }
    }
    if (!m_questions.isEmpty()) {
        m_asking = true;
        ask();
        emit changed();
    }
}

void PythonChecks::ask() {
    const auto asked = m_questions.first(std::min(BATCH, m_questions.size()));
    m_questions.remove(0, asked.size());
    auto post = request(QUrl(u"https://api.osv.dev/v1/querybatch"_s));
    post.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
    auto* reply = m_network.post(post, python::askForReports(asked));
    limit(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, asked, round = m_round] {
        reply->deleteLater();
        if (round != m_round) {
            return;
        }
        const auto answers = reply->error() == QNetworkReply::NoError ? python::readReports(reply->readAll(), asked.size()) : std::nullopt;
        m_failed           = !answers;
        if (!answers) {
            // the next change or the next hour tries again
            m_questions.clear();
            m_asking = false;
            emit changed();
            return;
        }
        for (qsizetype i = 0; i < asked.size(); ++i) {
            const auto& question = asked.at(i);
            const auto& answer   = answers->at(i);
            const auto reports   = question.reports + answer.reports;
            if (!answer.next.isEmpty() && answer.next != question.page) {
                m_questions.append({.release = question.release, .page = answer.next, .reports = reports});
            } else {
                m_answers.insert(question.release, {.reports = reports, .asked = QDateTime::currentDateTimeUtc()});
            }
        }
        if (!m_questions.isEmpty()) {
            ask();
            return;
        }
        m_asking = false;
        collect();
        update();
    });
}

void PythonChecks::askNextDate() {
    while (m_dating < PARALLEL_DATES && !m_undated.isEmpty()) {
        const auto release = m_undated.takeFirst();
        if (!m_offered.contains(release) || release.version.isEmpty()) {
            continue;
        }
        ++m_dating;
        const auto encoded = [](const QString& text) { return QString::fromLatin1(QUrl::toPercentEncoding(text)); };
        auto* reply        = m_network.get(request(QUrl("https://pypi.org/pypi/"_L1 + encoded(release.name) + u'/' + encoded(release.version) + "/json"_L1)));
        limit(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, release] {
            reply->deleteLater();
            --m_dating;
            m_published.insert(release, reply->error() == QNetworkReply::NoError ? python::publishedAt(reply->readAll()) : 0);
            ++m_revision;
            emit changed();
            askNextDate();
        });
    }
}

void PythonChecks::collect() {
    QHash<python::Release, QStringList> reports;
    for (const auto& [release, answer] : std::as_const(m_answers).asKeyValueRange()) {
        QStringList open = answer.reports;
        open.removeIf([&](const QString& report) { return m_ignored.contains(u"%1==%2 %3"_s.arg(release.name, release.version, report)); });
        if (!open.isEmpty()) {
            reports.insert(release, open);
        }
    }
    m_findings = python::findingsIn(m_packages, m_environments, reports);
    ++m_revision;
    emit changed();
}

QStringList PythonChecks::reports(const QString& name, const QString& version) const {
    return m_answers.value(releaseOf(name, version)).reports;
}

qint64 PythonChecks::published(const QString& name, const QString& version) const {
    return m_published.value(releaseOf(name, version));
}

void PythonChecks::ignore(const PythonFinding& finding) {
    const auto release = releaseOf(finding.name, finding.version);
    for (const auto& report : reports(finding.name, finding.version)) {
        if (const auto entry = u"%1==%2 %3"_s.arg(release.name, release.version, report); !m_ignored.contains(entry)) {
            m_ignored << entry;
        }
    }
    emit ignoredChanged();
    collect();
}
