// Optional component test linked to RayQuick's existing Release objects.
#include "mydevice.h"
#include <QApplication>
#include <cstdlib>

int exerciseDevice(){
    const QString ip="127.0.0.1",name="201";
    MyDevice device(name,3,ip,ip);
    bool connected=false,camera=false,calib=false;
    QVariantMap params;
    QString error;
    QObject::connect(&device,&MyDevice::pass_connect_info_signals,[&](QString,bool ok){connected=ok;});
    QObject::connect(&device,&MyDevice::get_connect_status_signals,[&](QString,bool ok){camera=ok;});
    QObject::connect(&device,&MyDevice::device_par_init_suce_signals,[&](QString,QVariantMap values){params=values;});
    QObject::connect(&device,&MyDevice::donwload_calib_over_signal,[&](QString){calib=true;});
    QObject::connect(&device,&MyDevice::pass_msg2MainThread,[&](QString,QString msg){error=msg;});
    device.connectToServer(ip,50000);
    QEventLoop loop;
    QTimer::singleShot(500,&loop,&QEventLoop::quit);
    loop.exec();
    qInfo()<<"PROBE"<<connected<<camera<<calib<<params.size()<<params.value("serial_number")<<error;
    if(!connected || !camera || !calib || params.value("serial_number")!="SIM00000001" || !error.isEmpty())return 1;
    if(!device.change_fcous("NULL",name,8.5))return 2;
    device.project_ten("NULL",name,QPointF(0,0),false);
    if(!device.get_is_project())return 3;
    device.stop_project("NULL",name);
    if(device.get_is_project())return 4;
    if(QFile::exists("data/1/targets.txt")){
        std::vector<QPointF> found;
        int matched=-1;
        QObject::connect(&device,&MyDevice::find_all_pos_in_area_signals,
                         [&](QString,QString,std::vector<QPointF> pts){found=pts;});
        QObject::connect(&device,&MyDevice::find_digital_pos_signals,
                         [&](QString,QString,int index){matched=index;});
        if(!device.find_all_pos_in_area("NULL",name,0,0,50,500,8) || found.size()!=8)return 5;
        const auto p=found.front();
        if(!device.changeXY("NULL",name,p.x(),p.y()))return 6;
        if(!device.find_digital_pos("NULL",name,0,p.x(),p.y(),{}) || matched!=0)return 7;
        qInfo()<<"PASS MyDevice automatic and manual search";
    }
    qInfo()<<"PASS MyDevice";
    return 0;
}

int main(int argc,char **argv){
    QApplication app(argc,argv);
    int result=exerciseDevice();
    std::_Exit(result); // See sdk_test.cpp for the Asio global destructor issue.
}
