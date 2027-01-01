pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

ScrollPage {
    id: root

    inset: inDialog ? 0 : Look.pagePadding - 8
    sidePadding: inDialog ? 0 : Look.pagePadding

    // The search result this page was opened with.
    required property aurPackage item
    // The packages to review one after the other: the ones this page was opened for, then
    // the AUR packages they need. Nothing is built before the last one was reviewed or skipped.
    property list<aurPackage> queue
    // Resolving dependencies can turn a single request into a longer queue.
    property bool singleRequest: false
    // Opened by "Review and update all".
    property bool updates: false
    property int position: 0
    property list<string> accepted
    // Why the accepted packages cannot be built, if they cannot.
    property string blocked
    readonly property bool queued: queue.length > 1
    readonly property bool last: position >= queue.length - 1

    signal back
    signal openPackage(string name)

    // Fresh RPC data once it arrives, the search result until then.
    readonly property aurPackage info: Backend.aur.details.name === item.name ? Backend.aur.details : item
    readonly property bool ready: Backend.aur.pkgbuild.length > 0 && !Backend.aur.loadingDetails
    // An update shows what changed in every file since the installed version: reading
    // that is enough, the rest is what was trusted before.
    readonly property bool changesOnly: Backend.aur.changes.length > 0
    readonly property bool pending: Backend.pendingCount > 0 && Backend.isAurPending(info.name)
    /// Opened to build what it was given, from the queue or the updates, and not just to look.
    property bool applying: false
    /// Looking at a package that is not installed: nothing is built from here.
    readonly property bool browsing: !applying && !info.installed
    /// Where the confirmation goes instead of below what is to be read.
    property Item confirmIn: null

    PackageRelations {
        id: relations
        name: root.info.installed ? root.info.name : ""
        revision: Backend.revision
    }

    component Paragraph: CopyText {
        color: Look.textMuted
    }

    component FileSection: Column {
        id: section

        required property string name
        required property string note
        property alias text: codeView.text
        property alias marks: codeView.marks
        property alias minimumHeight: codeView.minimumHeight
        property alias numbered: codeView.numbered
        property alias runs: codeView.runs
        readonly property alias view: codeView
        default property alias overlay: codeView.data

        spacing: 10

        SectionTitle {
            text: section.name
        }

        Paragraph {
            width: section.width
            text: section.note
        }

        CodeView {
            id: codeView
            width: section.width
            accessibleName: section.name
        }
    }

    spacing: 20

    Component.onCompleted: {
        applying = queue.length > 0
        if (!applying) {
            queue = [item]
        }
        singleRequest = queue.length === 1
        Backend.aur.loadDetails(item.name, item.pkgbase, item.upgradable)
        Backend.aur.resolve(queue.map(entry => entry.name))
    }

    // AUR packages that the queue needs are reviewed as well, after the ones asked for.
    Connections {
        target: Backend.aur
        function onPlanChanged() {
            if (Backend.aur.resolving) {
                return
            }
            const known = root.queue.map(entry => entry.name)
            const extra = Backend.aur.plan.filter(entry => !known.includes(entry.name))
            if (extra.length > 0) {
                root.queue = root.queue.concat(extra)
            }
        }
    }

    // The queue is used up once its packages were built: return to where it was started. Another
    // page may be on top by then, as the window can be used while they are built.
    property bool built: false
    function backIfBuilt(): void {
        if (built && StackView.view !== null && StackView.view.currentItem === root) {
            back()
        }
    }
    StackView.onActivating: Qt.callLater(backIfBuilt)
    Connections {
        target: Backend.transaction
        enabled: !root.inDialog && root.queued && root.last
        function onFinished(success: bool) {
            if (success && Backend.transaction.kind === Transaction.AurInstall) {
                root.built = true
                root.backIfBuilt()
            }
        }
    }

    // Moves on in the queue, with or without the current package.
    function advance(accept: bool) {
        if (accept) {
            Backend.aur.accept(item.name)
        }
        const names = accept ? accepted.concat([item.name]) : accepted
        blocked = ""
        if (!last) {
            accepted = names
            position += 1
            reviewBox.checked = false
            item = queue[position]
            Backend.aur.loadDetails(item.name, item.pkgbase, item.upgradable)
            contentY = 0
        } else if (names.length > 0) {
            blocked = Backend.aur.blockedReason(names)
            if (blocked.length === 0) {
                Backend.installManyFromAur(names)
            }
        } else {
            back()
        }
    }

    function marksFor(file: string): list<finding> {
        return Backend.aur.findings.filter(f => f.file === file && f.line > 0)
    }

    function viewOf(file: string): CodeView {
        if (file === "PKGBUILD") {
            return pkgbuild.view
        }
        for (let i = 0; i < fileViews.count; ++i) {
            const section = fileViews.itemAt(i) as FileSection
            if (section && section.name === file) {
                return section.view
            }
        }
        return null
    }

    // Scrolls the listing to the line a finding refers to.
    function reveal(file: string, line: int) {
        const view = viewOf(file)
        if (view === null || line <= 0) {
            return
        }
        const y = view.mapToItem(contentItem, 0, view.lineY(line)).y
        contentY = Math.max(0, Math.min(y - height / 3, contentHeight - height))
    }

    DetailsHero {
        width: parent.width
        compact: root.inDialog
        spacing: root.spacing
        status: root.queued ? qsTr("Package %1 of %2").arg(root.position + 1).arg(root.queue.length) : ""
        onBack: root.back()
        iconName: root.item.name
        title: root.info.name
        summary: root.info.description
        source: "aur"
        lookFor: root.inDialog ? "" : root.info.name
        lookAt: root.info.url
        link: root.info.pageUrl
        linkText: qsTr("AUR page")
        // an update to newer source code names no version of the AUR: that one is older
        byline: (root.info.newSource ? "" : root.info.upgradable ? root.info.installedVersion + " → " : root.info.installed ? qsTr("Installed") + " · " : "")
            + qsTr("%1 · %n vote(s)", "", root.info.votes)
                .arg(root.info.newSource ? qsTr("%1 → newest commit").arg(root.info.installedVersion) : root.info.version)
            + " · " + (root.info.maintainer.length > 0 ? root.info.maintainer : qsTr("orphaned"))
            + (Backend.aur.revision.length > 0 ? " · " + qsTr("revision %1").arg(Backend.aur.revision.substring(0, 7)) : "")

        PillButton {
            visible: root.info.inRepos
            text: qsTr("Open from the repositories")
            onClicked: root.openPackage(root.info.name)
        }

        PillButton {
            visible: root.info.installed && !root.applying && !root.queued && relations.menuEntry.length > 0
            implicitWidth: 150
            size: "large"
            text: qsTr("Launch")
            onClicked: Backend.launch(relations.menuEntry)
        }

        PillButton {
            visible: root.info.installed && !root.applying
            implicitWidth: 150
            tone: "danger"
            text: root.pending ? qsTr("Will be removed") : qsTr("Remove")
            onClicked: Backend.toggleAurPending(root.info)
        }

        PillButton {
            visible: root.browsing && !root.info.inRepos
            implicitWidth: 150
            size: "large"
            tone: root.pending ? "soft" : "primary"
            text: root.pending ? qsTr("Will be installed") : qsTr("Install")
            onClicked: Backend.toggleAurPending(root.info)
        }
    }

    UpdatePaceButton {
        visible: root.info.installed && !root.info.inRepos && !root.applying && !root.inDialog
        pkgName: root.item.name
    }

    CopyText {
        visible: root.browsing && !root.info.inRepos
        width: parent.width
        text: qsTr("Install puts the package in the queue. You confirm that you trust its files when you apply the queue.")
        font.pixelSize: Look.fontBody
        muted: true
    }

    Notice {
        width: parent.width
        text: root.item.neededBy.length > 0
            ? qsTr("%1 needs this package. It is built from the AUR as well, so it is reviewed like the others.").arg(root.item.neededBy.join(", "))
            : Backend.aur.resolving ? qsTr("Checking which other AUR packages are needed…")
            : root.position === 0 && Backend.aur.planCount > 0
            ? qsTr("Other AUR packages are needed and are built first: %1. You will review each of them before anything is built.").arg(Backend.aur.plan.map(entry => entry.name).join(", "))
            : ""
    }

    Notice {
        width: parent.width
        tone: Notice.Danger
        text: Backend.aur.problems.join("\n")
    }

    Notice {
        width: parent.width
        text: root.info.inRepos ? qsTr("A package with this name is available in the repositories. Install that one instead.") : ""
    }

    Notice {
        width: parent.width
        tone: Notice.Warning
        text: !Backend.paruAvailable ? qsTr("Install “paru” to build AUR packages.")
            : root.info.outOfDate ? qsTr("This package is flagged as out of date by AUR users.") : ""

        PillButton {
            visible: !Backend.paruAvailable
            text: qsTr("Install paru")
            onClicked: Backend.install("paru")
        }
    }

    Column {
        visible: root.info.depends.length + root.info.makeDepends.length > 0
        width: parent.width
        spacing: 6

        Paragraph {
            visible: root.info.depends.length > 0
            width: parent.width
            text: qsTr("Depends on: %1").arg(root.info.depends.join(", "))
        }

        Paragraph {
            visible: root.info.makeDepends.length > 0
            width: parent.width
            text: qsTr("Needed to build: %1").arg(root.info.makeDepends.join(", "))
        }
    }

    Column {
        id: checks
        visible: Backend.aur.pkgbuild.length > 0
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Things to check")
        }

        Paragraph {
            width: checks.width
            text: Backend.aur.findingCount > 0
                ? (root.changesOnly
                    ? qsTr("An automatic check marked the points below. It only knows common tricks and cannot tell you that a package is safe, so read the changes as well.")
                    : qsTr("An automatic check marked the points below. It only knows common tricks and cannot tell you that a package is safe, so read the script as well."))
                : (root.changesOnly
                    ? qsTr("The automatic check found nothing unusual. It only knows common tricks and cannot tell you that a package is safe, so still read the changes.")
                    : qsTr("The automatic check found nothing unusual. It only knows common tricks and cannot tell you that a package is safe, so still read the script."))
        }

        Card {
            visible: Backend.aur.findingCount > 0
            width: checks.width
            height: findingList.height

            FindingList {
                id: findingList
                width: checks.width
                findings: Backend.aur.findings
                onReveal: (file, line) => root.reveal(file, line)
            }
        }

        Paragraph {
            visible: Backend.aur.sourceHosts.length > 0
            width: checks.width
            text: qsTr("Downloads its sources from: %1").arg(Backend.aur.sourceHosts.join(", "))
        }

        Paragraph {
            visible: Backend.aur.downloads.length > 0
            width: checks.width
            text: qsTr("See what VirusTotal knows about these downloads. It opens virustotal.com with their checksum, and no file is sent:")
        }

        Flow {
            visible: Backend.aur.downloads.length > 0
            width: checks.width
            spacing: 8

            Repeater {
                model: Backend.aur.downloads

                Chip {
                    required property recipeDownload modelData

                    small: true
                    text: modelData.name.length > 48 ? modelData.name.substring(0, 32) + "…" + modelData.name.slice(-14) : modelData.name
                    Accessible.role: Accessible.Link
                    Accessible.name: qsTr("See what VirusTotal knows about %1").arg(modelData.name)
                    onClicked: Backend.openVirusTotal(modelData.sha256)
                }
            }
        }
    }

    Column {
        id: review
        width: parent.width
        spacing: 10

        FileSection {
            visible: root.changesOnly
            width: review.width
            name: qsTr("Changes since version %1").arg(root.info.installedVersion)
            note: qsTr("What changed in this package since the version you have installed. Only the recipe is compared: the source code it downloads can change without showing up here.")
            text: Backend.aur.changes
            runs: Backend.aur.changeRuns
            numbered: false
        }

        Notice {
            width: review.width
            text: Backend.aur.changesNote
        }

        // where the confirmation goes when only the changes need reading
        Column {
            id: earlyConfirm
            visible: root.changesOnly && root.confirmIn === null
            width: review.width
            bottomPadding: 20
        }

        FileSection {
            id: pkgbuild
            width: review.width
            name: "PKGBUILD"
            note: root.changesOnly
                ? qsTr("The whole script as it is now, for reference. Only the changes above are new since version %1.").arg(root.info.installedVersion)
                : qsTr("This script runs on your machine when the package is built. Read it before you continue.")
            text: Backend.aur.pkgbuild
            marks: root.marksFor("PKGBUILD")
            minimumHeight: 120

            BusyIndicator {
                anchors.centerIn: parent
                visible: Backend.aur.loadingDetails && Backend.aur.pkgbuild.length === 0
                running: visible
            }

            Paragraph {
                anchors.centerIn: parent
                visible: !Backend.aur.loadingDetails && Backend.aur.pkgbuild.length === 0
                text: qsTr("The PKGBUILD could not be loaded, so this package cannot be installed from here.")
            }
        }

        // Install scriptlets, hooks and units run on the machine as well, some of them as root.
        Repeater {
            id: fileViews
            model: Backend.aur.files

            FileSection {
                required property scriptFile modelData

                width: review.width
                topPadding: 8
                name: modelData.name
                note: modelData.name.endsWith(".install")
                    ? qsTr("This script runs as administrator when the package is installed, updated or removed.")
                    : qsTr("This file is installed with the package and can start programs.")
                text: modelData.text
                marks: root.marksFor(modelData.name)
            }
        }

        // after the whole recipe, or under the changes when they are all there is to read
        Column {
            id: confirmation
            visible: !root.browsing
            parent: root.confirmIn !== null ? root.confirmIn : root.changesOnly ? earlyConfirm : review
            width: parent !== null ? parent.width : 0
            spacing: 10

            ReviewCheckBox {
                id: reviewBox
                visible: !root.info.inRepos
                enabled: root.ready
                text: root.changesOnly ? qsTr("I have read the changes and trust them")
                    : Backend.aur.fileCount > 0 ? qsTr("I have read the PKGBUILD and the files above, and trust them")
                    : qsTr("I have read the PKGBUILD and trust it")
            }

            Notice {
                width: confirmation.width
                tone: Notice.Danger
                text: root.blocked
            }

            Row {
                spacing: 12

                PillButton {
                    implicitWidth: Math.max(190, implicitContentWidth + 36)
                    size: "large"
                    visible: !root.info.inRepos
                    enabled: Backend.paruAvailable && reviewBox.checked && root.ready && (!root.last || !Backend.aur.resolving)
                    tone: Backend.aur.dangerous ? "danger" : "primary"
                    text: !root.last ? qsTr("Next package")
                        : root.queued ? (root.updates ? qsTr("Build and update %n package(s)", "", root.accepted.length + 1)
                            : qsTr("Build and install %n package(s)", "", root.accepted.length + 1))
                        : root.info.upgradable ? qsTr("Build and update")
                        : root.info.installed ? qsTr("Rebuild and reinstall") : qsTr("Build and install")
                    onClicked: root.advance(true)
                }

                PillButton {
                    size: "large"
                    visible: root.queued
                    enabled: !root.last || Backend.paruAvailable || root.accepted.length === 0
                    tone: "soft"
                    text: !root.last ? qsTr("Skip this package")
                        : root.accepted.length === 0 ? qsTr("Skip")
                        : root.updates ? qsTr("Skip and update %n package(s)", "", root.accepted.length)
                        : qsTr("Skip and install %n package(s)", "", root.accepted.length)
                    onClicked: root.advance(false)
                }
            }
        }
    }
}
