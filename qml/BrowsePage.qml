pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

Item {
    id: root

    property string query
    property bool installedOnly: false
    property string category: ""
    property bool appsOnly: true
    property bool selecting: false
    /// "" for any, or a name from the list of types below; only for the installed view
    property string type: ""
    property string repository: ""
    property string group: ""
    property string tag: ""
    /// where a Shift+click starts from
    property string anchorName

    /// Everything shown can be picked at once where that is a list one would act on as a whole.
    readonly property bool canSelectAll: filter.count > 0 && (installedOnly || group.length > 0)

    signal openPackage(string name)
    signal openAur(item: aurPackage)
    /// Look at everything the AUR has for the query.
    signal showAllAur

    /// A search for any package also lists what only the AUR has, below the packages of the
    /// repositories. Nothing in the AUR has their categories and groups.
    readonly property bool searchesAur: !installedOnly && Backend.aurEnabled && query.trim().length >= 2
        && category.length === 0 && repository.length === 0 && group.length === 0
    readonly property bool waitsForAur: searchesAur && (aurDelay.running || Backend.aur.searching)
    readonly property string aurError: searchesAur && !waitsForAur ? Backend.aur.error : ""
    // installed ones are among the packages above
    readonly property list<aurPackage> aurOnly: searchesAur && !waitsForAur
        ? Backend.aur.results.filter(pkg => !pkg.inRepos && !pkg.installed) : []
    readonly property int aurShown: 20

    function searchAur(): void {
        if (!installedOnly && Backend.aurEnabled)
            Backend.aur.search(query);
    }

    onQueryChanged: if (!installedOnly && Backend.aurEnabled) aurDelay.restart()

    Timer {
        id: aurDelay
        interval: 350
        onTriggered: root.searchAur()
    }

    // Installed packages are ticked, to tag or remove them. The others can only be installed.
    function pick(names: list<string>): void {
        if (installedOnly)
            Backend.mark(names);
        else
            Backend.queueMany(names, false);
    }

    function selectAll(): void {
        selecting = installedOnly;
        pick(filter.shownNames());
    }

    function selectRange(name: string): void {
        const shown = filter.shownNames();
        const from = shown.indexOf(anchorName);
        if (from < 0) {
            pick([name]);
            anchorName = name;
        } else {
            pick(filter.namesBetween(from, shown.indexOf(name)));
        }
    }

    // `revision` only makes the bindings ask again after a reload.
    function repositories(revision: int): var {
        return Backend.repositories(installedOnly).map(name => ({"value": name, "text": name}));
    }

    function groups(revision: int): var {
        return Backend.groups(installedOnly).map(name => ({"value": name, "text": name}));
    }

    function formerNote(name: string, revision: int): string {
        const names = Backend.formerNeeders(name)
        return names.length > 0 ? qsTr("Was needed by %1").arg(names.join(", ")) : ""
    }

    function typeCount(type: int, revision: int): int {
        return Backend.typeCount(type);
    }

    // The type stays as it was left, the narrower filters do not.
    Settings {
        id: remembered
        category: "installed"
        property string type: ""
    }

    Component.onCompleted: {
        if (installedOnly)
            type = types.has(remembered.type) ? remembered.type : "";
        aurDelay.stop();
        searchAur();
    }

    Component.onDestruction: Backend.clearMarked()

    Connections {
        target: Backend.tags
        function onChanged(): void {
            // renamed or deleted
            if (root.tag.length > 0 && root.tag !== root.untagged && !Backend.tags.tags.some(tag => tag.name === root.tag))
                root.tag = "";
        }
    }

    Shortcut {
        sequences: [StandardKey.SelectAll]
        enabled: root.canSelectAll && root.StackView.status === StackView.Active && !Backend.loading
        onActivated: root.selectAll()
    }

    TagEditor {
        id: tagEditor
        // the list stays on the tag under its new name
        onRenamed: name => root.tag = name
    }

    PackageFilter {
        id: filter
        sourceModel: Backend.packages
        query: root.query
        category: root.category
        type: root.installedOnly ? types.kindOf(root.type) : PackageFilter.AnyType
        repository: root.repository
        group: root.group
        tagStore: Backend.tags
        tag: root.tag === root.untagged ? "" : root.tag
        untagged: root.tag === root.untagged
        order: sorting.order
        reversed: sorting.reversed
        // A search, a group or the installed view covers every package, not only desktop apps.
        mode: root.installedOnly ? PackageFilter.Installed
            : (root.appsOnly && root.query.length === 0 && root.group.length === 0) || root.category.length > 0 ? PackageFilter.Apps : PackageFilter.All
    }

    // not a name a tag can have
    readonly property string untagged: " "

    ListModel {
        id: types

        ListElement { name: ""; label: qsTr("All"); kind: PackageFilter.AnyType; hint: ""; counted: false }
        ListElement { name: "apps"; label: qsTr("Apps"); kind: PackageFilter.AppType; hint: qsTr("Apps with a window"); counted: false }
        ListElement { name: "explicit"; label: qsTr("Explicit"); kind: PackageFilter.ExplicitType; hint: qsTr("What you installed yourself"); counted: false }
        ListElement { name: "dependencies"; label: qsTr("Dependencies"); kind: PackageFilter.DependencyType; hint: qsTr("Installed because something else needed it"); counted: false }
        ListElement { name: "orphans"; label: qsTr("Orphans"); kind: PackageFilter.OrphanType; hint: qsTr("Dependencies that no installed package needs any more"); counted: true }
        ListElement { name: "foreign"; label: qsTr("Foreign"); kind: PackageFilter.ForeignType; hint: qsTr("Not from a repository: AUR builds and package files"); counted: true }

        function kindOf(name: string): int {
            for (let i = 0; i < count; ++i) {
                if (get(i).name === name)
                    return get(i).kind;
            }
            return PackageFilter.AnyType;
        }

        function has(name: string): bool {
            return kindOf(name) !== PackageFilter.AnyType;
        }
    }

    ListModel {
        id: categories
        ListElement { category: ""; label: qsTr("All") }
        ListElement { category: "Network"; label: qsTr("Internet") }
        ListElement { category: "AudioVideo"; label: qsTr("Multimedia") }
        ListElement { category: "Graphics"; label: qsTr("Graphics") }
        ListElement { category: "Game"; label: qsTr("Games") }
        ListElement { category: "Office"; label: qsTr("Office") }
        ListElement { category: "Development"; label: qsTr("Development") }
        ListElement { category: "Education"; label: qsTr("Education") }
        ListElement { category: "Science"; label: qsTr("Science") }
        ListElement { category: "System"; label: qsTr("System") }
        ListElement { category: "Utility"; label: qsTr("Utilities") }
    }

    PageHeader {
        id: pageHeader
        compact: true
        title: root.query.length > 0 ? qsTr("Results for “%1”").arg(root.query)
            : root.installedOnly ? qsTr("Installed") : qsTr("Browse")
        actions: [
            Muted {
                anchors.verticalCenter: parent?.verticalCenter
                text: qsTr("%n package(s)", "", filter.count)
            },
            PillButton {
                visible: root.aurOnly.length > 0 && filter.count > 0
                tone: "soft"
                implicitHeight: 30
                text: qsTr("%n more in the AUR", "", root.aurOnly.length)
                onClicked: {
                    grid.contentY = grid.footerItem.y;
                    grid.returnToBounds();
                }
            },
            PillButton {
                visible: !root.installedOnly && root.query.length === 0 && root.category.length === 0 && root.group.length === 0
                tone: "soft"
                implicitHeight: 30
                text: root.appsOnly ? qsTr("Show all packages") : qsTr("Show apps only")
                onClicked: root.appsOnly = !root.appsOnly
            },
            PillButton {
                visible: root.installedOnly && root.type === "orphans" && filter.count > 0 && !root.selecting
                enabled: Backend.error.length === 0
                tone: "danger"
                implicitHeight: 30
                text: qsTr("Remove orphans")
                onClicked: Backend.queueMany(filter.shownNames(), true)
            },
            PillButton {
                visible: root.canSelectAll && (root.selecting || !root.installedOnly)
                tone: "soft"
                implicitHeight: 30
                text: root.installedOnly ? qsTr("Select all") : qsTr("Install all")
                onClicked: root.selectAll()
            },
            PillButton {
                visible: root.installedOnly && (filter.count > 0 || root.selecting)
                tone: root.selecting ? "primary" : "soft"
                implicitHeight: 30
                text: root.selecting ? qsTr("Done") : qsTr("Select")
                onClicked: root.selecting = !root.selecting
            }
        ]

        Flow {
            visible: !root.installedOnly
            width: pageHeader.width
            spacing: 8

            Repeater {
                model: root.installedOnly ? null : categories

                Chip {
                    id: chip

                    required property string category
                    required property string label

                    text: chip.label
                    current: root.category === chip.category
                    onClicked: root.category = chip.category
                }
            }
        }

        Flow {
            visible: root.installedOnly
            width: pageHeader.width
            spacing: 8

            Repeater {
                model: root.installedOnly ? types : null

                Chip {
                    id: typeChip

                    required property string name
                    required property string label
                    required property string hint
                    required property int kind
                    required property bool counted
                    readonly property int total: counted ? root.typeCount(kind, Backend.revision) : 0

                    text: total > 0 ? label + "  " + total : label
                    current: root.type === name
                    onClicked: root.type = remembered.type = name

                    ToolTip.visible: hovered && hint.length > 0
                    ToolTip.delay: 600
                    ToolTip.text: hint
                }
            }
        }

        Flow {
            width: pageHeader.width
            spacing: 8

            FilterBox {
                visible: root.installedOnly
                label: qsTr("Category")
                value: root.category
                options: {
                    const list = [];
                    for (let i = 1; i < categories.count; ++i)
                        list.push({"value": categories.get(i).category, "text": categories.get(i).label});
                    return list;
                }
                onPicked: value => root.category = value
            }

            FilterBox {
                label: qsTr("Repository")
                value: root.repository
                options: root.repositories(Backend.revision)
                onPicked: value => root.repository = value
            }

            FilterBox {
                label: qsTr("Group")
                value: root.group
                options: root.groups(Backend.revision)
                onPicked: value => root.group = value
            }

            FilterBox {
                visible: root.installedOnly
                label: qsTr("Tag")
                value: root.tag
                options: Backend.tags.tags.map(tag => ({"value": tag.name, "text": tag.name, "color": tag.color, "icon": tag.icon}))
                    .concat([{"value": root.untagged, "text": qsTr("Untagged")}])
                onPicked: value => root.tag = value
            }

            SortBox {
                id: sorting
                list: root.installedOnly ? "installed" : "browse"
                defaultOrder: PackageFilter.RelevanceOrder
                options: {
                    const list = [
                        {"value": "name", "text": qsTr("Name"), "order": PackageFilter.NameOrder},
                        {"value": "repository", "text": qsTr("Repository"), "order": PackageFilter.RepositoryOrder},
                        {"value": "size", "text": qsTr("Installed size"), "order": PackageFilter.SizeOrder},
                        {"value": "built", "text": qsTr("Last updated"), "order": PackageFilter.BuildDateOrder}
                    ];
                    if (root.installedOnly)
                        list.push({"value": "installed", "text": qsTr("Install date"), "order": PackageFilter.InstallDateOrder});
                    return list;
                }
            }

            PillButton {
                visible: root.installedOnly && root.tag.length > 0 && root.tag !== root.untagged
                tone: "soft"
                implicitHeight: 30
                font.pixelSize: Look.fontLabel
                text: qsTr("Edit tag")
                onClicked: tagEditor.edit(root.tag)
            }

            PillButton {
                visible: root.repository.length > 0 || root.group.length > 0 || root.tag.length > 0
                    || (root.installedOnly && root.category.length > 0)
                tone: "soft"
                implicitHeight: 30
                font.pixelSize: Look.fontLabel
                text: qsTr("Reset filters")
                onClicked: {
                    root.repository = root.group = root.tag = "";
                    if (root.installedOnly)
                        root.category = "";
                }
            }
        }
    }

    GridView {
        id: grid

        readonly property int columns: Math.max(1, Math.floor(width / 330))

        anchors.top: pageHeader.bottom
        anchors.topMargin: 18
        anchors.bottom: root.bottom
        x: Look.pagePadding
        // every card keeps a gap on its right, so the grid is one gutter wider to end flush with the header
        width: root.width - 2 * Look.pagePadding + Look.gutter
        cellWidth: Math.floor(width / columns)
        cellHeight: 116
        bottomMargin: Look.barInset
        boundsBehavior: Flickable.StopAtBounds
        model: filter
        cacheBuffer: 600
        reuseItems: true
        clip: true

        ScrollBar.vertical: ScrollBar {}

        WheelScroll {}

        footer: Column {
            id: aurSection

            width: grid.width - Look.gutter
            spacing: 8
            bottomPadding: Look.gutter

            Heading {
                visible: root.aurOnly.length > 0
                width: aurSection.width
                topPadding: filter.count > 0 ? 16 : 0
                text: qsTr("From the AUR")
                font.pixelSize: Look.fontTitle
            }

            Muted {
                visible: root.aurOnly.length > 0
                width: aurSection.width
                bottomPadding: 4
                text: qsTr("Community packages, built on your machine. Not reviewed by CachyOS.")
                wrapMode: Text.WordWrap
            }

            Repeater {
                model: root.aurOnly.slice(0, root.aurShown)

                AurRow {
                    width: aurSection.width
                    onClicked: root.openAur(modelData)
                }
            }

            PillButton {
                visible: root.aurOnly.length > root.aurShown
                tone: "soft"
                text: qsTr("Show all in the AUR")
                onClicked: root.showAllAur()
            }

            // said here while there are other results, else in the middle of the page
            Muted {
                visible: root.aurError.length > 0 && filter.count > 0
                width: aurSection.width
                text: qsTr("The AUR could not be searched: %1").arg(root.aurError)
                wrapMode: Text.WordWrap
            }
        }

        delegate: AppCard {
            id: card

            required property string name
            required title
            required summary
            required source
            required installed
            required upgradable

            width: grid.cellWidth - Look.gutter
            height: grid.cellHeight - Look.gutter
            pkgName: card.name
            // what an orphan came with says more than what it is
            note: root.installedOnly && root.type === "orphans" ? root.formerNote(card.name, Backend.revision) : ""
            selectMode: root.selecting
            markable: root.installedOnly
            showTags: root.installedOnly
            selectsRanges: true
            onTicked: root.anchorName = card.name
            onRangeClicked: root.selectRange(card.name)
            onClicked: {
                if (root.selecting)
                    card.toggle();
                else
                    root.openPackage(card.name);
            }
        }
    }

    EmptyState {
        anchors.centerIn: grid
        visible: filter.count === 0 && root.aurOnly.length === 0
        busy: Backend.loading || root.waitsForAur
        plain: true
        title: busy ? "" : root.query.length === 0
            ? (root.type === "orphans" ? qsTr("There are no orphans to clean up.") : qsTr("No package matches these filters."))
            : root.installedOnly ? qsTr("No installed package matches “%1”.").arg(root.query)
            : root.searchesAur && root.aurError.length === 0 ? qsTr("Nothing found in the repositories or the AUR.")
            : qsTr("Nothing found in the repositories.")
        text: root.aurError.length > 0 ? qsTr("The AUR could not be searched: %1").arg(root.aurError) : ""
    }
}
