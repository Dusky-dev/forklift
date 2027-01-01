// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "appimagesource.hpp"
#include "assetdownload.hpp"
#include "cachefolder.hpp"
#include "gitoutput.hpp"
#include "gitprojects.hpp"
#include "history.hpp"
#include "packagelist.hpp"
#include "pkgscan.hpp"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <optional>
#include <utility>

/// The build recipe of a project, for the user to read before it is run.
struct RecipeReview {
    Q_GADGET
    QML_VALUE_TYPE(recipeReview)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString release MEMBER release FINAL)
    Q_PROPERTY(QString revision MEMBER revision FINAL)
    Q_PROPERTY(QStringList recipes MEMBER recipes FINAL)
    Q_PROPERTY(QString recipe MEMBER recipe FINAL)
    Q_PROPERTY(bool newest MEMBER newest FINAL)
    Q_PROPERTY(QString pkgbuild MEMBER pkgbuild FINAL)
    Q_PROPERTY(QList<pkgscan::ScriptFile> files MEMBER files FINAL)
    Q_PROPERTY(QList<pkgscan::Finding> findings MEMBER findings FINAL)
    Q_PROPERTY(QStringList hosts MEMBER hosts FINAL)
    Q_PROPERTY(QString installedVersion MEMBER installedVersion FINAL)
    Q_PROPERTY(QString changes MEMBER changes FINAL)
    Q_PROPERTY(QList<git::DiffRun> changeRuns MEMBER changeRuns FINAL)
    Q_PROPERTY(bool unchanged MEMBER unchanged FINAL)

 public:
    QString name;          ///< the repository without its owner; empty when there is nothing to review
    QString page;          ///< "github.com/owner/repo"
    QString release;
    QString revision;      ///< the commit of the release
    QStringList recipes;   ///< the ones to choose from, as SourceClient::choose() takes them
    QString recipe;        ///< the one that is shown
    bool newest = false;   ///< it builds the newest source code, whatever the release
    QString pkgbuild;
    QList<pkgscan::ScriptFile> files;  ///< scripts next to it that run on this computer
    QList<pkgscan::Finding> findings;
    QStringList hosts;                 ///< where it downloads from
    QString installedVersion;          ///< of the package this is an update of
    QString changes;                   ///< since the recipe of that package
    QList<git::DiffRun> changeRuns;
    bool unchanged = false;            ///< it is known that there are none
};

/// Builds packages from the source code of a project that carries a PKGBUILD.
///
/// The project is downloaded at one release and its recipe is shown. Once the user accepted it,
/// it is asked in a sandbox without network access what it makes and needs, what is missing is
/// installed from the repositories, and a Transaction builds it in a sandbox. The package that
/// comes out is then reviewed and installed like one that was downloaded, see GitClient.
///
/// The recipe a package was built from is kept, to show what an update changes in it.
class SourceClient : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    Q_PROPERTY(RecipeReview review READ review NOTIFY reviewChanged FINAL)
    /// Name of the project that is being downloaded; empty when none is.
    Q_PROPERTY(QString subject READ subject NOTIFY subjectChanged FINAL)
    /// The accepted recipe is being looked into.
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged FINAL)
    /// Why the recipe that is shown cannot be built; empty when that is not known.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged FINAL)
    /// Why a project could not be downloaded.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged FINAL)

 public:
    /// What the recipe that is a file of the release is called in `recipes`.
    static constexpr QLatin1StringView RELEASE_RECIPE{":release"};

    struct Request {
        appimage::Source source;
        QString release;
        bool preReleases = false;
        std::optional<appimage::Asset> asset;  ///< a PKGBUILD among the files of the release
        QString recipe;                        ///< the one to show first, if it is there
        QString package;                       ///< the installed package this is an update of
        QString version;                       ///< of that
    };

    explicit SourceClient(const PackageList* packages, QObject* parent = nullptr);

    RecipeReview review() const { return m_review; }
    QString subject() const { return m_subject; }
    bool checking() const { return m_checking; }
    QString problem() const { return m_problem; }
    QString error() const { return m_error; }

    /// While `held`, a build of the review or what it needs is being run: it stays as it is.
    void setHeld(bool held) { m_held = held; }
    /// Downloads the project for a review.
    void fetch(const Request& request);
    /// Goes on after what needsPackages() asked for was installed.
    void resume();
    /// The arguments for bubblewrap that build the accepted recipe in a new folder.
    QStringList startBuild();
    /// Collects the package of a build that succeeded; ends in packaged() or a `problem`.
    void collect();
    /// The package `name` was installed: keeps its recipe and ends the review.
    void installed(const QString& name);

    Q_INVOKABLE void stop();
    /// Shows another recipe of the project.
    Q_INVOKABLE void choose(const QString& recipe);
    /// The user read the recipe that is shown and wants it built.
    Q_INVOKABLE void accept();
    /// The recipe is not wanted: deletes what was downloaded.
    Q_INVOKABLE void end();
    Q_INVOKABLE void clearError();

 signals:
    void reviewChanged();
    /// `review` has a new project for the user to read.
    void reviewReady();
    void subjectChanged();
    void checkingChanged();
    void problemChanged();
    void errorChanged();
    /// What was done, or could not be, for the history.
    void done(const HistoryRun& run);
    /// These packages of the repositories have to be installed first.
    void needsPackages(const QStringList& names);
    /// `name` can be built with startBuild().
    void readyToBuild(const QString& name);
    /// The package that was built.
    void packaged(const QString& path, const QByteArray& sha256, const gitprojects::Package& package);

 private:
    /// Ends what runs in the background. Its answers are not listened to any more.
    void endJob();
    void newJob();
    /// `then`, unless the job of now has ended by then.
    template <typename T>
    std::function<void(const T&)> answer(std::function<void(const T&)> then) {
        return [this, run = m_run, then = std::move(then)](const T& result) {
            if (run == m_run) {
                then(result);
            }
        };
    }
    void setSubject(const QString& subject);
    void setChecking(bool checking);
    void setProblem(const QString& problem);
    /// Ends the download with `error`.
    void fail(const QString& error);
    void onCloned();
    void fetchAsset();
    void show();
    /// The folder of the PKGBUILD `recipe` and its place below that of everything that belongs to it.
    struct Place {
        QString root;
        QString directory;
    };
    Place place(const QString& recipe) const;
    void askOutline();
    void readOutline(const QString& srcinfo);
    /// Goes on with `next` when nothing of `depends` has to be installed.
    void require(const QStringList& depends, const std::function<void()>& next);
    QString keptRecipe(const QString& package) const;

    const PackageList* m_packages;
    CacheFolder m_cache{QStringLiteral("sources")};
    int m_count = 0;  ///< of folders in it
    QObject* m_job = nullptr;  ///< what runs in the background belongs to it, and ends with it
    int m_run      = 0;        ///< number of that
    AssetDownload m_download;
    Request m_request;
    QString m_folder;  ///< of the project under review
    QString m_work;    ///< of its last build
    RecipeReview m_review;
    QStringList m_asked;  ///< what needsPackages() asked for last
    QString m_subject;
    QString m_problem;
    QString m_error;
    bool m_checking = false;
    bool m_held     = false;
};
