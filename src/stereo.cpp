#include "stereo.h"
#include <QFile>
#include <QFileInfo>
#include <cmath>
#include <limits>
#include <algorithm>
#include <stdexcept>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QSet>
#include <RayVision/Calib/RayCalib.h>
#include <opencv2/calib3d.hpp>

rv::BinoInfo virtualStereo(const QString &calibrationPath,const QVector<Target> &targets)
{
    QFileInfo file(calibrationPath);
    auto laser=rv::loadElmCalibInfo(file.absolutePath().toStdString(),file.fileName().toStdString());
    if(!laser.isValid()) throw std::runtime_error("Invalid laser calibration");
    cv::Mat zero=cv::Mat::zeros(1,2,CV_64F);
    cv::Mat forward=rv::convertDigit2Ray(zero,laser).getPoint(1).t();
    forward/=cv::norm(forward);
    cv::Mat up=(cv::Mat_<double>(3,1)<<0,1,0);
    cv::Mat right=up.cross(forward);
    right/=cv::norm(right);
    up=forward.cross(right);
    // A fixed roll keeps regular target rows away from horizontal epipolar lines.
    const double angle=0.23;
    cv::Mat x=right*std::cos(angle)+up*std::sin(angle);
    cv::Mat y=-right*std::sin(angle)+up*std::cos(angle);
    rv::BinoInfo b;
    b.distance=2000;
    b.camera_1_info.imageSize=b.camera_2_info.imageSize=cv::Size(8192,6144);
    b.camera_1_info.cameraMatrix=(cv::Mat_<double>(3,3)<<4000,0,4096,0,4000,3072,0,0,1);
    b.camera_2_info.cameraMatrix=b.camera_1_info.cameraMatrix.clone();
    b.camera_1_info.distCoeffs=cv::Mat::zeros(1,5,CV_64F);
    b.camera_2_info.distCoeffs=cv::Mat::zeros(1,5,CV_64F);
    b.R=cv::Mat::eye(3,3,CV_64F);
    b.T=(cv::Mat_<double>(3,1)<<-180,0,0); // Left -> right, mm.
    b.E=(cv::Mat_<double>(3,3)<<0,0,0,0,0,180,0,-180,0);
    b.F=b.camera_2_info.cameraMatrix.inv().t()*b.E*b.camera_1_info.cameraMatrix.inv();
    b.transform_cam2laser=cv::Mat::eye(4,4,CV_64F);
    x.copyTo(b.transform_cam2laser(cv::Rect(0,0,1,3)));
    y.copyTo(b.transform_cam2laser(cv::Rect(1,0,1,3)));
    forward.copyTo(b.transform_cam2laser(cv::Rect(2,0,1,3)));
    if(!targets.isEmpty()){
        cv::Mat center=cv::Mat::zeros(3,1,CV_64F);
        double extent=0;
        for(int j=0;j<3;++j){
            double lo=std::numeric_limits<double>::max(),hi=-lo;
            for(const auto &p:targets){
                double v=j==0?p.laserX:j==1?p.laserY:p.laserZ;
                lo=std::min(lo,v);hi=std::max(hi,v);
            }
            center.at<double>(j)=(lo+hi)/2;
            extent=std::max(extent,hi-lo);
        }
        // The solver retains camera depths 500..12000 mm. Move the virtual
        // camera rig (not the laser/model) to view large scenes within that range.
        b.distance=std::clamp(1.6*extent,1000.,8000.);
        cv::Mat origin=center-forward*b.distance;
        origin.copyTo(b.transform_cam2laser(cv::Rect(3,0,1,3)));
    }
    b.rms_error=b.rmse_lcam2rcam_mm=b.rmse_cam2laser_mm=0;
    return b;
}

QByteArray stereoCalibration(const QByteArray &source,const QString &calibrationPath,const QVector<Target> &targets)
{
    // Use the library's serializer so RayQuick's MultiBinoInfo loader reads exactly
    // the same geometry used for projection. The source file is never overwritten.
    auto b=virtualStereo(calibrationPath,targets);
    QTemporaryDir temp;
    if(!temp.isValid()) throw std::runtime_error("Cannot create calibration temporary directory");
    auto path=temp.filePath("stereo.yaml");
    if(!rv::MultiBinoInfo({b}).save(path.toStdString())) throw std::runtime_error("Cannot save stereo calibration");
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly))throw std::runtime_error("Cannot read stereo calibration");
    QString extra=QString::fromUtf8(f.readAll());
    cv::FileStorage transform(".yaml",cv::FileStorage::WRITE|cv::FileStorage::MEMORY);
    transform<<"transform_ray2camera"<<cv::Mat(b.transform_cam2laser.inv());
    extra+="\n"+QString::fromStdString(transform.releaseAndGetString());
    extra.remove(QRegularExpression("^(%YAML[^\n]*|---|\\.\\.\\.|#[^\n]*)\r?\n",QRegularExpression::MultilineOption));
    cv::FileStorage generated(("%YAML:1.0\n---\n"+extra).toStdString(),cv::FileStorage::READ|cv::FileStorage::MEMORY);
    QSet<QString> keys;
    for(auto it=generated.root().begin();it!=generated.root().end();++it)
        keys.insert(QString::fromStdString((*it).name()));
    QString original=QString::fromUtf8(source);
    const QRegularExpression root("^([A-Za-z_][A-Za-z_0-9]*):",QRegularExpression::MultilineOption);
    auto matches=root.globalMatch(original);
    QVector<QPair<int,QString>> sections;
    while(matches.hasNext()){auto m=matches.next();sections.append({int(m.capturedStart()),m.captured(1)});}
    for(int i=sections.size()-1;i>=0;--i){
        int end=i+1<sections.size()?sections[i+1].first:original.size();
        const auto &key=sections[i].second;
        if(keys.contains(key)||key=="num_bino_info"||key.startsWith("dual_cameras_"))
            original.remove(sections[i].first,end-sections[i].first);
    }
    original.remove(QRegularExpression("^\\.\\.\\.[ \\t]*\r?$",QRegularExpression::MultilineOption));
    return original.trimmed().toUtf8()+"\n"+extra.trimmed().toUtf8()+"\n";
}

QByteArray stereoObservations(const QVector<Target> &targets,const QString &calibrationPath,QString &error)
{
    if(targets.isEmpty()){error="未导入 TXT 标靶";return {};}
    try {
        auto b=virtualStereo(calibrationPath,targets);
        rv::Pose laserToCamera=rv::Pose(b.transform_cam2laser).inv();
        std::vector<cv::Point3d> left3d,right3d;
        for(const auto &p:targets){
            cv::Mat xyz=(cv::Mat_<double>(1,3)<<p.laserX,p.laserY,p.laserZ);
            auto camera=laserToCamera.transformPoints(xyz);
            double x=camera.at<double>(0,0),y=camera.at<double>(0,1),z=camera.at<double>(0,2);
            if(!std::isfinite(z)||z<500||z>12000)continue;
            left3d.emplace_back(x,y,z);right3d.emplace_back(x-180,y,z);
        }
        if(left3d.empty()){error="标靶不在虚拟双目相机前方";return {};}
        std::vector<cv::Point2d> left,right;
        cv::projectPoints(left3d,cv::Vec3d(),cv::Vec3d(),b.camera_1_info.cameraMatrix,b.camera_1_info.distCoeffs,left);
        cv::projectPoints(right3d,cv::Vec3d(),cv::Vec3d(),b.camera_2_info.cameraMatrix,b.camera_2_info.distCoeffs,right);
        QByteArray l="LEFTPOS,",r="RIGHTPOS,";
        std::vector<size_t> visibleIndices;
        auto visible=[](cv::Point2d p){return std::isfinite(p.x)&&std::isfinite(p.y)&&p.x>=0&&p.x<8192&&p.y>=0&&p.y<6144;};
        for(size_t i=0;i<left.size();++i){
            if(!visible(left[i])||!visible(right[i]))continue;
            visibleIndices.push_back(i);
        }
        // RayQuick's default matcher accepts at most 30 observations. Spread
        // the visible subset over the imported list; retain all model points.
        const int count=std::min(size_t(30),visibleIndices.size());
        for(int n=0;n<count;++n){
            auto i=visibleIndices[n*visibleIndices.size()/count];
            l+=QByteArray::number(left[i].x,'f',8)+','+QByteArray::number(left[i].y,'f',8)+',';
            r+=QByteArray::number(right[i].x,'f',8)+','+QByteArray::number(right[i].y,'f',8)+',';
        }
        if(!count){error="标靶超出虚拟双目视野";return {};}
        error=QString("虚拟双目：%1 / %2 对观测（最多 30 对）").arg(count).arg(targets.size());
        return l+r;
    }catch(const std::exception &e){error=QString("虚拟双目失败：%1").arg(e.what());return {};}
}
