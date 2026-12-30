#pragma once
#include "targets.h"
#include <RayVision/Core/BinoCalibInfo.h>

rv::BinoInfo virtualStereo(const QString &calibrationPath, const QVector<Target> &targets = {});
QByteArray stereoCalibration(const QByteArray &source, const QString &calibrationPath, const QVector<Target> &targets = {});
QByteArray stereoObservations(const QVector<Target> &targets, const QString &calibrationPath, QString &error);
