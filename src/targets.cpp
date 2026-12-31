#include "targets.h"
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <RayVision/Calib/RayCalib.h>
#include <cmath>

QVector<Target> projectTargets(const QByteArray &text, const QString &calibrationPath, QString &error)
{
    QVector<Target> points;
    QSet<QString> names;
    const QRegularExpression separators("[,，\\s]+");
    int row=0;
    for (const auto &line : QString::fromUtf8(text).split('\n')) {
        ++row;
        auto s=line.trimmed();
        if (s.isEmpty() || s.startsWith('#') || s.startsWith("//")) continue;
        const auto fields=s.split(separators,Qt::SkipEmptyParts);
        const int offset=fields.size()==4 ? 1 : 0;
        QString name=offset ? fields.first() : "P"+QString::number(points.size());
        bool ok=fields.size()==offset+3 && !names.contains(name) && !s.contains(QChar::ReplacementCharacter);
        double xyz[3]={};
        for(int j=0;j<3 && ok;++j){
            xyz[j]=fields[j+offset].toDouble(&ok);
            ok=ok && std::isfinite(xyz[j]) && std::abs(xyz[j])<=1e8;
        }
        if(!ok || points.size()>=2000){
            error=QString("第 %1 行无效。需要唯一点名和 XYZ 数值，最多 2000 点。").arg(row);
            return {};
        }
        names.insert(name);
        points.append(Target{name,xyz[0],xyz[1],xyz[2],{}});
    }
    if(points.isEmpty()){error="没有可用的 XYZ 标靶点";return {};}
    try {
        QFileInfo file(calibrationPath);
        if(!file.isFile()){error="未找到设备标定文件";return {};}
        auto calib=rv::loadElmCalibInfo(file.absolutePath().toStdString(),file.fileName().toStdString());
        if(!calib.isValid()){error="设备标定文件无效";return {};}
        cv::Mat model(points.size(),3,CV_64F);
        for(int i=0;i<model.rows;++i){
            const auto &p=points[i];
            model.at<double>(i,0)=p.x;
            model.at<double>(i,1)=p.y;
            model.at<double>(i,2)=p.z;
        }
        cv::Mat center(3,1,CV_64F);
        double span[3];
        for(int j=0;j<3;++j){
            double lo,hi;
            cv::minMaxLoc(model.col(j),&lo,&hi);
            center.at<double>(j)=(lo+hi)/2;
            span[j]=hi-lo;
        }
        // Rotate the virtual installation 180 degrees about model X so model Y
        // increases with digital Y. This is a proper rigid rotation (Z also
        // reverses), shared by laser projection and stereo observations.
        // Keep original XYZ unchanged and offset long walls from the blind zone.
        const double extent=std::max({span[0],span[1],span[2],100.});
        cv::Mat aim=(cv::Mat_<double>(1,2) << (span[1]>2*span[0]?15000.:0.),
                                               (span[0]>2*span[1]?15000.:0.));
        auto ray=rv::convertDigit2Ray(aim,calib);
        const cv::Mat rotation=(cv::Mat_<double>(3,1)<<std::acos(-1.),0.,0.);
        const cv::Mat installation=(cv::Mat_<double>(3,3)<<1.,0.,0.,0.,-1.,0.,0.,0.,-1.);
        cv::Mat translation=ray.getPoint(1.6*extent).t()-installation*center;
        cv::Mat digits;
        rv::projectPoints(model,rotation,translation,calib,digits);
        for(int i=0;i<model.rows;++i){
            points[i].laserX=points[i].x+translation.at<double>(0);
            points[i].laserY=-points[i].y+translation.at<double>(1);
            points[i].laserZ=-points[i].z+translation.at<double>(2);
            for(int j=0;j<2;++j){
                double d=digits.at<double>(i,j);
                if(!std::isfinite(d) || d<calib.DigitMinMax.min.at<double>(j) ||
                   d>calib.DigitMinMax.max.at<double>(j) || std::abs(d)>100000){
                    error=points[i].name+" 超出模拟设备标定范围";return {};
                }
                if(j==0)points[i].digit.setX(d/1000.);else points[i].digit.setY(d/1000.);
            }
        }
    } catch(const std::exception &e){
        error=QString("标靶投影失败 %1").arg(QString::fromUtf8(e.what()));
        return {};
    }
    return points;
}
