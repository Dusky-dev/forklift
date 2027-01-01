// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "arguments.hpp"
#include "backend.hpp"
#include "console.hpp"
#include "picklist.hpp"

#include <QObject>

#include <functional>

namespace terminal {

/// Carries out `command` and returns the exit code of the program.
int run(const Command& command);

/// Does in a terminal what the window does: it puts things into the queue of the Backend, or picks
/// updates, runs the same steps in the same order, and asks where the window would show a dialog.
/// So the malware scan, the reviews and the history are those of the window.
///
/// Each function waits for what it started, in an event loop of its own, which needs one around it.
class Session : public QObject {
 public:
    Session(Backend& backend, const Console& console);

    /// Returns the exit code.
    int perform(const Command& command);

 private:
    /// Something that was found and could be installed.
    struct Hit {
        QString source;
        QString id;  ///< what to call it after the source: "extra/gimp"
        QString version;
        QString summary;
        bool installed = false;
    };
    struct Results {
        QList<Hit> hits;  ///< by source, in each the best first
        bool complete = true;
    };
    /// One line of the list of updates.
    struct Update {
        QString kind;  ///< "repository", "flatpak", "python", "git" or "aur"
        QString key;   ///< what its client knows it by
        QString name;
        QString source;  ///< for display
        QString from;
        QString to;
        bool chosen = true;
        QString waits = {};  ///< the day it is due, for an app that is only updated every few days
    };
    struct Removal {
        QString source;
        QString key;
        QString name;
        QString detail;
        std::function<bool()> queue;  ///< puts it into the queue, or removes it at once what has none
    };

    /// Waits until `done`; throws Interrupted.
    void waitFor(const std::function<bool()>& done);
    void waitForPackages();

    /// Asks every source and waits for the answers.
    Results search(const QString& query);
    /// What the sources know about `query` right now.
    Results collect(const QString& query);
    void show(const Results& results, bool numbered);
    bool find(const QString& query);
    bool printSearch(const QString& query);

    bool install(const QStringList& names);
    bool queueFromRepository(const Target& target);
    bool queueFlatpak(const QString& id);
    bool queuePython(const QString& name);
    /// Looks the project up, lets the user pick what to install of it and does so.
    bool installFromProject(const QString& link);

    bool remove(const QStringList& names);
    QList<Removal> removalsOf(const Target& target);

    QList<Update> lookForUpdates();
    void printUpdates(const QList<Update>& updates, bool ticks) const;
    bool listUpdates();
    bool update(const QStringList& names);
    bool runUpdates(const QList<Update>& updates);

    /// What the queue holds, step by step: the repositories, Flatpak, Python, then the AUR.
    bool applyQueue();
    /// Reviews AUR packages one after the other, with those they need, and builds what was accepted.
    bool reviewAur(const QList<AurPackage>& packages);
    enum class Verdict : std::uint8_t { Accept, Skip, Quit };
    /// Shows what the check of a recipe found and asks; `text` is what there is to read.
    Verdict review(const QList<pkgscan::Finding>& findings, const QStringList& hosts, const QString& text, const QString& question);
    void printFindings(const QList<pkgscan::Finding>& findings) const;
    [[nodiscard]] QString recipeText(const QString& changes, const QList<git::DiffRun>& runs, const QString& installed, const QString& pkgbuild,
        const QList<pkgscan::ScriptFile>& files, const QList<pkgscan::Finding>& findings) const;

    /// Shows the plan of the prepared operation, asks unless `agreed`, runs it and prints its output.
    bool runTransaction(bool agreed = false);
    void printPlan() const;
    /// Asks whether to go on with the plan that is shown, or to change its add-ons.
    bool confirmPlan();

    /// Answers what the clients for projects ask until `done`: reviews, choices and operations.
    bool followProjects(const std::function<bool()>& done);
    bool projectsBusy() const;
    bool reviewPackage();
    bool reviewRecipe();
    bool pickPrograms();

    /// The menu, until the user leaves it.
    bool menu();
    /// These return whether they left something on the screen to read.
    bool menuInstall();
    bool menuRemove(bool orphans);
    bool menuHistory();
    QStringList choose(Picker& picker);

    bool needSource(bool enabled, const QString& name) const;
    /// Lets the user tick and untick entries until they are content. False to cancel.
    bool pick(const std::function<void()>& show, qsizetype count, const std::function<void(int)>& toggle, const QString& question);

    Backend& m_backend;
    const Console& m_console;
    std::optional<bool> m_result;  ///< of the operation that ended last
    bool m_recipeAccepted = false;
    bool m_choosing       = false;  ///< a list has the whole terminal
    QStringList m_held;             ///< what is to be said once it is gone
};

}  // namespace terminal
