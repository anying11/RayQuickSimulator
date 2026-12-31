#include "../src/window.cpp"
#include <RayCommInterface/RayCommInterface.h>
#include <QProcess>
#include <iostream>
#include <cstdlib>
int client(){
 rci::RayCommInterface sdk;
 if(!sdk.connectToDevice("127.0.0.6",50000))return 2;
 for(auto name:{"exchangeXYAxes","reverseXAxis","reverseYAxis"}){bool v;if(!sdk.readParam(name,v))return 3;}
 for(float y:{0.f,10.f}){
  if(!sdk.moveToPosition(500,true,{0,y}))return 4;
  std::cout<<"moved"<<std::endl;std::cin.get();
 }
 sdk.disconnectFromDevice();return 0;
}
QPointF yellow(QWidget* w){
 auto im=w->grab().toImage();double x=0,y=0,n=0;
 for(int j=0;j<im.height();++j)for(int i=0;i<im.width();++i){auto c=im.pixelColor(i,j);if(c.red()>240&&c.green()>210&&c.blue()<180){x+=i;y+=j;++n;}}
 if(!n)return {-1,-1};return {x/n,y/n};
}
int main(int argc,char**argv){
 if(argc>1){int status=client();std::_Exit(status);}
 QApplication app(argc,argv);QTemporaryDir temp;Device d(6,temp.path());
 if(!d.listen(false))return 5;
 std::unique_ptr<QWidget> w(makeWindow({&d}));w->resize(1100,700);w->show();app.processEvents();
 Preview *preview=nullptr;for(auto child:w->findChildren<QWidget*>())if(auto p=dynamic_cast<Preview*>(child))preview=p;
 if(!preview)return 6;
 // Render both the empty scene and a scene containing targets.
 for(int flags=0;flags<8;++flags)for(bool targets:{false,true}){
  d.params["exchangeXYAxes"].value=flags&1;
  d.params["reverseXAxis"].value=(flags>>1)&1;
  d.params["reverseYAxis"].value=(flags>>2)&1;
  d.targets.clear();
  if(targets){Target t{"T",0,0,0,{0,0}};d.targets={t};}
  QProcess child;child.start(argv[0],{"--client"});QPointF points[2];
  for(int i=0;i<2;++i){
   QElapsedTimer limit;limit.start();QByteArray data;
   while(!data.contains("moved")&&limit.elapsed()<5000){app.processEvents();data+=child.readAllStandardOutput();}
   if(!data.contains("moved"))return 7;
   points[i]=yellow(preview);child.write("\n");
  }
  while(child.state()!=QProcess::NotRunning){app.processEvents();}
  if(child.exitCode()||points[0].y()<0||points[1].y()>=points[0].y())return 8;
  std::cout<<"PASS SDK Y+10 moves up, flags="<<flags<<", targets="<<targets<<", pixel Y "<<points[0].y()<<" -> "<<points[1].y()<<std::endl;
 }
}
