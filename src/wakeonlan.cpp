#include "wakeonlan.h"

#include <QNetworkInterface>
#include <QRegularExpression>
#include <QUdpSocket>

namespace WakeOnLan {

QString cleanAddress(const QString &text) {
    static const QRegularExpression separators("[:\\-. ]"), address("^[0-9a-f]{12}$");
    const QString digits = text.trimmed().toLower().remove(separators);
    if (!address.match(digits).hasMatch())
        return {};
    QStringList pairs;
    for (int i = 0; i < 12; i += 2)
        pairs << digits.mid(i, 2);
    return pairs.join(':');
}

QByteArray packet(const QString &address) {
    const QByteArray bytes = QByteArray::fromHex(cleanAddress(address).remove(':').toLatin1());
    return bytes.isEmpty() ? QByteArray() : QByteArray(6, char(0xff)) + bytes.repeated(16);
}

bool wake(const QString &address) {
    const QByteArray data = packet(address);
    if (data.isEmpty())
        return false;
    QUdpSocket socket;
    bool sent = false;
    for (const auto &interface : QNetworkInterface::allInterfaces())
        for (const auto &entry : interface.addressEntries())
            if (!entry.broadcast().isNull())
                sent = socket.writeDatagram(data, entry.broadcast(), 9) == data.size() || sent;
    return sent;
}

}
