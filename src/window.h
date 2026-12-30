#pragma once
#include <QWidget>
class Device;
QWidget *makeWindow(const QList<Device*> &devices);
