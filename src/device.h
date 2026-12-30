#pragma once
#include <QtNetwork>
#include "targets.h"
#include <QPolygonF>

struct Stroke {
    QPolygonF points;
    double speed;
    bool dots;
};

struct Parameter {
    double value;
    double scale = 1; // Wire value = displayed value * scale
    bool writable = true;
};

class Device : public QObject {
public:
    Device(int index, const QString &directory);
    ~Device() override { closePort(projector); closePort(camera); }
    const QString ip, serial, folder;
    QTcpServer projector, camera;
    QMap<QString,Parameter> params;
    QVector<Stroke> strokes;
    QStringList events;
    int pointCount = 0, revision = 0, eventId = 0;
    bool playing = false, rejectPaths = false;
    QPointF cursor{32767,32767};
    QString error;
    bool listen(bool withCamera);
    bool enableCamera();
    void closePort(QTcpServer &server);
    void stop();
    void clear();
    void log(const QString &text);
    void save();
    QVector<Target> targets;
    int selected=-1;
    bool importTargets(const QString &path,QString &reason);
    void removeTargets();
    QPoint wirePoint(QPointF digit) const;
    QByteArray calibration() const;
private:
    QString calibrationPath() const;
    QByteArray findTargets(const QString &name,const QVector<double> &args);
    void updateLight();
    int loops = 0;
    bool fresh = true;
    qint64 duration = 0;
    QElapsedTimer clock;
    QVector<int> cameraParams{10000,20,255,4,1000};
    void accept(QTcpServer &server, bool isCamera);
    void cameraCommand(QTcpSocket *socket, const QByteArray &frame);
    QByteArray command(const QString &name, const QVector<double> &args, const QVector<double> &xy);
    void tick();
    void pause();
};
