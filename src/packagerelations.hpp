// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "alpmdb.hpp"

#include <QObject>
#include <QQmlParserStatus>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

/// Provides, Required by and the files of one package, read in the background.
class PackageRelations : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY nameChanged FINAL)
    /// Backend.revision; a change reads the databases again.
    Q_PROPERTY(int revision READ revision WRITE setRevision NOTIFY revisionChanged FINAL)
    /// Also read pacman's file lists, for a package that is not installed.
    Q_PROPERTY(bool listFiles READ listFiles WRITE setListFiles NOTIFY listFilesChanged FINAL)
    Q_PROPERTY(bool loading READ loading NOTIFY changed FINAL)
    Q_PROPERTY(QStringList provides READ provides NOTIFY changed FINAL)
    Q_PROPERTY(QStringList requiredBy READ requiredBy NOTIFY changed FINAL)
    Q_PROPERTY(QStringList optionalFor READ optionalFor NOTIFY changed FINAL)
    Q_PROPERTY(QStringList files READ files NOTIFY changed FINAL)
    /// The menu entry that starts the installed app; empty when it has none.
    Q_PROPERTY(QString menuEntry READ menuEntry NOTIFY changed FINAL)
    /// What `listFiles` found: whether pacman has file lists, their version and the files.
    Q_PROPERTY(bool listsDownloaded READ listsDownloaded NOTIFY changed FINAL)
    Q_PROPERTY(QString listedVersion READ listedVersion NOTIFY changed FINAL)
    Q_PROPERTY(QStringList listedFiles READ listedFiles NOTIFY changed FINAL)

 public:
    using QObject::QObject;

    QString name() const { return m_name; }
    void setName(const QString& name);
    int revision() const { return m_revision; }
    void setRevision(int revision);
    bool listFiles() const { return m_listFiles; }
    void setListFiles(bool listFiles);
    bool loading() const { return m_loading > 0; }
    QStringList provides() const { return m_relations.provides; }
    QStringList requiredBy() const { return m_relations.requiredBy; }
    QStringList optionalFor() const { return m_relations.optionalFor; }
    QStringList files() const { return m_relations.files; }
    QString menuEntry() const { return m_menuEntry; }
    bool listsDownloaded() const { return m_list.downloaded; }
    QString listedVersion() const { return m_list.version; }
    QStringList listedFiles() const { return m_list.files; }

    void classBegin() override { m_complete = false; }
    void componentComplete() override;

 signals:
    void nameChanged();
    void revisionChanged();
    void listFilesChanged();
    void changed();

 private:
    void read();
    void readList();

    alpmdb::Relations m_relations;
    QString m_menuEntry;
    alpmdb::FileList m_list;
    QString m_name;
    int m_revision   = 0;
    int m_generation     = 0;  ///< drops the answer to an outdated question
    int m_listGeneration = 0;
    int m_loading        = 0;  ///< reads that have not answered yet
    bool m_listFiles     = false;
    bool m_complete  = true;
};
