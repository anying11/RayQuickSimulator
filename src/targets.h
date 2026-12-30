#pragma once
#include <QPointF>
#include <QString>
#include <QVector>

struct Target {
    QString name;
    double x, y, z;   // Original model coordinates in mm
    QPointF digit;    // RayQuick coordinates, before SDK axis conversion
    double laserX = 0, laserY = 0, laserZ = 0; // Shared virtual installation, mm
    bool found = false;
};

QVector<Target> projectTargets(const QByteArray &text, const QString &calibrationPath, QString &error);
