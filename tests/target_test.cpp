#include "targets.h"
#include <QFile>
#include <QLineF>
#include <RayCommInterface/RayCommInterface.h>
#include <RayVision/Calib/RayCalib.h>
#include <RayVision/LaserPose/RayPoseEstimate.h>
#include <iostream>
#define CHECK(x) do { if(!(x)){std::cerr<<"FAIL "<<__LINE__<<" "<<#x<<std::endl;return 1;} } while(0)

int test(int index,int count){
    QString error;
    QFile input(QString("data/%1/targets.txt").arg(index));
    CHECK(input.open(QIODevice::ReadOnly));
    auto targets=projectTargets(input.readAll(),"data/calibration.yaml",error);
    CHECK(targets.size()==count);
    CHECK(projectTargets("P1 1 2 3\nP1 2 3 4","data/calibration.yaml",error).isEmpty());
    rci::RayCommInterface dev;
    CHECK(dev.connectToDevice("127.0.0."+std::to_string(index),50000));
    for(auto &p:dev.getAvailableParams()){
        if(p.type=="bool" && p.permission!="wo"){bool v;CHECK(dev.readParam(p.name,v));}
    }
    rci::point2f hit;
    uint32_t light=0;
    CHECK(dev.moveToPosition(500,true,{65,65}));
    CHECK(dev.readParam("LightValue",light) && light==0);
    CHECK(!dev.findTarget({65,65},2,.1,.01,hit));
    cv::Mat xyz,digits;
    for(const auto &pt:targets){
        auto q=pt.digit;
        CHECK(dev.moveToPosition(500,true,{float(q.x()),float(q.y())}));
        CHECK(dev.readParam("LightValue",light) && light>0);
        CHECK(dev.findTarget({float(q.x()+.01),float(q.y()-.01)},2,.1,.01,hit));
        CHECK(QLineF(q,QPointF(hit.x,hit.y)).length()<.004);
        cv::Mat a=(cv::Mat_<double>(1,3)<<pt.x,pt.y,pt.z);
        cv::Mat b=(cv::Mat_<double>(1,2)<<hit.x*1000.,hit.y*1000.);
        xyz.push_back(a);digits.push_back(b);
    }
    auto calib=rv::loadElmCalibInfo("data");
    cv::Mat r,t;
    CHECK(rv::solveNPnP(xyz,digits,calib,r,t,1));
    std::cout<<"PASS manual "<<xyz.rows<<" points "<<t.t()<<std::endl;
    for(int count:{6,xyz.rows}){
        uint16_t n=0;
        std::vector<rci::point2f> found;
        CHECK(dev.findTargetsInArea({0,0},count==6?50:100,count,5,500,n,found));
        std::cout<<"area "<<count<<" found "<<n<<std::endl;
        CHECK(n==count && found.size()==n);
        cv::Mat subset;
        for(auto q:found){
            cv::Mat row=(cv::Mat_<double>(1,2)<<q.x*1000.,q.y*1000.);
            subset.push_back(row);
        }
        cv::Mat ar,at;
        CHECK(rv::solveRobustNPnP(xyz,subset,calib,ar,at,1));
        std::cout<<"PASS auto "<<n<<" points "<<at.t()<<std::endl;
        CHECK(cv::norm(t-at)<5);
    }
    CHECK(dev.disconnectFromDevice());
    return 0;
}

int main(int argc,char **argv){
    int first=argc>1?std::atoi(argv[1]):1;
    int result=test(first,8) || test(first+1,54);
    std::_Exit(result); // Same SDK shutdown limitation as sdk_test.
}
