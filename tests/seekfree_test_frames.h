#pragma once
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

// The fixture bytes were emitted by the actual SEEKFREE MCU transmit functions,
// compiled with host typedefs. Expected pixels/values below are independent of our encoder.
inline QByteArray seekfreeFrame(const char *name)
{
    QFile file(QStringLiteral(FSA_SEEKFREE_FIXTURES));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Cannot open SEEKFREE firmware fixtures");
    return QByteArray::fromHex(
        QJsonDocument::fromJson(file.readAll()).object().value(QString::fromLatin1(name)).toString().toLatin1());
}
