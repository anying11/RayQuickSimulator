#include "device.h"
#include <QApplication>
#include <memory>
#include <vector>
#include "window.h"

int main(int argc,char **argv)
{
    bool headless=false;
    for(int i=1;i<argc;++i) if(QByteArray(argv[i])=="--headless")headless=true;
    std::unique_ptr<QCoreApplication> app;
    if(headless)app=std::make_unique<QCoreApplication>(argc,argv);
    else app=std::make_unique<QApplication>(argc,argv);
    app->setApplicationName("RayDeviceSimulator");
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addOption({"headless","Run without a window"});
    cli.addOption({"count","Number of loopback devices (1-8)","N","1"});
    cli.addOption({"data","Directory for calibration, parameters and camera samples","dir",
                   QCoreApplication::applicationDirPath()+"/../data"});
    cli.addOption({"no-camera","Disable camera listeners"});
    cli.process(*app);
    int count=cli.value("count").toInt();
    if(count<1 || count>8){qCritical()<<"--count requires 1..8";return 2;}
    const QString dir=QDir(cli.value("data")).absolutePath();
    std::vector<std::unique_ptr<Device>> devices;
    QList<Device*> list;
    for(int i=1;i<=8;++i){
        devices.emplace_back(std::make_unique<Device>(i,dir));
        Device *device=devices.back().get();
        list<<device;
        if(i<=count && !device->listen(!cli.isSet("no-camera")) && headless)return 1;
    }
    std::unique_ptr<QWidget> window;
    if(!headless){window.reset(makeWindow(list));window->show();}
    return app->exec();
}
