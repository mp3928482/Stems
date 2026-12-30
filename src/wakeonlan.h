#pragma once

#include <QByteArray>
#include <QString>

// Wakes a sleeping or switched-off computer on this network, by its network
// card's address, if its firmware is set up to listen.
namespace WakeOnLan {

// "84:47:09:16:0d:d1", also with dashes or nothing between; empty when it
// isn't an address.
QString cleanAddress(const QString &text);
// Six bytes of 0xff, then the address sixteen times.
QByteArray packet(const QString &address);
// Sends it to every network this computer is on. False when it couldn't.
bool wake(const QString &address);

}
