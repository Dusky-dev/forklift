pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

ApplicationWindow {
    id: root

    // "home", "browse", "installed", "updates", "history", "pending", "aur", "flatpak", "appimage", "git", "python" or "settings"
    property string section: "home"

    // History for the back and forward buttons. Pages on top of a section live in the
    // StackView (so the list below keeps its scroll position); `trail` remembers how each
    // one was opened, `visited` the sections seen before, and `undone` what Back left.
    property list<var> trail
    property list<string> visited
    property list<var> undone
    readonly property bool canGoBack: !welcoming && (stack.depth > 1 || visited.length > 0)
    readonly property bool canGoForward: !welcoming && undone.length > 0
    // The AUR client holds one review, even when a repository page covers it.
    readonly property bool hasAurReview: trail.some(page => page.component === aurDetailsPage)

    function show(name: string): void {
        if (name !== section) {
            visited.push(section);
            if (visited.length > 50)
                visited.shift();
        }
        undone = [];
        showSection(name);
    }

    function showSection(name: string): void {
        section = name;
        trail = [];
        // what was looked for elsewhere is rarely what one wants to put back
        if (!searchable(name) || name === "history")
            search.text = "";
        stack.replace(null, pageFor(name));
    }

    // The settings, at the switches a page that is turned off sends the user to.
    function showSources(): void {
        show("settings");
        // once the new page has been laid out
        Qt.callLater(() => {
            const page = stack.currentItem as SettingsPage;
            if (page !== null)
                page.revealSources();
        });
    }

    function pageFor(name: string): Component {
        switch (name) {
        case "browse": return browsePage;
        case "installed": return installedPage;
        case "updates": return updatesPage;
        case "history": return historyPage;
        case "pending": return pendingPage;
        case "aur": return aurPage;
        case "flatpak": return flatpakPage;
        case "appimage": return appImagePage;
        case "git": return gitPage;
        case "python": return pythonPage;
        case "settings": return settingsPage;
        default: return homePage;
        }
    }

    // The walkthrough of the settings: on the first start, unless a file is waiting to be added,
    // and from the settings.
    property bool welcoming: false

    function startWelcome(): void {
        welcoming = true;
        welcomePage.start();
    }

    function finishWelcome(): void {
        welcoming = false;
        Backend.finishWalkthrough();
        showSection("home");
    }

    // Sections with a list that the search field filters.
    function searchable(name: string): bool {
        return name === "browse" || name === "installed" || name === "history" || name === "aur" || name === "flatpak" || name === "python";
    }

    // A source that is turned off in the settings has no tab.
    function sourceOn(name: string): bool {
        switch (name) {
        case "aur": return Backend.aurEnabled;
        case "flatpak": return Backend.flatpakEnabled;
        case "appimage": return Backend.appImagesEnabled;
        case "git": return Backend.gitEnabled;
        case "python": return Backend.pythonEnabled;
        default: return true;
        }
    }

    // Back and forward must not lead to a tab that is gone.
    function forgetHiddenSources(): void {
        const kept = visited.filter(name => sourceOn(name));
        visited = kept.filter((name, i) => name !== (i + 1 < kept.length ? kept[i + 1] : section));
        undone = [];
    }

    Connections {
        target: Backend
        function onLoadingChanged(): void { root.continueSteps(); }
        function onAurEnabledChanged(): void {
            root.forgetHiddenSources();
            if (!Backend.aurEnabled)
                aurReview.end();
        }
        function onFlatpakEnabledChanged(): void { root.forgetHiddenSources(); }
        function onAppImagesEnabledChanged(): void { root.forgetHiddenSources(); }
        function onGitEnabledChanged(): void { root.forgetHiddenSources(); }
        function onPythonEnabledChanged(): void { root.forgetHiddenSources(); }
    }

    function badge(name: string): int {
        switch (name) {
        // the number of updates stands on this tab only
        case "updates": return Backend.updateCount + Backend.aur.updateCount + Backend.flatpak.updateCount
            + Backend.python.updateCount + Backend.gitUpdates.items.length;
        default: return 0;
        }
    }

    function openPage(component: Component, properties: var): void {
        undone = [];
        pushPage(component, properties);
    }

    function pushPage(component: Component, properties: var): void {
        if (component === aurDetailsPage && hasAurReview)
            return;
        if (component === aurDetailsPage && aurReview.active) {
            aurReview.hidden = false;
            showNotice(qsTr("Finish or cancel this review first."));
            return;
        }
        trail.push({"component": component, "properties": properties});
        stack.push(component, properties);
    }

    // What waits in the repositories goes first, in one operation, then the Flatpak apps and the Python
    // packages. The AUR
    // packages come last with their review. Each step starts once the one before it has worked out.
    readonly property bool operating: Backend.transaction.state !== Transaction.Idle && Backend.transaction.state !== Transaction.Finished
    // Nothing else is started meanwhile, though the window can be used.
    readonly property bool working: operating || steps.length > 0 || aurReview.active || Backend.gitUpdates.running
    // not between two steps, where it is off for a moment
    onWorkingChanged: Qt.callLater(endQueue)
    readonly property bool canApply: Backend.error.length === 0 && !working
    property list<string> steps
    // The step before has worked out; the next one waits until the package list was read again.
    property bool stepDone: false
    // What was ticked of the AUR on the Updates page, reviewed after the system update.
    property list<aurPackage> aurToUpdate

    // Reviews AUR packages in a window of their own. The AUR client holds one review, so a page
    // that shows a package of the AUR gives way.
    function reviewAur(items: list<aurPackage>, updates: bool): void {
        const first = trail.findIndex(page => page.component === aurDetailsPage);
        if (first >= 0) {
            trail = trail.slice(0, first);
            undone = [];
            stack.pop(stack.get(first), StackView.Immediate);
        }
        aurReview.start(items, updates);
        if (!root.active)
            root.alert(0);
    }

    function applyPending(): void {
        const todo = [];
        if (Backend.pendingInstall.length + Backend.pendingRemove.length > 0)
            todo.push("repositories");
        if (Backend.pendingFlatpak.length > 0)
            todo.push("flatpak");
        if (Backend.pendingPython.length > 0)
            todo.push("python");
        if (Backend.pendingAur.length > 0)
            todo.push("aur");
        steps = todo;
        Backend.beginQueue();
        nextStep();
    }

    // Where a package that came from a project can be installed again.
    function openProject(page: string): void {
        if (!Backend.gitEnabled) {
            Qt.openUrlExternally("https://" + page);
            return;
        }
        show("git");
        // once the new page has been laid out
        Qt.callLater(() => {
            const git = stack.currentItem as GitPage;
            if (git !== null)
                git.addProject("https://" + page);
        });
    }

    // The repositories first, then the Flatpak apps, the Python packages, the git projects and what was ticked of the AUR, one review after the other.
    function updateSelected(repositories: bool, items: list<aurPackage>, flatpak: bool, python: bool, git: bool): void {
        const todo = [];
        if (repositories)
            todo.push("upgrade");
        if (flatpak)
            todo.push("flatpakUpdates");
        if (python)
            todo.push("pythonUpdates");
        if (git)
            todo.push("gitUpdates");
        if (items.length > 0)
            todo.push("aurUpdates");
        aurToUpdate = items;
        steps = todo;
        Backend.beginQueue();
        nextStep();
    }

    function endQueue(): void {
        if (!working)
            Backend.endQueue();
    }

    function nextStep(): void {
        const step = steps[0];
        steps = steps.slice(1);
        if (step === "repositories")
            Backend.applyPending();
        else if (step === "upgrade")
            Backend.upgradeAll();
        else if (step === "flatpakUpdates" && !Backend.updateChosenFlatpaks())
            nextStep();
        else if (step === "pythonUpdates")
            Backend.updatePython(Backend.chosenPythonUpdates);
        else if (step === "gitUpdates")
            Backend.gitUpdates.updateChosen();
        else if (step === "aurUpdates")
            reviewAur(aurToUpdate, true);
        else if (step === "flatpak")
            Backend.applyPendingFlatpak();
        else if (step === "python")
            Backend.applyPendingPython();
        else if (step === "aur")
            reviewPendingAur();
        // it came to nothing
        if (["repositories", "upgrade", "pythonUpdates", "flatpak", "python"].includes(step) && Backend.transaction.state === Transaction.Idle)
            nextStep();
    }

    function reviewPendingAur(): void {
        const items = Backend.pendingAur;
        if (items.length > 0)
            reviewAur(items, false);
    }

    function continueSteps(): void {
        if (stepDone && !Backend.loading && Backend.transaction.state === Transaction.Idle) {
            stepDone = false;
            nextStep();
        }
    }

    Connections {
        target: Backend.transaction
        function onStateChanged(): void {
            const tx = Backend.transaction;
            // a package of a project is installed: one part of a step
            if (Backend.gitUpdates.running)
                return;
            if (tx.state === Transaction.Finished && !tx.success) {
                root.steps = [];
            } else if (tx.state === Transaction.Idle && root.steps.length > 0) {
                // Idle without a result: it was cancelled in the review
                root.stepDone = tx.success;
                if (tx.success)
                    root.continueSteps();
                else
                    root.steps = [];
            }
        }
    }

    // the window may be in the background by the time something needs the user
    Connections {
        target: Backend.transaction
        function onStateChanged(): void {
            const tx = Backend.transaction;
            if (!root.active && (tx.state === Transaction.Confirm || (tx.state === Transaction.Finished && !tx.success)))
                root.alert(0);
        }
    }

    Connections {
        target: Backend.gitUpdates
        function onFinished(stopped: bool): void {
            if (stopped)
                root.steps = [];
            else if (root.steps.length > 0)
                root.nextStep();
        }
    }

    function openPackage(name: string): void {
        openPage(detailsPage, {"pkgName": name});
    }

    function back(): void {
        if (!canGoBack)
            return;
        if (stack.depth > 1) {
            const page = trail.pop();
            if (page !== undefined)
                undone.push(page);
            stack.pop();
        } else if (visited.length > 0) {
            undone.push({"section": section});
            showSection(visited.pop());
        }
    }

    function forward(): void {
        if (!canGoForward)
            return;
        const step = undone.pop();
        if (step.section !== undefined) {
            visited.push(section);
            showSection(step.section);
        } else {
            pushPage(step.component, step.properties);
        }
    }

    // The page that scrolls up and down, for the keyboard: the page itself or the list in it.
    function pageScroller(): Flickable {
        if (welcoming)
            return welcomePage.scroller;
        const page = stack.currentItem;
        if (page === null || page as Flickable !== null)
            return page as Flickable;
        for (let i = 0; i < page.children.length; ++i) {
            const child = page.children[i] as Flickable;
            if (child !== null && child.visible && child.flickableDirection !== Flickable.HorizontalFlick)
                return child;
        }
        return null;
    }

    function scrollBottom(view: Flickable): real {
        return view.originY + view.contentHeight + view.bottomMargin - view.height;
    }

    function scrollPage(pages: int): void {
        const view = pageScroller();
        if (view === null || scrollBottom(view) <= view.originY)
            return;
        const step = Math.max(1, view.height - Math.max(60, Look.barInset));
        view.contentY = Math.max(view.originY, Math.min(view.contentY + pages * step, scrollBottom(view)));
    }

    // Moving through the controls with Tab must not leave the focus outside the visible
    // part of a page. A click does not scroll: what was clicked is on screen already.
    function reveal(item: Item): void {
        const control = item as Control;
        const field = item as TextField;
        const reason = control !== null ? control.focusReason : field !== null ? field.focusReason : Qt.OtherFocusReason;
        if (reason !== Qt.TabFocusReason && reason !== Qt.BacktabFocusReason)
            return;
        for (let ancestor = item.parent; ancestor !== null; ancestor = ancestor.parent) {
            const view = ancestor as Flickable;
            if (view === null || scrollBottom(view) <= view.originY)
                continue;
            const top = item.mapToItem(view.contentItem, 0, 0).y;
            const bottom = top + item.height;
            const bottomPad = 16 + Look.barSpace;
            if (top - 16 < view.contentY)
                view.contentY = Math.max(view.originY, top - 16);
            else if (bottom + bottomPad > view.contentY + view.height)
                view.contentY = Math.min(scrollBottom(view), bottom + bottomPad - view.height);
            return;
        }
    }

    Component.onCompleted: {
        // no binding: the file is handed out once and the walkthrough waits for the next start
        welcoming = Backend.walkthroughPending && !Backend.hasStartupFile;
        if (welcoming)
            welcomePage.start();
        if (Backend.hasStartupFile)
            show("appimage");
    }

    width: 1220
    height: 800
    minimumWidth: 760
    minimumHeight: 520 + windowFrame.titleBarHeight
    visible: true
    flags: Look.ownTitleBar ? Qt.Window | Qt.FramelessWindowHint : Qt.Window
    title: "Forklift"
    color: Look.windowClear

    // room for the title bar, which is not in here because dialogs would cover it
    header: Item {
        implicitHeight: windowFrame.titleBarHeight
    }

    WindowFrame {
        id: windowFrame
        window: root
    }

    // Paints what a see-through window does not. Keep it out from under the translucent sidebar.
    Rectangle {
        visible: root.color.a === 0
        x: Look.translucentAtStartup ? sidebar.width : 0
        width: root.width - x
        height: root.contentItem.height
        bottomLeftRadius: Look.translucentAtStartup ? 0 : bottomRightRadius
        bottomRightRadius: Look.cornerRadius(root.visibility)
        color: Look.window
        opacity: Look.backgroundOpacity
    }

    onActiveFocusItemChanged: if (activeFocusItem !== null) reveal(activeFocusItem)

    // Closing the window must not cut a running operation short.
    onClosing: close => {
        if (Backend.transaction.state === Transaction.Running) {
            close.accepted = false;
            quitDialog.open();
        }
    }

    Shortcut {
        sequences: [StandardKey.MoveToNextPage]
        onActivated: root.scrollPage(1)
    }
    Shortcut {
        sequences: [StandardKey.MoveToPreviousPage]
        onActivated: root.scrollPage(-1)
    }
    Shortcut {
        sequences: [StandardKey.Find, "Ctrl+K"]
        enabled: !root.welcoming
        onActivated: search.forceActiveFocus()
    }
    Shortcut {
        sequences: [StandardKey.Back]
        enabled: root.canGoBack
        onActivated: root.back()
    }
    Shortcut {
        sequences: [StandardKey.Forward]
        enabled: root.canGoForward
        onActivated: root.forward()
    }
    Shortcut {
        sequences: ["Escape"]
        enabled: root.canGoBack && stack.depth > 1
        onActivated: root.back()
    }

    Rectangle {
        id: sidebar
        width: 224
        height: root.contentItem.height
        color: Look.sidebar.alpha(Look.sidebar.a * Look.backgroundOpacity)
        bottomLeftRadius: Look.cornerRadius(root.visibility)

        // In a short window (a high scale factor on a small screen) the sidebar scrolls;
        // Settings stays below the sections instead of being drawn over them.
        Flickable {
            id: sidebarView
            anchors.fill: sidebar
            contentHeight: Math.max(height, nav.y + nav.height + 24 + footer.height)
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {}

            WheelScroll {}

            Row {
                id: brand
                x: 18
                y: 20
                spacing: 10

                Image {
                    width: 34
                    height: 34
                    source: "icons/forklift.png"
                    sourceSize: Qt.size(68, 68)
                }

                Column {
                    anchors.verticalCenter: brand.verticalCenter

                    PlainText {
                        text: "Forklift"
                        font.pixelSize: Look.fontTitle
                        font.weight: Font.Bold
                    }

                    Muted {
                        text: qsTr("Package Installer")
                        font.pixelSize: Look.fontSmall
                    }
                }
            }

            Column {
                id: nav
                // only to look at during the walkthrough
                enabled: !root.welcoming
                anchors.top: brand.bottom
                anchors.topMargin: 26
                x: 12
                width: sidebar.width - 24
                spacing: 4

                Repeater {
                    model: ListModel {
                        ListElement { name: "home"; label: qsTr("Discover"); glyph: "M3 10.5 12 3l9 7.5V20a1 1 0 0 1-1 1h-5v-6H9v6H4a1 1 0 0 1-1-1z" }
                        ListElement { name: "browse"; label: qsTr("Browse"); glyph: "M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z" }
                        ListElement { name: "installed"; label: qsTr("Installed"); glyph: "M12 3a9 9 0 1 0 0 18a9 9 0 0 0 0-18zM8 12l3 3l5-6" }
                        ListElement { name: "updates"; label: qsTr("Updates"); glyph: "M12 4v11M7 11l5 5l5-5M5 20h14" }
                        ListElement { name: "history"; label: qsTr("History"); glyph: "M4.5 8a9 9 0 1 1-1.4 5.5M4 3.5V8h4.5M12 7.5V12l3.5 2" }
                        ListElement { name: "aur"; label: qsTr("AUR"); glyph: "M12 3 20 7.5v9L12 21l-8-4.5v-9zM4 7.5 12 12l8-4.5M12 12v9" }
                        ListElement { name: "flatpak"; label: qsTr("Flatpak"); glyph: "M4 8l8-4l8 4v8l-8 4l-8-4zM4 8l8 4l8-4M12 12v8M8 6l8 4" }
                        ListElement { name: "appimage"; label: qsTr("AppImage"); glyph: "M5 4h14a1 1 0 0 1 1 1v14a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1zM12 8v8M8 12h8" }
                        ListElement { name: "git"; label: qsTr("Git"); glyph: "M7 8.5v7M7 8.5a2 2 0 1 0 0-4a2 2 0 0 0 0 4zM7 19.5a2 2 0 1 0 0-4a2 2 0 0 0 0 4zM17 8.5a2 2 0 1 0 0-4a2 2 0 0 0 0 4zM17 8.5c0 4-4 4-8.5 5" }
                        ListElement { name: "python"; label: qsTr("Python"); glyph: "M8 5l-5 7l5 7M16 5l5 7l-5 7M13.5 4l-3 16" }
                    }

                    NavButton {
                        required property string name
                        required property string label
                        required glyph

                        width: nav.width
                        // an AppImage opened with the program shows its page even when it is off
                        visible: root.sourceOn(name) || current
                        text: label
                        current: root.section === name && !root.welcoming
                        badge: root.badge(name)
                        onClicked: root.show(name)
                    }
                }
            }

            Column {
                id: footer
                enabled: !root.welcoming
                anchors.bottom: parent.bottom
                x: nav.x
                width: nav.width
                bottomPadding: 16
                spacing: 10

                NavButton {
                    width: footer.width
                    text: qsTr("Settings")
                    glyph: "M4 7h9M17 7h3M4 17h3M11 17h9M15 4.5v5M9 14.5v5"
                    current: root.section === "settings" && !root.welcoming
                    onClicked: root.show("settings")
                }

                CopyLine {
                    x: 6
                    text: qsTr("Version %1").arg(Qt.application.version)
                    font.pixelSize: Look.fontSmall
                    muted: true
                }
            }
        }
    }

    Item {
        id: topBar
        visible: !root.welcoming
        x: sidebar.width
        width: root.width - sidebar.width
        height: 68

        SearchField {
            id: search
            x: Look.pagePadding
            anchors.verticalCenter: topBar.verticalCenter
            width: Math.min(topBar.width - 2 * Look.pagePadding, 520)
            placeholderText: root.section === "history" ? qsTr("Search the history") : root.section === "aur" ? qsTr("Search the AUR")
                : root.section === "flatpak" ? qsTr("Search Flatpak apps")
                : root.section === "python" ? qsTr("Search Python packages") : qsTr("Search apps and packages")
            Accessible.name: placeholderText

            // the searchable pages bind their query to the text
            onTextEdited: {
                root.undone = [];
                if (stack.depth > 1) {
                    root.trail = [];
                    stack.pop(null);
                }
                if (!root.searchable(root.section))
                    root.show("browse");
            }
        }

        BusyIndicator {
            anchors.right: topBar.right
            anchors.rightMargin: Look.pagePadding
            anchors.verticalCenter: topBar.verticalCenter
            width: 26
            height: 26
            visible: Backend.loading
            running: visible
        }
    }

    StackView {
        id: stack
        visible: !root.welcoming
        x: sidebar.width
        y: topBar.height
        width: root.width - sidebar.width
        height: root.contentItem.height - topBar.height
        initialItem: homePage
        clip: true

        readonly property Transition fadeIn: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 140 }
        }
        readonly property Transition fadeOut: Transition {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 100 }
        }

        pushEnter: fadeIn
        pushExit: fadeOut
        popEnter: fadeIn
        popExit: fadeOut
        replaceEnter: fadeIn
        replaceExit: fadeOut
    }

    Component {
        id: homePage
        HomePage {
            onOpenPackage: name => root.openPackage(name)
            onBrowse: root.show("browse")
            onShowUpdates: root.show("updates")
            onOpenPython: key => root.openPage(pythonDetailsPage, {"key": key})
            onOpenEnvironment: key => root.openPage(pythonEnvironmentPage, {"key": key})
            onOpenAppImages: root.show("appimage")
            onOpenGit: root.show("git")
        }
    }
    Component {
        id: browsePage
        BrowsePage {
            query: search.text
            onOpenPackage: name => root.openPackage(name)
            onOpenAur: item => root.openPage(aurDetailsPage, {"item": item})
            onShowAllAur: root.show("aur")
        }
    }
    Component {
        id: installedPage
        BrowsePage {
            installedOnly: true
            query: search.text
            onOpenPackage: name => root.openPackage(name)
        }
    }
    Component {
        id: updatesPage
        UpdatesPage {
            canUpdate: !root.working
            onOpenAur: item => root.openPage(aurDetailsPage, {"item": item})
            onUpdateSelected: (repositories, items, flatpak, python, git) => root.updateSelected(repositories, items, flatpak, python, git)
            onOpenFlatpak: appId => root.openPage(flatpakDetailsPage, {"appId": appId, "copy": ""})
            onOpenAppImages: root.show("appimage")
            onOpenPython: key => root.openPage(pythonDetailsPage, {"key": key})
            onOpenEnvironment: key => root.openPage(pythonEnvironmentPage, {"key": key})
            onOpenGit: root.show("git")
            onOpenPackage: name => root.openPackage(name)
        }
    }
    Component {
        id: pendingPage
        PendingPage {
            canApply: root.canApply
            onOpenPackage: name => root.openPackage(name)
            onOpenAur: item => root.openPage(aurDetailsPage, {"item": item})
            onOpenFlatpak: (appId, copy) => root.openPage(flatpakDetailsPage, {"appId": appId, "copy": copy})
            onOpenEnvironment: key => root.openPage(pythonEnvironmentPage, {"key": key})
            onOpenPython: key => root.openPage(pythonDetailsPage, {"key": key})
            onApply: root.applyPending()
        }
    }
    Component {
        id: historyPage
        HistoryPage {
            query: search.text
            onOpenRun: run => root.openPage(historyRunPage, {"run": run})
        }
    }
    Component {
        id: historyRunPage
        HistoryRunPage {
            onBack: root.back()
            onOpenPackage: name => root.openPackage(name)
            onOpenFlatpak: appId => root.openPage(flatpakDetailsPage, {"appId": appId, "copy": ""})
            onOpenProject: page => root.openProject(page)
        }
    }
    Component {
        id: aurPage
        AurPage {
            query: search.text
            onOpenSettings: root.showSources()
            onOpenAur: item => root.openPage(aurDetailsPage, {"item": item})
            canReview: !root.working
            onReviewAll: items => root.reviewAur(items, true)
        }
    }
    Component {
        id: flatpakPage
        FlatpakPage {
            query: search.text
            onOpenSettings: root.showSources()
            onOpenApp: (appId, copy) => root.openPage(flatpakDetailsPage, {"appId": appId, "copy": copy})
        }
    }
    Component {
        id: flatpakDetailsPage
        FlatpakDetailsPage {
            onBack: root.back()
        }
    }
    Component {
        id: appImagePage
        AppImagePage {
            onOpenSettings: root.showSources()
        }
    }
    Component {
        id: gitPage
        GitPage {
            onOpenSettings: root.showSources()
            onOpenPackage: name => root.openPackage(name)
        }
    }
    Component {
        id: gitPackagePage
        GitPackagePage {
            onBack: root.back()
        }
    }

    Connections {
        target: Backend.git

        function onReviewReady(): void {
            root.openPage(gitPackagePage, {});
        }
    }
    Component {
        id: gitRecipePage
        GitRecipePage {
            onBack: root.back()
        }
    }

    Connections {
        target: Backend.source

        function onReviewReady(): void {
            root.openPage(gitRecipePage, {});
        }
    }
    Component {
        id: pythonPage
        PythonPage {
            query: search.text
            onOpenSettings: root.showSources()
            onOpenPackage: key => root.openPage(pythonDetailsPage, {"key": key})
            onOpenUpdates: root.show("updates")
            onOpenEnvironments: root.openPage(pythonEnvironmentsPage, {})
            onOpenEnvironment: key => root.openPage(pythonEnvironmentPage, {"key": key})
        }
    }
    Component {
        id: pythonEnvironmentsPage
        PythonEnvironmentsPage {
            onBack: root.back()
            onOpenEnvironment: key => root.openPage(pythonEnvironmentPage, {"key": key})
        }
    }
    Component {
        id: pythonEnvironmentPage
        PythonEnvironmentPage {
            onBack: root.back()
        }
    }
    Component {
        id: pythonDetailsPage
        PythonDetailsPage {
            onBack: root.back()
            onOpenPackage: key => root.openPage(pythonDetailsPage, {"key": key})
        }
    }
    Component {
        id: settingsPage
        SettingsPage {
            onOpenWalkthrough: root.startWelcome()
        }
    }
    Component {
        id: detailsPage
        DetailsPage {
            onBack: root.back()
            onOpenPackage: name => root.openPackage(name)
            onShowUpdates: root.show("updates")
            onEditTags: tagDialog.edit([pkgName])
        }
    }
    Component {
        id: aurDetailsPage
        AurDetailsPage {
            onBack: root.back()
            onOpenPackage: name => root.openPackage(name)
        }
    }

    WelcomePage {
        id: welcomePage
        visible: root.welcoming
        x: sidebar.width
        width: root.width - sidebar.width
        height: root.contentItem.height
        onFinished: root.finishWelcome()
    }

    // What runs is always shown. Of the others one at a time: what is ticked on the Installed page is
    // about to be acted on, and the pending changes wait while something runs.
    Binding {
        target: Look
        property: "barSpace"
        value: (transactionBar.visible ? Look.selectionBarHeight + Look.selectionBarMargin : 0)
            + (markedBar.visible || pendingBar.visible ? Look.selectionBarHeight + (transactionBar.visible ? 10 : Look.selectionBarMargin) : 0)
    }

    component FloatingBar: Item {
        property bool raised: false

        x: sidebar.width + (stack.width - width) / 2
        y: root.contentItem.height - height - Look.selectionBarMargin - (raised ? height + 10 : 0)
        width: Math.min(stack.width - 2 * Look.pagePadding, 680)
        height: Look.selectionBarHeight
        z: 50
    }

    FloatingBar {
        id: transactionBar
        readonly property bool reviewWaits: aurReview.active && aurReview.hidden && Backend.transaction.state === Transaction.Idle
        visible: reviewWaits || (transactionDialog.hidden && Backend.transaction.state !== Transaction.Idle)
        // clear of the buttons of the walkthrough
        raised: root.welcoming

        TransactionBar {
            anchors.fill: parent
            waitingReview: transactionBar.reviewWaits ? aurReview.subject : ""
            goesOn: root.steps.length > 0 || Backend.gitUpdates.running
            onOpen: transactionDialog.reopen()
            onOpenReview: aurReview.hidden = false
        }
    }

    FloatingBar {
        id: markedBar
        raised: transactionBar.visible
        visible: !root.welcoming && root.section === "installed" && stack.depth === 1 && Backend.markedCount > 0

        ActionBar {
            anchors.fill: parent
            text: qsTr("%1 selected").arg(Backend.markedCount)
            names: Backend.marked.join(", ")

            PillButton {
                tone: "soft"
                size: "small"
                text: qsTr("Clear")
                onClicked: Backend.clearMarked()
            }

            PillButton {
                tone: "soft"
                size: "small"
                text: qsTr("Edit tags")
                onClicked: tagDialog.edit(Backend.marked)
            }

            PillButton {
                tone: "danger"
                size: "small"
                text: qsTr("Remove")
                onClicked: Backend.removeMarked()
            }
        }
    }

    FloatingBar {
        id: pendingBar
        visible: !root.welcoming && Backend.pendingCount > 0 && !markedBar.visible && !transactionBar.visible && (root.section !== "pending" || stack.depth > 1)

        PendingBar {
            anchors.fill: parent
            canApply: root.canApply
            onView: root.show("pending")
            onApply: root.applyPending()
        }
    }

    // The back and forward buttons of a mouse, anywhere in the window. Other buttons pass
    // through, and a modal dialog covers this like everything else.
    MouseArea {
        width: root.width
        height: root.contentItem.height
        z: 100
        acceptedButtons: Qt.BackButton | Qt.ForwardButton
        onPressed: mouse => {
            if (mouse.button === Qt.BackButton)
                root.back();
            else
                root.forward();
        }
    }

    TagDialog {
        id: tagDialog
    }

    TransactionDialog {
        id: transactionDialog
    }

    AurReviewDialog {
        id: aurReview
        onOpenPackage: name => root.openPackage(name)
    }

    Dialog {
        id: quitDialog

        readonly property bool running: Backend.transaction.state === Transaction.Running

        onRunningChanged: if (!running) close()

        contentItem: Column {
            id: quitBody
            spacing: 16

            Heading {
                width: quitBody.width
                text: qsTr("A transaction is running")
                wrapMode: Text.WordWrap
            }

            CopyText {
                width: quitBody.width
                text: qsTr("Interrupting it could leave the system in a broken state. The window can be closed once it has finished.")
                font.pixelSize: Look.fontBody
                muted: true
            }

            PillButton {
                anchors.right: quitBody.right
                tone: "primary"
                text: qsTr("Keep running")
                onClicked: quitDialog.close()
            }
        }
    }

    function showNotice(text: string): void {
        toastText.text = text;
        toast.open();
        toastTimer.restart();
    }

    Popup {
        id: toast
        x: (root.width - width) / 2
        y: root.contentItem.height - height - Math.max(24, Look.barInset)
        width: Math.min(root.width - 80, 560)
        padding: 0
        background: null
        contentItem: Notice {
            id: toastText
            tone: Notice.Danger
        }

        Timer {
            id: toastTimer
            interval: 8000
            onTriggered: toast.close()
        }
    }

    Connections {
        target: Backend
        function onAurPackageFound(item: aurPackage): void {
            root.openPage(aurDetailsPage, {"item": item});
        }
        function onNotice(text: string): void {
            root.showNotice(text);
        }
    }
}
