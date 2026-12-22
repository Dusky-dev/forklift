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
    Q_PROPERTY(bool loading READ loading NOTIFY changed FINAL)
    Q_PROPERTY(QStringList provides READ provides NOTIFY changed FINAL)
    Q_PROPERTY(QStringList requiredBy READ requiredBy NOTIFY changed FINAL)
    Q_PROPERTY(QStringList files READ files NOTIFY changed FINAL)

 public:
    using QObject::QObject;

    QString name() const { return m_name; }
    void setName(const QString& name);
    int revision() const { return m_revision; }
    void setRevision(int revision);
    bool loading() const { return m_loading; }
    QStringList provides() const { return m_relations.provides; }
    QStringList requiredBy() const { return m_relations.requiredBy; }
    QStringList files() const { return m_relations.files; }

    void classBegin() override { m_complete = false; }
    void componentComplete() override;

 signals:
    void nameChanged();
    void revisionChanged();
    void changed();

 private:
    void read();

    alpmdb::Relations m_relations;
    QString m_name;
    int m_revision   = 0;
    int m_generation = 0;  ///< drops the answer to an outdated question
    bool m_loading   = false;
    bool m_complete  = true;
};
