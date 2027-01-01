// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

class AppImageClient;
class BinaryClient;
class CloneClient;
class GitClient;
class SourceClient;

/// Something from a project that can be brought up to date, as the Updates page lists it.
struct GitUpdate {
    Q_GADGET
    QML_VALUE_TYPE(gitUpdate)
    Q_PROPERTY(QString key MEMBER key FINAL)
    Q_PROPERTY(QString kind MEMBER kind FINAL)
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString place MEMBER place FINAL)
    Q_PROPERTY(QString installed MEMBER installed FINAL)
    Q_PROPERTY(QString release MEMBER release FINAL)
    Q_PROPERTY(int commits MEMBER commits FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString from MEMBER from FINAL)
    Q_PROPERTY(QString pace MEMBER pace FINAL)

 public:
    QString key;        ///< names it among all of them
    QString kind;       ///< as SourceBadge names it: "appimage", "program", "clone", "package" or "source"
    QString id;         ///< what its client knows it by
    QString name;
    QString place;      ///< its project, and where it is, for display
    QString installed;  ///< the version or release that is there; empty for a clone
    QString release;    ///< the newer one; empty for a clone
    int commits = 0;    ///< how many a clone is behind
    QString page;       ///< "github.com/owner/repo" when there are release notes to read; empty for a clone
    QString from;       ///< the installed release as the project names it
    QString pace;       ///< what UpdatePace knows it by: packages have one name there, wherever they are from

    bool operator==(const GitUpdate&) const = default;
};

/// The updates of everything on the Git page in one list, and what is ticked of them.
///
/// Each kind has a client of its own that does the work, and most do one thing at a time. So
/// what is ticked is updated one after the other: the next one starts when no client is at
/// work and no review is open. Those that need a review, the packages, come last.
///
/// Projects that are only followed are not in here: there is nothing to update.
class GitUpdates : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// In the order they are updated in.
    Q_PROPERTY(QList<GitUpdate> items READ items NOTIFY itemsChanged FINAL)
    /// The keys of those that are ticked. Empty after a start: the user picks them.
    Q_PROPERTY(QStringList chosen READ chosen NOTIFY chosenChanged FINAL)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged FINAL)
    /// What did not answer the last check().
    Q_PROPERTY(QStringList checkFailures READ checkFailures NOTIFY checkingChanged FINAL)
    Q_PROPERTY(bool running READ running NOTIFY runChanged FINAL)
    /// Name of the one that is being updated.
    Q_PROPERTY(QString subject READ subject NOTIFY runChanged FINAL)
    /// Which one that is, counted from 1, and of how many.
    Q_PROPERTY(int position READ position NOTIFY runChanged FINAL)
    Q_PROPERTY(int total READ total NOTIFY runChanged FINAL)
    /// How much of its download is there, in percent; -1 when that is not known.
    Q_PROPERTY(int progress READ progress NOTIFY runChanged FINAL)
    /// Why some of the last run were not updated.
    Q_PROPERTY(QStringList failures READ failures NOTIFY runChanged FINAL)

 public:
    struct Clients {
        AppImageClient& appImages;
        BinaryClient& binaries;
        CloneClient& clones;
        GitClient& git;
        SourceClient& source;
    };

    explicit GitUpdates(const Clients& clients, QObject* parent = nullptr);

    QList<GitUpdate> items() const { return m_items; }
    QStringList chosen() const { return m_chosen; }
    bool checking() const;
    QStringList checkFailures() const { return m_checkFailures; }
    bool running() const { return m_running; }
    QString subject() const { return m_current.name; }
    int position() const { return m_position; }
    int total() const { return m_total; }
    int progress() const;
    QStringList failures() const { return m_failures; }

    /// While the Git page is off there are only the updates of AppImages, and without their page none.
    void setEnabled(bool enabled);
    void setAppImagesEnabled(bool enabled);
    /// Something else is going on, so the next one has to wait.
    void setHeld(bool held);

    Q_INVOKABLE void choose(const QStringList& keys, bool chosen);
    /// Looks for newer releases and commits now, however recent the last look was.
    Q_INVOKABLE void check();
    /// Updates what is ticked. Ends in finished(), also when that is nothing.
    Q_INVOKABLE void updateChosen();
    /// Stops the download that is running, and drops what waits.
    Q_INVOKABLE void stop();

 signals:
    void itemsChanged();
    void chosenChanged();
    void checkingChanged();
    void runChanged();
    void finished(bool stopped);

 private:
    void rebuild();
    void onCheckingChanged();
    [[nodiscard]] bool anyEnabled() const { return m_enabled || m_appImagesEnabled; }
    /// A client is at work, or waits for the user.
    bool busy() const;
    /// Calls next() once the client that has just sent a signal is done with it.
    void nextLater();
    void next();
    void start(const GitUpdate& update);
    void clearErrors();
    QStringList errors() const;

    Clients m_clients;
    QList<GitUpdate> m_items;
    QStringList m_chosen;
    QStringList m_checkFailures;
    QStringList m_failures;
    QList<GitUpdate> m_waiting;
    GitUpdate m_current;
    int m_position   = 0;
    int m_total      = 0;
    bool m_enabled   = false;
    bool m_appImagesEnabled = false;
    bool m_held      = false;
    bool m_asked     = false;  ///< check() waits for its answers
    bool m_running   = false;
    bool m_stopped   = false;
    bool m_scheduled = false;
};
