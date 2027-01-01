// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonremoval.hpp"

#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QStringDecoder>
#include <QStringListModel>
#include <QtQml/qqmlregistration.h>

#include <optional>

/// One package that a planned repository operation installs or removes.
struct PlanEntry {
    Q_GADGET
    QML_VALUE_TYPE(planEntry)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(bool requested MEMBER requested FINAL)
    Q_PROPERTY(bool removing MEMBER removing FINAL)
    Q_PROPERTY(bool installed MEMBER installed FINAL)

 public:
    QString name;
    QString version;
    bool requested = false;
    bool removing  = false;
    bool installed = false;
};

struct Addon {
    Q_GADGET
    QML_VALUE_TYPE(addon)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString description MEMBER description FINAL)
    Q_PROPERTY(bool recommended MEMBER recommended FINAL)

 public:
    QString name;
    QString description;
    bool recommended{};
    bool operator==(const Addon&) const = default;
};

/// One operation on the system, most of them on packages: plan (read-only libalpm), confirm, run.
///
/// Repository operations and the mirror ranking run through the pkexec helper; AUR installs are
/// delegated to paru, which runs as the user and elevates through the helper too.
/// Flatpak operations run the flatpak command as the user, and Python ones pip, pipx and uv.
///
/// pacman is never interrupted once it runs. Only work done as the user (paru
/// builds, flatpak) can be stopped, the way Ctrl+C in a terminal stops it: SIGINT to its
/// own process group. The helper puts pacman in a session of its own, out of that reach.
class Transaction : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    Q_PROPERTY(State state READ state NOTIFY stateChanged FINAL)
    Q_PROPERTY(Kind kind READ kind NOTIFY stateChanged FINAL)
    Q_PROPERTY(QString title READ title NOTIFY stateChanged FINAL)
    /// What will happen, shown before it is confirmed.
    Q_PROPERTY(QString summary READ summary NOTIFY planChanged FINAL)
    Q_PROPERTY(QString confirmLabel READ confirmLabel NOTIFY stateChanged FINAL)
    Q_PROPERTY(QList<PlanEntry> plan READ plan NOTIFY planChanged FINAL)
    Q_PROPERTY(int planCount READ planCount NOTIFY planChanged FINAL)
    Q_PROPERTY(QList<Addon> optionals READ optionals NOTIFY optionalsChanged FINAL)
    Q_PROPERTY(bool replanning READ replanning NOTIFY stateChanged FINAL)
    Q_PROPERTY(QStringList selectedOptionals READ selectedOptionals NOTIFY planChanged FINAL)
    Q_PROPERTY(QStringList replacements READ replacements NOTIFY planChanged FINAL)
    Q_PROPERTY(QString planError READ planError NOTIFY planChanged FINAL)
    Q_PROPERTY(QAbstractItemModel* log READ log CONSTANT FINAL)
    Q_PROPERTY(QString lastLine READ lastLine NOTIFY lastLineChanged FINAL)
    Q_PROPERTY(bool success READ success NOTIFY stateChanged FINAL)
    Q_PROPERTY(QString failureReason READ failureReason NOTIFY stateChanged FINAL)
    /// What the malware scan recognised in the packages paru built, which is why it installed none.
    Q_PROPERTY(QStringList scanHits READ scanHits NOTIFY stateChanged FINAL)
    /// The packages paru built that have an install script nobody reviewed, which is a reason too.
    Q_PROPERTY(QStringList unseenScripts READ unseenScripts NOTIFY stateChanged FINAL)
    /// Those scripts, with what the check says about them.
    Q_PROPERTY(QString unseenText READ unseenText NOTIFY stateChanged FINAL)
    /// What a successful operation had to leave out, and why.
    Q_PROPERTY(QString remark READ remark NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool cancellable READ cancellable NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool isFlatpak READ isFlatpak NOTIFY stateChanged FINAL)

 public:
    enum State { Idle,
        Planning,
        Confirm,
        Running,
        Finished };
    Q_ENUM(State)
    enum Kind { Install,
        Remove,
        Upgrade,
        AurInstall,
        FlatpakInstall,
        FlatpakRemove,
        FlatpakUpdate,
        FlatpakSetup,
        RateMirrors,
        RefreshFiles,
        MarkExplicit,
        MarkDependency,
        InstallFile,
        /// Deletes a program of the system that no package owns.
        RemoveFile,
        /// Installs and removes in one go.
        Apply,

        InstallNeeded,
        BuildSource,
        /// The pending Flatpak changes, one run each.
        FlatpakApply,
        /// Removes Python packages of the user.
        PythonRemove,
        PythonUpdate,
        /// The pending changes of Python packages, when it is not only removing.
        PythonApply };
    Q_ENUM(Kind)

    explicit Transaction(QObject* parent = nullptr);
    ~Transaction() override;

    /// For the command line: operations stay in the terminal's foreground, so that whatever asks for a
    /// password there can read it, and root is reached through sudo, if there is one.
    void setInTerminal();
    /// Whether the helper was let through and works as root.
    bool elevated() const { return m_helperStarted; }

    State state() const { return m_state; }
    Kind kind() const { return m_kind; }
    QString title() const;
    QString summary() const;
    QString confirmLabel() const;
    QList<PlanEntry> plan() const { return m_plan; }
    int planCount() const { return static_cast<int>(m_plan.size()); }
    QList<Addon> optionals() const { return m_optionals; }
    bool replanning() const { return m_state == Planning && m_replanning; }
    QStringList selectedOptionals() const { return m_selected; }
    QStringList replacements() const { return m_replacements; }
    QString planError() const { return m_planError; }
    /// The output, one row per line ("display" role), capped to the last MAX_LOG_LINES.
    QAbstractItemModel* log() { return &m_log; }
    /// The last `lines` lines of it.
    QString logEnd(qsizetype lines) const;
    QString lastLine() const { return m_lastLine; }
    bool success() const { return m_success; }
    /// A plain explanation for well-known failures; empty when only the log can tell.
    QString failureReason() const { return m_failureReason; }
    QStringList scanHits() const { return m_scanHits; }
    QStringList unseenScripts() const { return m_unseenScripts; }
    QString unseenText() const { return m_unseenText.join(u'\n'); }
    QString remark() const { return m_success ? skippedText() : QString(); }
    /// What a Python operation left out so that the rest could be installed.
    QList<python::Skipped> skipped() const { return m_skipped; }
    /// Installs what was stopped after it was built, without building it again.
    Q_INVOKABLE void installAnyway();
    /// A flatpak operation; it runs as the user and Flatpak asks for permission itself.
    bool isFlatpak() const;
    /// pip, pipx or uv, which run as the user.
    bool isPython() const { return m_kind == PythonRemove || m_kind == PythonUpdate || m_kind == PythonApply; }
    /// Only work done as the user can be stopped; pacman is never interrupted.
    bool cancellable() const { return m_state == Running && (m_kind == AurInstall || m_kind == BuildSource || isFlatpak()); }

    /// Starts a new operation and computes what it would do. Ignored while one is active.
    void prepare(Kind kind, const QStringList& targets, const QList<Addon>& companions = {});
    /// Marks `name` as installed for the packages that need it, which the dialog names.
    /// Ignored when there are none: the mark would only turn it into an orphan.
    void prepareDependency(const QString& name, const QStringList& requiredBy, const QStringList& optionalFor);
    /// Prepares installing and removing as one operation. Neither list may be empty.
    void prepareChanges(const QStringList& install, const QStringList& remove, const QList<Addon>& companions = {});
    Q_INVOKABLE void toggleOptional(const QString& name);
    /// Builds reviewed AUR checkouts. `directories` hold the PKGBUILDs of `names`;
    /// `workingDirectory` must be empty, paru also looks for PKGBUILDs below it. All that the
    /// PKGBUILDs do happens in a sandbox, which writes to `buildFolder`; see aurbuild. With `scan`
    /// the packages are scanned for malware before paru installs them.
    void prepareAur(const QStringList& names, const QStringList& directories, const QString& workingDirectory, const QString& buildFolder, bool scan = false);
    /// Installs the package `name` from the file `path`, which has to have the checksum
    /// `sha256`, with the dependencies the repositories have. `strays` are files without a
    /// package that it takes the place of.
    void prepareFile(const QString& name, const QString& path, const QByteArray& sha256, const QStringList& strays = {});
    /// Deletes the file `path`, which the helper only does when no package owns it.
    void prepareFileRemoval(const QString& path);
    /// The packages that were asked for, not what comes along with them.
    QStringList requested() const { return m_targets + m_removals; }
    /// The files without a package that the operation replaces or deletes.
    QStringList strays() const { return m_strays; }
    /// Runs bubblewrap with `arguments`, which build the package `name` as the user; see sandbox.
    void prepareBuild(const QString& name, const QStringList& arguments);
    /// Runs `flatpak` with `arguments`; `names` is what the dialog calls the operation.
    /// `cleanup` is a second run that follows a successful first one and may fail.
    void prepareFlatpak(Kind kind, const QStringList& names, const QStringList& arguments, const QStringList& cleanup = {});
    /// Runs `flatpak` once for each of `runs`, stopping at the first that fails, and then for
    /// each of `cleanups`, which may fail. `install` and `remove` name the apps in the dialog.
    void prepareFlatpakChanges(const QStringList& install, const QStringList& remove, const QList<QStringList>& runs,
        const QList<QStringList>& cleanups);
    /// Changes the Python packages in `plan` with `runs`, stopping at the first that fails.
    /// `consequences` is what the dialog says about it, and `obstacle` why it can't be done.
    void preparePython(Kind kind, const QList<PlanEntry>& plan, const QList<python::Run>& runs, const QString& consequences, const QString& obstacle = {});
    Q_INVOKABLE void confirm();
    /// Aborts planning/confirmation, or interrupts a cancellable running operation.
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void copyLog() const;
    /// Returns to Idle after the result has been shown.
    Q_INVOKABLE void dismiss();

    static constexpr qsizetype MAX_LOG_LINES = 5000;

 signals:
    void stateChanged();
    void planChanged();
    void optionalsChanged();
    void lastLineChanged();
    /// `added` went to the end of the log as new lines, then its first `dropped` characters were cut off.
    void logChanged(const QString& added, int dropped);
    void logCleared();
    void finished(bool success);

 private:
    /// The root helper. An uninstalled build uses the one next to it.
    static QString helperPath();
    /// What paru runs in place of makepkg.
    static QString makepkgPath();
    void setState(State state);
    void begin(Kind kind, const QStringList& targets, const QStringList& removals = {});
    bool plansInstall() const { return m_kind == Install || m_kind == InstallNeeded || m_kind == Apply; }
    void replan();
    void launch(const QString& program, const QStringList& args, const QString& workingDirectory, const QStringList& variables = {});
    /// Runs what `m_attempts` has to run now.
    void launchAttempt();
    void startAttempts();
    void tellSkipped();
    /// Takes in what a run printed.
    void onOutput(const QString& text);
    QString skippedText() const;
    void interrupt();
    void appendLog(const QString& text);
    void onRunFinished(int exitCode, QProcess::ExitStatus status);
    void finish(bool success);
    bool usesHelper() const;
    /// In a terminal flatpak may ask for the password itself, which --noninteractive forbids.
    QStringList flatpakArguments(QStringList arguments) const;
    /// What starts the helper as root.
    QString elevator() const { return m_sudo ? QStringLiteral("sudo") : QStringLiteral("pkexec"); }

    QPointer<QProcess> m_process;  ///< released, never destroyed, while it runs
    State m_state = Idle;
    Kind m_kind   = Install;
    QStringList m_targets;
    QStringList m_removals;  ///< of an Apply; m_targets are installed
    QList<Addon> m_companions;
    QList<Addon> m_optionals;
    bool m_replanning{};
    QStringList m_selected;
    QStringList m_replacements;
    quint64 m_generation = 0;
    QString m_program;
    QStringList m_args;
    QStringList m_environment;  ///< of a Python operation or an AUR build, added to that of the app
    QString m_consequences;     ///< of a Python operation or a dependency mark
    QStringList m_strays;       ///< of InstallFile and RemoveFile
    QStringList m_file;         ///< of InstallFile: the checksum and the path
    /// A run that follows a successful one.
    struct FollowUp {
        QStringList args;
        QString failure;          ///< what to say when it fails, as something was already done by then
        bool optional = false;  ///< the operation succeeds without it
        QString program = {};   ///< empty for `m_program`
        QStringList environment = {};
        std::shared_ptr<python::Attempts> attempts = {};
    };
    QList<FollowUp> m_followUps;
    QString m_workingDirectory;
    QList<PlanEntry> m_plan;
    QString m_planError;
    qint64 m_downloadSize = 0;
    std::optional<FollowUp> m_following;  ///< the one that is running
    QStringListModel m_log;
    QStringDecoder m_decoder{QStringDecoder::Utf8};
    QString m_partial;  ///< the line being written, before its '\n'
    QString m_lastLine;
    bool m_inTerminal = false;
    bool m_sudo       = false;
    bool m_helperStarted = false;  ///< pkexec let the helper through: a 126 or 127 is then not a refusal
    QStringList m_scanHits;
    QStringList m_unseenScripts;
    QStringList m_unseenText;
    bool m_interrupted = false;  ///< the user stopped it
    QString m_failureReason;
    std::shared_ptr<python::Attempts> m_attempts;  ///< of the run that is on, or of the first before the start
    QString m_attemptOutput;
    bool m_changed = false;  ///< a run of a Python operation has worked out
    qsizetype m_told = 0;  ///< how many of what these skipped are in the log
    QList<python::Skipped> m_skipped;
    bool m_success                = false;
    bool m_quitOnLastWindowClosed = true;
};
