# Forklift

A small app store for CachyOS: browse, install, remove and update packages from
the CachyOS and Arch repositories, build packages from the AUR, install
Flatpak apps and add AppImage files to the menu.

Forklift is a fork of [CachyOS Package Installer](https://github.com/CachyOS/packageinstaller)
that adds more of what a full package manager offers. It has a name, commands and
settings of its own, so both can be installed.

## What the fork adds

- Filters for installed packages, your own tags, selecting many at once and removing orphans, each shown with what needed it.
- "Required by", "Provides" and a list of files on a package's page.
- Install and remove icons that collect pending changes, a choice of which updates to
  install, sorting and a Launch button.
- A history of what was installed, updated and removed, and of what failed, to put removed apps back.
- A Git page for projects on GitHub, Codeberg and GitLab.com: add their AppImages and
  see when there is a newer release.
- A title bar of its own, in the colours of the theme or of the desktop.
- Commands for the terminal, such as `forklift install` and `forklift update`, for every source of the app.

## Features

- **Repositories** are read directly through libalpm; nothing runs as root until
  you confirm an operation.
- **Icons and app metadata** come from the system AppStream catalog
  (`archlinux-appstream-data`, and any other catalog in `/usr/share/swcatalog`).
  For installed packages without AppStream data, such as most of the AUR, the app's own
  menu entry and metainfo file fill in the icon, name, description, categories and
  screenshots. What is left falls back to the icon theme (`python312` gets the icon of
  Python), for packages installed from a project to the project's or its owner's picture
  on GitHub, GitLab or Codeberg, and then to a generated tile with a drawing for
  libraries, plugins, fonts, drivers and command line tools or else a letter, so every
  package has an icon.
- **Installed packages** can be narrowed down by type (apps, explicit, dependencies,
  orphans, foreign), category, repository, package group and your own tags. Orphans
  are what `pacman -Qdt` lists; removing them goes through the usual review.
- **Package details** show what needs a package ("Required by"), what it provides and,
  on the Files tab, the files it has. For a package that is not installed, the file
  lists can be downloaded from there.
- **Tags** are categories of your own for installed repository and AUR packages. They
  are kept in `~/.config/Forklift/forklift/tags.json`, which can be backed up or
  copied to another computer, and stay when a package is removed.
- **The queue**: Install and Remove add an app to a queue instead of acting at once.
  A bar at the bottom shows what is in it, and "View" lists it. "Apply" shows what will
  change and then does it: first the repository packages (installations and removals
  each ask for their own permission), then the Flatpak apps, and last the AUR packages,
  each after its review. AppImages and programs from Git projects are not queued.
- **Out of the way**: once confirmed, an installation, removal or update runs in the bar
  at the bottom, and the app can be used meanwhile. "Show details" opens the output. A
  failure stays in the bar until it is closed.
- **History** lists what every run of the queue and of the updates did: packages, Flatpak apps,
  Python packages and projects, AppImages, programs and clones. What failed is marked in red
  with its output, and a filter shows all runs, the successful or the failed ones. Click one to
  see its apps like in Browse: each removed one has a button that puts it back into the queue,
  and one button puts back all of them. Installations and updates are only listed, not undone.
  What comes back is the current version: from the repositories, from the AUR after the usual
  review, from Flatpak, or with uv for a Python app; for what came from a Git project, its page
  opens. What other programs installed or removed is not in it. It is kept in
  `~/.local/share/Forklift/forklift/history.json`.
- **In the terminal**, without a window, for every source that is turned on in the settings:

  | Command | Like yay | Does |
  | --- | --- | --- |
  | `forklift <words>` | `yay <words>` | searches and lets you pick what to install |
  | `forklift search <words>` | `-Ss` | searches |
  | `forklift install <name>...` | `-S` | installs |
  | `forklift remove <name>...` | `-R` | removes, with what nothing else needs |
  | `forklift update [name]...` | `-Syu` | updates everything, or only what you name |
  | `forklift updates` | `-Qu` | lists the updates |
  | `forklift menu` | | does all of that from a menu |

  A name can say where to look: `extra/gimp`, `aur/yay`, `flatpak/org.gimp.GIMP`, `python/ruff`. The
  link of a project on GitHub, Codeberg or GitLab.com works too. It is the same code as in the
  window: nothing changes before you saw what would, AUR packages show what the check found and
  their files first, builds are scanned and run in the sandbox, and it all ends up in the history.
  `-y` or `--noconfirm` answers every question with its default, but does not build an
  AUR package with a dangerous finding. `forklift help` lists it all.

  `forklift menu` opens a menu for the keyboard, like pacui: update, install, remove, orphans and
  history. Its lists are searched while you type and show the details of the current entry.
  Tab ticks several, Enter goes on and Esc goes back.
- **Many at once**: under Installed, Ctrl+click selects a package, Shift+click a range and
  Ctrl+A everything listed. The selection can be tagged or queued for removal. Elsewhere
  the same clicks queue packages for installation.
- **Sorting** by name, repository, size or date, and by votes or popularity in the AUR.
- **Launch** starts an installed app from its page.
- **Updates** are all ticked at first. Untick a package to leave it as it is this time;
  the app warns about it, as Arch and CachyOS only support updating everything. When
  another update needs the one that is left out, nothing is updated and the app says which.
  Updates of git projects are listed too but not ticked at first.
- **Update every few days** holds back an app from the AUR or a git project that gets
  updates all the time, set on its page or under its "Options". Until the days since its last
  update are over, an update is greyed out and not ticked, but can still be ticked by hand.
- **AUR** is opt-in. Search and PKGBUILD review happen in the app; building is
  delegated to `paru`. A package is cloned for the review, and that checkout is
  what gets built, so a later change in the AUR cannot slip in. AUR packages it
  depends on are reviewed in the same way; paru is started so that it cannot
  fetch anything else from the AUR. Every step of a build runs in the sandbox that
  source builds of projects use (see below), from reading the PKGBUILD to packing the
  result, so it cannot read your home folder. It works on a copy of the checkout, keeps
  nothing in your `PKGDEST` or `SRCDEST`, and gets your `makepkg.conf` and the public keys
  the PKGBUILD names. pacman installs the finished package as administrator, outside the
  sandbox. If that package has an install script that was not among the files you
  reviewed, nothing is installed until you have seen it. Once enabled, the AUR page lists the installed AUR
  packages that have a newer version. Each update is reviewed like an install;
  "Review and update all" walks through the reviews and builds the accepted
  packages in one go. The reviews of updates and of the queue open in a window that can
  be put away and continued later.
- **Flatpak** is opt-in as well and needs no extra build dependency: the app
  reads the AppStream catalogue Flatpak keeps for its system-wide remotes and
  runs the `flatpak` command to install (system-wide), remove and update apps.
  Flatpak asks for permission itself. The Flatpak page lists the installed apps
  and their updates; remotes other than Flathub are used if they are set up, but
  are not managed here.
- **AppImage** is opt-in too. There is no catalogue: a file you downloaded
  (picked, dropped on the page, or given as `forklift file.AppImage`) is
  copied to `~/Applications` and gets a menu entry and an icon, all as your
  user. Reading the name and icon runs the file's own extractor, so the page
  asks first. The menu entries carry a mark and are the only record; adding a
  newer file of the same app replaces the old one.
  A file can also be taken from a project on GitHub, Codeberg or GitLab.com
  ("From a project…", a link like `https://github.com/owner/project`): the
  AppImage of its newest release is downloaded, the menu entry remembers the
  project, and a newer release is shown as an update on the page. The project
  is asked about at most every six hours, or when "Check for updates" is
  pressed; nothing is replaced without a click. "Options" sets for each app
  whether pre-releases count, which file of a release to take, and skips a
  release. Releases are not signed: the download is only compared with the size
  and checksum listed for it. Codeberg lists no checksum and GitLab neither, and
  the dialog says so.
- **Git** is opt-in like the others. Its page takes the link of a project on
  GitHub, Codeberg or GitLab.com, shows what the newest release offers, and
  adds its AppImage, installs its Arch package (`.pkg.tar.*`) or only follows the
  project: nothing is installed then, and a newer release is shown until it is
  marked as seen. A package is downloaded and reviewed first, every update too:
  the page shows who built it, its install script with the marks of the check and
  what changed in it, and the files that act on their own, such as services, hooks
  or programs that run as root. A package that has the name of one in the
  repositories, or provides or replaces one, is refused.
  "Build from source" downloads the project at its newest release and builds the
  PKGBUILD it carries, after you read it. The build runs in a sandbox (bubblewrap and
  Landlock, Linux 6.12 or newer): it sees neither your home folder nor your programs,
  only the system to read and a folder of its own to write to. It does have network
  access, which reaches servers on this computer too. What it needs is installed from
  the repositories and marked as a dependency; a recipe that needs packages from the
  AUR or makes several packages is refused. The finished package is reviewed like a
  downloaded one, and an update shows what changed in the recipe.
  Plain programs, single files or in an archive, are copied to `~/.local/bin` after you
  picked them, and updated from there. Only the programs are taken out of an archive,
  not the libraries or data next to them. Other programs in `~/.local/bin` and `~/bin`
  are listed as untracked; link one to its project to get updates for it. Links and short
  scripts that only start another program, such as the commands pip installs, are left out
  of that list. A program can be installed for everyone instead: Forklift then makes a small
  Arch package around it, called `<program>-forklift` and without an install script, and
  pacman puts it into `/usr/bin` after the same review as any other package. What no package
  owns in `/usr/bin` and `/usr/local/bin` is listed as untracked too, links included. Such a
  file can be replaced by a package from its project, or removed: the page then says which
  services, pacman hooks, menu entries and links name it, and whether it always runs as root.
  "Clone…" copies the source code of a project into a folder you pick, with `git clone`,
  and "Add a folder I have…" lists a clone you made yourself. This works with any https or
  ssh address, not only the three sites. New commits of the branch you are on are looked
  for every six hours, and "Update" moves the branch forward to them. It never merges,
  rebases or overwrites: with commits of your own, or a changed, new or ignored file in
  the way, the folder stays as it is and the page says why. Git uses your configuration
  and logins there, but runs no hooks and never asks for a password. Nothing in the
  folder is built or run. Cloning is off until you turn on
  "Git projects" under Settings, Sources (on already if you had some). Turned off again, the
  folders stay as they are, and are listed again once it is on. "Remove" only takes a clone off
  the list, unless you choose to move a folder Forklift made to the trash too. The page lists
  everything that came from a project. AppImages are listed on the AppImage page instead, and here
  only while that page is off. Their updates are on the Updates page too, where you tick those you
  want; they are updated one after the other. Projects, packages, programs and clones are recorded in
  `~/.local/share/forklift/git-projects.json`.
- **Python** is opt-in and experimental. The page lists what pip, pipx and uv installed, where
  each package came from (the package index, a git link, a folder, or pip run with sudo) and
  whether it is still of use: installed by you, needed by another package, an optional part
  of one, or a leftover that nothing needs. pip only notes what it was asked for by name, so
  a leftover is a strong hint and not a fact: your own scripts may use it. The page also
  warns about packages of a Python version that is gone and about copies used instead of
  pacman's. To list them it only reads their records and never starts Python. Removing goes
  through the queue, after a look at what stops working, which commands disappear and which
  packages nothing needs any more; pip, pipx and uv do the work, as your user. What pip
  installed with sudo is only shown. New versions are on the Updates page: apps from pipx and
  uv are ticked, packages from pip are not, as they share what they need. New apps are
  installed with uv, apps from pip can be moved to it, and what stopped working after an
  update of Python can be installed again. The page of an app from uv or
  pipx shows what is in its environment, and more packages, such as plugins, can be added there
  and taken out again. **Projects** shows the environments of your own code, such as `.venv`:
  those in the folders with your code are found by themselves, and a button searches your whole
  home folder for old ones, with their size and when they were last used. Nothing in a project
  changes until you press Manage. Then packages can be added, updated and taken out: in a
  project of uv its `pyproject.toml` and `uv.lock` change along, in others only the environment
  does. If the project has a `requirements.txt` or files like it, the page shows where the
  environment differs from them: green for an update that stays within them, yellow for one
  that does not, red for a package that is newer than they allow. This needs
  uv. Deleting an environment moves only its folder to the trash, and is
  refused if there is anything else in it. Environments of Poetry, PDM, Pipenv and Hatch are
  only shown, and conda is left alone.
  If you choose the folders with your own code, the page also shows which files import a package.
  It only reads them, and does not see imports that are put together while a script runs.
- **PKGBUILD check**: the review page marks lines a reviewer should look at
  (see below). It is a reading aid and never declares a package safe.
- **First start**: a walkthrough of the settings, one step at a time: colours, window,
  sources, safety, tags and a few tips. Each choice works at once, and it can be skipped.
  "Show the walkthrough" in Settings opens it again.
- **Appearance**: the settings page switches between colour themes (four of our
  own plus Nord, Dracula, three flavours of Catppuccin, Tokyo Night, Solarized,
  Gruvbox, Rosé Pine and Everforest, credited in `THIRD-PARTY.md`) and between
  light, dark and following the desktop. You can also [add a theme](#custom-themes).
  To see the desktop through the window, turn on **Transparent background**
  under **Settings → Appearance** and restart the app. Adjust the opacity
  from 30% to 100%. Your compositor controls whether the background blurs.
  The window has its own title bar in the colours of the theme, on Plasma with the
  buttons of your window decoration; **System title bar**
  in the same place brings back the one of your desktop after a restart.
  **Follow system appearance** keeps the bar but takes the colours of the desktop, and on
  Plasma the background of your window decoration too.
- **Privileges**: the GUI runs as the user. Package operations go through
  `forklift-helper`, a tiny pkexec helper that only accepts
  `install`, `remove`, `replace`, `upgrade`, `mark-dependencies`, `mark-explicit`, `install-file`, `rate-mirrors` (which runs
  `cachyos-rate-mirrors`) and `refresh-files` (`pacman -Fy`), plus the three pacman calls paru makes to
  install what it built. paru is started with the helper in place of sudo, so one
  authentication covers a whole AUR build. Each operation has its own polkit
  action and prompt: being allowed to install from the repositories does not
  allow installing a package file. pacman runs in a session of its own and is
  never interrupted. Replacing conflicting packages requires a fresh authorization.
  `install-file` copies the package to a folder only root can write to, compares the
  copy with the checksum of the file that was reviewed and installs that copy. pacman
  is held to the package names in the preview, and the password is asked for every time.
  In the terminal the helper is started with `sudo`, if it is installed. sudo decides how
  long a password is remembered, so the prompts of their own described here are for the window.
  After installing new optional dependencies, the app requests separate authorization
  to mark them with `pacman -D --asdeps` so they can be cleaned up as orphans.
  `replace-file` and `remove-file` reach files right in `/usr/bin` and `/usr/local/bin` only,
  and the helper asks pacman itself whether one of its packages owns the file. If one does,
  or pacman gives no complete answer, the file stays.
  For an upgrade or replacement, the helper reads the configured hook directories
  with pacman-conf and adds a temporary rule for that transaction. While holding
  the database lock, pacman stops if it would remove an unapproved package.
  When replacing packages it also checks incoming names against the preview.
  If a refresh changes these lists, open the preview again to review the changes.

## Screenshots

| | |
| --- | --- |
| ![Start page with the CachyOS picks](screenshots/discover.png) | ![Package details with AppStream screenshots](screenshots/details.png) |
| Start page | Package details |
| ![AUR review page with the findings of the PKGBUILD check](screenshots/aur-review.png) | ![AUR page listing updates for installed AUR packages](screenshots/aur-updates.png) |
| PKGBUILD review with the automatic check | Updates for AUR packages |

## Installing

Every change on `develop` is published on the
[releases page](https://github.com/Dusky-dev/forklift/releases) as an Arch package and an
AppImage, for Arch-based systems.

**Arch package.** It installs next to the original (`cachyos-packageinstaller`), which can stay or go:

```sh
sudo pacman -U forklift-*.pkg.tar.zst
```

To have it update itself, add `https://github.com/Dusky-dev/forklift` on its Git page and
install the package of the newest release there once. Newer releases are then offered as
updates. Restart Forklift after an update. `makepkg -si` in `packaging/` builds the same
package yourself.

**AppImage.** Good for trying it out. It browses the repositories and handles Flatpak apps,
AppImages and git projects, but cannot install or remove system packages unless the Forklift
package is installed, because the part that runs as root is not in it.
"From a project…" on the AppImage page keeps it up to date.

**Coming from the original, or from a Forklift that was still called `cachyos-pi`.** At its first
start Forklift copies the settings, tags, themes and project records from `~/.config/CachyOS/` and
`~/.local/share/cachyos-pi/`. From then on the two are separate, except for AppImages: both show and
manage the ones in `~/Applications`.

## Dependencies

Build:
```sh
sudo pacman -S --needed base-devel cmake git ninja qt6-base qt6-declarative qt6-tools appstream-qt pacman elfutils vulkan-headers
```

The title bar uses `kwindowsystem` (its shadow), `wayland`, `wayland-protocols` and `libx11` (the
menu of the window manager), `kdecoration` and `kcoreaddons` (the title bar of the decoration
chosen in Plasma) if they are installed. Rebuild after an update of Plasma if the title bar loses that look.

Qt 6.10 or newer and a C++26 compiler (GCC 15+, Clang 20+) are required.

Runtime: `qt6-declarative`, `appstream-qt`, `archlinux-appstream-data`, `polkit`, `elfutils` (if built with libdw),
`kimageformats` (the Arch icon cache is JPEG XL), `bubblewrap` (the sandbox of AUR and source builds). Optional: `paru` and `git` (AUR review and builds),
`flatpak` (Flatpak apps), `base-devel` and `git` (building projects from source, installed when needed), `fuse2` (most AppImages need it to start), `pacman-contrib` (`checkupdates`, to see updates without refreshing the system
databases), `cachyos-rate-mirrors` (ranking the mirrors from the settings).

## Building

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

An uninstalled build can be run as `build/forklift`; without the installed
helper it runs `build/forklift-helper` through pkexec's generic prompt.

Run the tests with `ctest --test-dir build`, after configuring with `-DBUILD_TESTING=ON`.
`./scripts/check build qml` builds and tests like the checks on GitHub do and runs qmllint.

To translate a packaged name or hint, list its ID in
[`i18n/theme-ids.ts`](i18n/theme-ids.ts) and run
`cmake --build build --target update_translations`. For example,
`theme.classic.hint` refers to `hint` in [classic.json](themes/classic.json).
Keep the ID as the source so untranslated labels fall back to JSON.
Review translations when the English wording changes. Changing the text
doesn't change the ID.

## Custom themes

Give each theme a directory under `~/.config/Forklift/forklift/`, beside
the existing `~/.config/Forklift/forklift.conf` settings file. If you set
`XDG_CONFIG_HOME`, use that directory in place of `~/.config`.

For example, save this as
`~/.config/Forklift/forklift/nord-violet/theme.json`.

```json
{
    "name": "Nord Violet",
    "extends": "nord",
    "dark": { "accent": "#b48ead" },
    "hero": { "image": "none" }
}
```

Click **Settings → Reload themes**, then select **Nord Violet**. This changes
the dark accent and hides the banner image in both modes. The rest comes
from Nord. The app reads theme JSON at startup and on manual reload.

- **Inheritance** uses the filename of one packaged theme without `.json`.
  Only packaged themes can be parents. User IDs use the directory name with
  a `user/` prefix, so `nord` and `user/nord` can coexist. Changing the
  display name keeps the saved selection.
- **Standalone themes** provide all colours and the banner without
  `extends`. Copy [classic.json](themes/classic.json) or another file from
  `/usr/share/forklift/themes/` into your directory as `theme.json`.
  Change `name` and optionally add a `hint` or `author`. Use UTF-8 JSON up
  to 64 KiB. Unknown and duplicate keys are errors.
- **Colours** use `#RRGGBB` or `#AARRGGBB`. The two palettes are `dark` and
  `light`. The dialog overlay (`scrim`) and home banner (`hero`) apply to
  both. When overriding `hero.stops`, supply all three gradient colours.
- **Artwork** can be `builtin:forklift`, `builtin:cachyos-pi`, `builtin:cachyos-logo`, `none`,
  or a filename such as `banner.png` next to `theme.json`. Omit `hero.image`
  to inherit it. Home loads the image asynchronously. After replacing an
  image at the same path, choose **Reload themes** in Settings and return
  to Home. Missing or unreadable artwork leaves the gradient visible.

Settings reports invalid theme JSON. If an edit breaks the active theme, the
last valid version stays visible until you fix the file and reload. If the
theme is deleted or unavailable at startup, the app displays Classic.
Only Classic also has an embedded copy.

## PKGBUILD check

`src/pkgscan.*` looks at the PKGBUILD, the install scriptlet and other scripts
shipped with an AUR package, plus the package's AUR record. It only reads text:
nothing from the package is sourced or executed. Findings have three levels:

| Level | Examples |
| --- | --- |
| Dangerous | download piped into a shell, decoded-and-executed text, reverse shells, access to SSH keys or browser data, edits to sudoers |
| Check | downloads without checksum, downloads outside `source=()`, `eval`, `sudo` in a build, writes outside `$pkgdir`, setuid bits, enabled services, orphaned or very new packages, look-alike names |
| Note | unpinned VCS sources, outdated checksum types, commands at the top level, changed maintainer |

The check knows common tricks only. No findings does not mean that a package is
safe, which is why the review checkbox stays for every package.

The same check is available on the command line:

```sh
forklift-scan path/to/package        # directory with a PKGBUILD
forklift-scan --json path/to/PKGBUILD
```

It exits with 0 (nothing or notes), 1 (something to check), 2 (dangerous
pattern) or 3 (unreadable). The package record and name checks need the AUR and
the package database, so they are only done in the app.

## Other malware checks

None of these blocks or removes anything. They tell you what was found, and you decide.

| Check | What it does | What leaves the computer |
| --- | --- | --- |
| Python packages | looks up installed packages and offered updates in the public list of malicious packages at [OSV](https://osv.dev); off until you turn it on, on the Python page or under Settings, Sources, Safety | the names and versions of packages from PyPI, those in the projects you manage too, go to osv.dev, which Google runs; packages from folders, links and git are left out |
| New releases | marks updates from the AUR and PyPI that came out in the last 3 days, when a malicious version is often not found yet | PyPI is asked for the date of each update it offers |
| Installed apps | once a week ClamAV looks through installed packages that no repository has, AppImages and programs from projects again, with its newest signatures; needs the malware scan to be on | nothing |
| VirusTotal | a link by checksum, for a file the scan recognised, downloads from projects, AppImages and the downloads of a PKGBUILD | only when you follow the link, the checksum goes to virustotal.com in your browser; the file is never sent |

What a Python package pulls in is looked up once it is installed, not before. Cloned
projects and the files of Python packages are not scanned by ClamAV.

## Layout

| Path | Contents |
| --- | --- |
| `src/alpmdb.*` | read-only libalpm access |
| `src/catalog.*` | AppStream catalog, merged into the package list |
| `src/themecatalog.*` | theme discovery, artwork and reloads for QML |
| `libpi/include/pi/theme.hpp` | Qt-free theme format and inheritance |
| `themes/` | packaged colour palettes and home banners |
| `src/iconprovider.*` | `image://pkgicon/<name>` icon lookup |
| `src/localapps.*` | icon and details from the files of an installed app |
| `src/packagekind.*`, `src/projectpictures.*` | what stands in for a missing icon: a drawing for the kind of package, a project's picture |
| `src/textsearch.*` | how a search matches: spaces, word order and typos |
| `src/packagemodel.*` | list model and its search and filters |
| `src/tagstore.*` | the user's tags and their file |
| `src/updatepace.*` | apps that are updated only every few days |
| `src/aurclient.*` | AUR RPC search, details and PKGBUILD download |
| `src/flatpakclient.*` | Flatpak catalogue, installed apps and updates |
| `src/appimageclient.*`, `src/appimagedesktop.*` | AppImage files: add, list, remove; menu entry rewriting |
| `src/appimagesource.*` | releases on GitHub, Codeberg and GitLab: links, answers, which file to take |
| `src/releasechecker.*` | asks those sites about the newest releases and keeps the answers |
| `src/gitclient.*`, `src/gitprojects.*` | projects that are followed, and Arch packages from them: download, review, record |
| `src/assetdownload.*` | downloads a file of a release and checks its size and checksum |
| `src/sourceclient.*`, `src/recipe.*` | building a project from its PKGBUILD: download, review, what it needs |
| `src/sandbox.*` | what a build may see, and how it is shut off from the rest |
| `src/aurbuild.*` | stands between paru and makepkg: each step in the sandbox, then a look at the result |
| `src/binaryclient.*`, `src/binaries.*` | plain programs from projects, and the bin folders of the user |
| `src/cloneclient.*`, `src/clones.*` | clones of projects in folders of the user: clone, check, update |
| `src/pythonclient.*`, `src/pythonpackages.*` | the Python page: reads the records of installed packages and works out what needs what |
| `src/pythonenvironments.*` | finds and reads the environments of projects, and the commands to change them |
| `src/pythonimports.*` | finds what the user's own Python code imports |
| `src/pythonremoval.*` | what removing Python packages breaks and leaves behind, and the commands for it |
| `src/pythonchanges.*`, `src/pythonupdates.*` | finding newer Python packages, and the commands to update, install and move them |
| `src/pythonindex.*` | looks up a project on PyPI |
| `src/pythonchecks.*` | looks up Python packages in the public list of malware, and when a release came out |
| `src/pythonrules.*` | Python's rules for names, versions and dependencies (PEP 503, 440, 508) |
| `src/wrapper.*` | makes an Arch package around plain programs |
| `src/strays.*` | what uses a program that no package owns |
| `src/projectrecord.*` | the file that projects, packages and programs are recorded in |
| `src/gitrun.*`, `src/cachefolder.*` | running git apart from the user's settings; folders that last as long as a window |
| `src/installedscan.*` | the weekly malware scan of what is installed |
| `src/pkgscan.*` | static PKGBUILD and script check |
| `src/terminal/` | the commands for the terminal: reading them, asking, and running them with the parts above |
| `src/scan/` | the `forklift-scan` command line tool |
| `tests/` | unit tests for the check, the AppImage menu entries and `pkglist.yaml` |
| `src/transaction.*` | plan → confirm → run state machine |
| `src/helper/` | the pkexec helper |
| `qml/` | the user interface |
| `pkglist.yaml` | the curated "CachyOS picks" on the start page |
| `io.github.dusky_dev.forklift.metainfo.xml` | AppStream metadata for software centres |
| `THIRD-PARTY.md` | credits and licences of bundled code and the community colour palettes |
| `screenshots/` | the pictures in this file |

## Credits and licence

Forklift is based on [CachyOS Package Installer](https://github.com/CachyOS/packageinstaller)
by the CachyOS team and its contributors. It is licensed under the
[GNU General Public License v3](LICENSE); source files state their own licence in their
header. Bundled and third-party code and colour palettes are listed in
[THIRD-PARTY.md](THIRD-PARTY.md).
