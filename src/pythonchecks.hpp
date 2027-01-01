// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonenvironments.hpp"
#include "pythonpackages.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <optional>

namespace python {

/// One version of a package on PyPI.
struct Release {
    QString name;  ///< normalized
    QString version;

    bool operator==(const Release&) const = default;
    friend size_t qHash(const Release& release, size_t seed = 0) { return qHashMulti(seed, release.name, release.version); }
};

/// Something to ask OSV. Of a package with many reports it gives a page at a time.
struct ReportQuestion {
    Release release;
    QString page;         ///< empty for the first one
    QStringList reports;  ///< from the pages before

    bool operator==(const ReportQuestion&) const = default;
};

/// The body of a request to OSV (https://google.github.io/osv.dev/post-v1-querybatch/).
[[nodiscard]] QByteArray askForReports(const QList<ReportQuestion>& questions);

struct ReportAnswer {
    QStringList reports;  ///< only those about malware, such as "MAL-2025-191884", and not about security holes
    QString next;         ///< the page to ask for next; empty when this was the last one
};
/// The answers to `count` questions, in the same order; none when it is something else.
[[nodiscard]] std::optional<QList<ReportAnswer>> readReports(const QByteArray& answer, qsizetype count);

/// When PyPI got a version, in seconds since the epoch, from what it says about it; 0 when that is not known.
[[nodiscard]] qint64 publishedAt(const QByteArray& answer);

}  // namespace python

/// An installed Python package that is reported as malware.
struct PythonFinding {
    Q_GADGET
    QML_VALUE_TYPE(pythonFinding)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString report MEMBER report FINAL)
    Q_PROPERTY(QString place MEMBER place FINAL)
    Q_PROPERTY(QString key MEMBER key FINAL)
    Q_PROPERTY(bool project MEMBER project FINAL)

 public:
    QString name;
    QString version;
    QString report;  ///< the first one, such as "MAL-2025-191884"
    QString place;   ///< the app or the project whose environment it is in; empty for none
    QString key;     ///< of the PythonPackage or the PythonEnvironment that shows it
    bool project = false;  ///< `key` is of an environment

    bool operator==(const PythonFinding&) const = default;
};

namespace python {

/// The versions of `packages`, and of what is in `environments`, that came from a package index.
/// What came from a folder, a link or git has no business anywhere else.
[[nodiscard]] QSet<Release> indexedReleases(const QList<PythonPackage>& packages, const QList<PythonEnvironment>& environments);

/// Where those of `reports` are installed.
[[nodiscard]] QList<PythonFinding> findingsIn(const QList<PythonPackage>& packages, const QList<PythonEnvironment>& environments, const QHash<Release, QStringList>& reports);

}  // namespace python

/// Looks Python packages up in the public list of malicious packages, which is part of OSV
/// (osv.dev), and asks PyPI when a version came out.
///
/// The names and versions of the packages are sent to OSV, so that is only done once the user
/// said yes. Nothing is blocked because of an answer.
class PythonChecks : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// Packages are looked up in the list.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged FINAL)
    /// The user has said yes or no to that.
    Q_PROPERTY(bool decided READ decided NOTIFY enabledChanged FINAL)
    /// Goes up with every answer.
    Q_PROPERTY(int revision READ revision NOTIFY changed FINAL)
    /// What is installed and reported, without what the user wants to hear no more of.
    Q_PROPERTY(QList<PythonFinding> findings READ findings NOTIFY changed FINAL)
    Q_PROPERTY(bool checking READ checking NOTIFY changed FINAL)
    /// The list could not be reached the last time.
    Q_PROPERTY(bool failed READ failed NOTIFY changed FINAL)

 public:
    explicit PythonChecks(QObject* parent = nullptr);

    bool enabled() const { return m_enabled.value_or(false); }
    bool decided() const { return m_enabled.has_value(); }
    void setEnabled(bool enabled);
    /// What was said before, without doing anything yet.
    void restore(std::optional<bool> enabled, const QStringList& ignored);
    QStringList ignored() const { return m_ignored; }

    int revision() const { return m_revision; }
    QList<PythonFinding> findings() const { return m_findings; }
    bool checking() const { return m_asking; }
    bool failed() const { return m_failed; }

    /// What is installed now. It is looked up when it is new, and again every few hours.
    void setInstalled(const QList<PythonPackage>& packages, const QList<PythonEnvironment>& environments);
    /// What could be installed: looked up too, and PyPI is asked how old it is.
    void setOffered(const QSet<python::Release>& releases);
    /// When one came out is known already.
    void setPublished(const python::Release& release, qint64 when) { m_published.insert(release, when); }

    /// The reports about a version, such as "MAL-2025-191884". Empty for none, and before the answer is there.
    Q_INVOKABLE QStringList reports(const QString& name, const QString& version) const;
    /// When it came out, in seconds since the epoch; 0 when that is not known.
    Q_INVOKABLE qint64 published(const QString& name, const QString& version) const;
    /// Where to read a report.
    Q_INVOKABLE static QString page(const QString& report) { return QStringLiteral("https://osv.dev/vulnerability/") + report; }
    /// The user knows about a finding: it is not listed again.
    Q_INVOKABLE void ignore(const PythonFinding& finding);
    /// Asks about everything again.
    Q_INVOKABLE void checkAgain();

 signals:
    void enabledChanged();
    void ignoredChanged();
    void changed();

 private:
    void update();
    void ask();
    void askNextDate();
    void collect();

    struct Answer {
        QStringList reports;
        QDateTime asked;
    };

    QNetworkAccessManager m_network;
    QTimer m_again;
    std::optional<bool> m_enabled;
    QStringList m_ignored;  ///< "name==version report"
    QList<PythonPackage> m_packages;
    QList<PythonEnvironment> m_environments;
    QSet<python::Release> m_offered;
    QHash<python::Release, Answer> m_answers;
    QList<python::ReportQuestion> m_questions;
    QHash<python::Release, qint64> m_published;
    QList<python::Release> m_undated;  ///< still to ask PyPI about
    QList<PythonFinding> m_findings;
    int m_round    = 0;
    int m_revision = 0;
    int m_dating   = 0;  ///< requests to PyPI
    bool m_asking  = false;
    bool m_failed  = false;
};
