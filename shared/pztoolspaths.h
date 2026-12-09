#ifndef PZTOOLSPATHS_H
#define PZTOOLSPATHS_H

#include <QCoreApplication>
#include <QDir>
#include <QString>

namespace PZToolsPaths {

inline QString editorExecutable(const QString &editorName)
{
    QString fileName = editorName;
#ifdef Q_OS_WIN
    fileName += QStringLiteral(".exe");
#endif
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(fileName);
}

}

#endif
