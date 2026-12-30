#include <RayCommInterface/RayCommInterface.h>
#include <iostream>
#include <fstream>
#include <cmath>
#include <memory>
#define CHECK(x) do { if(!(x)){std::cerr<<"FAIL "<<__LINE__<<" "<<#x<<std::endl;return 1;} } while(0)
int exercise(){
 std::vector<std::unique_ptr<rci::RayCommInterface>> clients;
 for(int i=1;i<=8;++i){
    clients.emplace_back(std::make_unique<rci::RayCommInterface>());
    auto &dev=*clients.back();
    std::string ip="127.0.0."+std::to_string(i);
    CHECK(dev.connectToDevice(ip,50000));
    CHECK(dev.isConnected()==1);
    int n=0;
    for(auto &p:dev.getAvailableParams()){
        if(p.permission=="wo") continue;
        bool ok=false;
        if(p.type=="uint32_t"){uint32_t x;ok=dev.readParam(p.name,x);}
        if(p.type=="float"){float x;ok=dev.readParam(p.name,x);}
        if(p.type=="string"){std::string x;ok=dev.readParam(p.name,x);if(p.name=="serial_number")CHECK(x=="SIM0000000"+std::to_string(i));}
        if(p.type=="bool"){bool x;ok=dev.readParam(p.name,x);}
        if(!ok)std::cerr<<p.name<<std::endl;
        CHECK(ok);++n;
    }
    std::string version;
    CHECK(dev.readFirmwareVersion(version));
    std::cout<<ip<<" "<<n<<" params, version "<<version<<std::endl;
    CHECK(dev.writeParam("focalLengthMm",float(i+3)));
    CHECK(dev.writeParam("laserPowerProjecting",uint32_t(80+i)));
    if(i==1){
        CHECK(dev.readCalibrationFileFromDevice("received.yaml"));
        std::ifstream file("received.yaml");
        std::string contents((std::istreambuf_iterator<char>(file)),{});
        std::cout<<"calibration bytes "<<contents.size()<<std::endl;
        CHECK(contents.find("SIM00000001")!=std::string::npos);
        CHECK(contents.find("transform_ray2camera")!=std::string::npos);
    }
 }
 for(int i=1;i<=8;++i){
    auto &dev=*clients.at(i-1);
    float focus=0,flash=0;uint32_t power=0;
    CHECK(dev.readParam("focalLengthMm",focus)&&std::abs(focus-(i+3))<0.01);
    CHECK(dev.readParam("laserPowerProjecting",power)&&power==80+i);
    rci::Figure path;
    for(int j=0;j<1800;++j)path.emplace_back(40*std::cos(j/60.),40*std::sin(j/60.));
    CHECK(dev.addFiguresToProjectionBuffer({path,{{0,0},{10,10}}},5000,flash));
    CHECK(dev.startProjection(0));
    CHECK(dev.stopProjection());
    CHECK(dev.disconnectFromDevice());
 }
 std::cout<<"PASS: 8 SDK clients"<<std::endl;
 return 0;
}

int main(){
    // All clients are destroyed by exercise(). The installed RCI 2.4.10
    // crashes in Asio global scheduler teardown even after TCPdisconnect.
    // This standalone protocol probe must not run the SDK global destructors.
    const int status=exercise();
    std::cout.flush();
    std::cerr.flush();
    std::_Exit(status);
}
