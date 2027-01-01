// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonindex.hpp"
#include "pythonchecks.hpp"
#include "pythonrules.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_ANSWER = 64 * 1024 * 1024;  // every file of every version is in it

}  // namespace

PythonProject PythonProject::read(const QByteArray& answer, const QString& request) {
    const auto root = QJsonDocument::fromJson(answer).object();
    const auto info = root.value("info"_L1).toObject();
    const auto text = [&info](QLatin1StringView field) { return info.value(field).toString().simplified(); };
    PythonProject project{.name = text("name"_L1), .request = {}, .version = text("version"_L1), .summary = text("summary"_L1), .author = text("author"_L1), .homepage = text("home_page"_L1), .released = {}};
    if (project.name.isEmpty()) {
        return {};
    }
    const auto extras = request.indexOf(u'[');
    project.request   = project.name + (extras < 0 ? QString() : request.sliced(extras).remove(u' '));
    if (project.author.isEmpty()) {
        // often "Name <address>"
        project.author = text("author_email"_L1).section(u'<', 0, 0).remove(u'"').trimmed();
    }
    if (project.homepage.isEmpty()) {
        const auto links = info.value("project_urls"_L1).toObject();
        // the labels are free text and come sorted by name, so a changelog would often be first
        qsizetype best = 0;
        for (auto link = links.begin(); link != links.end(); ++link) {
            static const QStringList PREFERRED{"home"_L1, "repo"_L1, "source"_L1, "github"_L1, "code"_L1, "doc"_L1};
            const auto label = link.key().toLower();
            const auto rank  = std::ranges::find_if(PREFERRED, [&](const QString& word) { return label.startsWith(word); }) - PREFERRED.begin();
            if (project.homepage.isEmpty() || rank < best) {
                project.homepage = link.value().toString();
                best             = rank;
            }
        }
    }
    if (!project.homepage.startsWith("https://"_L1) && !project.homepage.startsWith("http://"_L1)) {
        project.homepage.clear();
    }
    project.released = root.value("urls"_L1).toArray().at(0).toObject().value("upload_time"_L1).toString().left(10);
    project.published = python::publishedAt(answer);
    return project;
}

void PythonIndex::lookUp(const QString& name) {
    clear();
    static const QRegularExpression pattern(uR"re(^([A-Za-z0-9](?:[A-Za-z0-9._-]*[A-Za-z0-9])?)\s*(\[[A-Za-z0-9._, -]+\])?$)re"_s);
    const auto wanted = name.trimmed();
    const auto match  = pattern.match(wanted);
    if (!match.hasMatch()) {
        m_error = tr("That is not the name of a Python package. It has only letters, digits, dots, dashes and underscores.");
        emit changed();
        return;
    }
    QNetworkRequest request(QUrl("https://pypi.org/pypi/"_L1 + python::normalized(match.captured(1)) + "/json"_L1));
    request.setHeader(QNetworkRequest::UserAgentHeader, u"forklift/" PI_VERSION ""_s);
    request.setTransferTimeout(20000);
    auto* reply = m_network.get(request);
    m_reply     = reply;
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > MAX_ANSWER) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, wanted] {
        reply->deleteLater();
        if (reply != m_reply) {
            return;
        }
        m_reply.clear();
        if (reply->error() == QNetworkReply::NoError) {
            m_project = PythonProject::read(reply->readAll(), wanted);
        }
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404) {
            m_error = tr("PyPI has no package with that name.");
        } else if (m_project.name.isEmpty()) {
            m_error = tr("PyPI could not be reached.");
        }
        emit changed();
    });
    emit changed();
}

void PythonIndex::clear() {
    if (auto* reply = m_reply.data()) {
        m_reply.clear();
        reply->abort();
    }
    m_error.clear();
    m_project = {};
    emit changed();
}
