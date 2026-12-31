#include "stereo.h"
#include "device.h"
#include <QCoreApplication>
#include <QFile>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <RayVision/BinoPose/RayBinoPose.h>
#include <RayVision/Calib/RayCalib.h>
#include <RayCommInterface/RayCommInterface.h>
#include <iostream>
#define CHECK(x) do { if(!(x)){std::cerr<<"FAIL "<<__LINE__<<" "<<#x<<std::endl;return 1;} } while(0)

int test(const QString &txt,const QString &yaml,const QString &ip){
    QFile file(txt),calibration(yaml);
    CHECK(file.open(QIODevice::ReadOnly)&&calibration.open(QIODevice::ReadOnly));
    auto source=calibration.readAll();
    QString error;
    auto targets=projectTargets(file.readAll(),yaml,error);
    CHECK(!targets.isEmpty());
    // Model axes must agree with the digital control axes, independent of display flipping.
    auto axes=projectTargets("O 0 0 0\nX 100 0 0\nY 0 100 0\n",yaml,error);
    CHECK(axes.size()==3);
    CHECK(axes[1].digit.x()>axes[0].digit.x());
    CHECK(axes[2].digit.y()>axes[0].digit.y());
    QTemporaryDir temp;
    auto saved=temp.filePath("calibration.yaml");
    auto generated=stereoCalibration(source,yaml,targets);
    CHECK(stereoCalibration(generated,yaml,targets)==generated);
    // Downloading before importing targets must work after any scene change.
    CHECK(stereoCalibration(source,yaml)==generated);
    QByteArray observations;
    if(ip.isEmpty()){
        QFile output(saved);CHECK(output.open(QIODevice::WriteOnly));
        CHECK(output.write(generated)==generated.size());output.close();
        observations=stereoObservations(targets,yaml,error);
    }else{
        rci::RayCommInterface dev;
        CHECK(dev.connectToDevice(ip.toStdString(),50000));
        CHECK(dev.readCalibrationFileFromDevice(saved.toStdString()));
        CHECK(dev.disconnectFromDevice());
        QTcpSocket camera;
        camera.connectToHost(ip,50500);CHECK(camera.waitForConnected(3000));
        auto read=[&]{QByteArray data;while(!data.endsWith('$')){if(!camera.bytesAvailable()&&!camera.waitForReadyRead(5000))break;data+=camera.readAll();}return data;};
        CHECK(read()=="^cmd,CAMERA_TYPE,1,2$");
        camera.write("^cmd,test,201,takeShot,$");CHECK(camera.waitForBytesWritten(3000));
        auto frame=read();
        CHECK(frame.startsWith("^cmd,CAMERAPOS,test,201,LEFTPOS,")&&frame.endsWith('$'));
        observations=frame.mid(QByteArray("^cmd,CAMERAPOS,test,201,").size());observations.chop(1);
    }
    rv::MultiBinoInfo cameras;CHECK(cameras.load(saved.toStdString()));
    CHECK(cameras.vec_bino_info.size()==1);
    auto laser=rv::loadElmCalibInfo(temp.path().toStdString());CHECK(laser.isValid());
    rv::BinoAlignData data;
    for(auto &p:targets)data.objectPoints.emplace_back(p.x,p.y,p.z);
    auto fields=observations.split(',');bool left=true;
    for(int i=0;i<fields.size()-1;){
        if(fields[i]=="LEFTPOS"){left=true;++i;continue;}
        if(fields[i]=="RIGHTPOS"){left=false;++i;continue;}
        CHECK(i+1<fields.size());
        (left?data.imagePoints_lcam:data.imagePoints_rcam).emplace_back(fields[i].toFloat(),fields[i+1].toFloat());i+=2;
    }
    CHECK(data.imagePoints_lcam.size()==size_t(std::min(30,int(targets.size()))));
    CHECK(data.imagePoints_rcam.size()==size_t(std::min(30,int(targets.size()))));
    rv::BinoPoseResult result;
    bool ok=rv::solveBinoPosePoints(data,cameras.vec_bino_info[0],result,{},temp.path().toStdString());
    if(!ok)std::cerr<<"Stereo: "<<result.message<<std::endl;
    CHECK(ok);
    cv::Mat xyz(targets.size(),3,CV_64F);
    for(int i=0;i<targets.size();++i){xyz.at<double>(i,0)=targets[i].x;xyz.at<double>(i,1)=targets[i].y;xyz.at<double>(i,2)=targets[i].z;}
    auto solved=result.pose_model_to_laser.transformPoints(xyz);
    double maxError=0;
    for(int i=0;i<targets.size();++i){auto &p=targets[i];cv::Mat expected=(cv::Mat_<double>(1,3)<<p.laserX,p.laserY,p.laserZ);maxError=std::max(maxError,cv::norm(expected-solved.row(i)));}
    CHECK(maxError<0.1);
    cv::Mat digits;rv::projectPoints(xyz,result.pose_model_to_laser.rv,result.pose_model_to_laser.tv,laser,digits);
    for(int i=0;i<targets.size();++i){CHECK(std::abs(digits.at<double>(i,0)/1000-targets[i].digit.x())<0.01);CHECK(std::abs(digits.at<double>(i,1)/1000-targets[i].digit.y())<0.01);}
    CHECK(stereoObservations({},yaml,error).isEmpty());
    std::cout<<"PASS stereo "<<targets.size()<<" model points / "<<data.imagePoints_lcam.size()<<" observations; max laser-frame error "<<maxError<<" mm"<<std::endl;
    return 0;
}
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    if(argc==3 && QByteArray(argv[1])=="--serve"){
        Device board(7,argv[2]),wall(8,argv[2]);
        if(!board.listen(true)||!wall.listen(true))return 1;
        return app.exec();
    }
    if(argc==4 && QByteArray(argv[1])=="--calibration"){
        QFile source(argv[2]),received(argv[3]);
        if(!source.open(QIODevice::ReadOnly)||!received.open(QIODevice::ReadOnly))return 1;
        return stereoCalibration(source.readAll(),argv[2])==received.readAll()?0:1;
    }
    if(argc<3)return 2;
    int status=test(QString::fromLocal8Bit(argv[1]),QString::fromLocal8Bit(argv[2]),argc>3?argv[3]:"");
    std::_Exit(status); // SDK's known global shutdown issue; local device is already destroyed.
}
