// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QtQml/qqmlregistration.h>

/// What the package index says about a project.
struct PythonProject {
    Q_GADGET
    QML_VALUE_TYPE(pythonProject)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString request MEMBER request FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString summary MEMBER summary FINAL)
    Q_PROPERTY(QString author MEMBER author FINAL)
    Q_PROPERTY(QString homepage MEMBER homepage FINAL)
    Q_PROPERTY(QString released MEMBER released FINAL)
    Q_PROPERTY(qint64 published MEMBER published FINAL)

 public:
    QString name;
    QString request;  ///< the name with the optional parts that were asked for: "black[d]"
    QString version;
    QString summary;
    QString author;
    QString homepage;
    QString released;  ///< the day of the newest version
    qint64 published = 0;  ///< the same in seconds since the epoch; 0 when it is not known

    bool operator==(const PythonProject&) const = default;

    /// Reads the answer of the index to a question for `request`. `name` is empty when it is none.
    static PythonProject read(const QByteArray& answer, const QString& request);
};

/// Looks up a project on PyPI by its exact name; it has no search.
class PythonIndex : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
    Q_PROPERTY(QString error READ error NOTIFY changed FINAL)
    Q_PROPERTY(PythonProject project READ project NOTIFY changed FINAL)

 public:
    using QObject::QObject;

    bool busy() const { return !m_reply.isNull(); }
    QString error() const { return m_error; }
    PythonProject project() const { return m_project; }

    Q_INVOKABLE void lookUp(const QString& name);
    /// Forgets the answer, and does not wait for one any more.
    Q_INVOKABLE void clear();

 signals:
    void changed();

 private:
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply;
    QString m_error;
    PythonProject m_project;
};
