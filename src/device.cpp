#include "stereo.h"
#include "device.h"
#include <cmath>
#ifdef Q_OS_LINUX
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#endif

namespace {
QByteArray reply(QString name, bool ok = true, QVector<int> values = {}, QVector<int> coords = {})
{
    QByteArray out = name.toLatin1() + (ok ? ":1:" : ":0:");
    for (const auto *list : {&values, &coords}) {
        out += QByteArray::number(list->size()) + ':';
        for (int v : *list) out += QByteArray::number(v) + ' ';
    }
    return out + "\r\n";
}

// RCI sends two adjacent counted arrays. A space terminates each number.
bool decode(QByteArray line, QString &name, QVector<double> &args, QVector<double> &xy)
{
    auto end = line.indexOf(':');
    if (end <= 0 || end > 80) return false;
    name = QString::fromLatin1(line.left(end));
    auto pos = end + 1;
    for (auto *list : {&args,&xy}) {
        end = line.indexOf(':', pos);
        if (end < 0) return false;
        bool ok;
        int count = line.mid(pos,end-pos).toInt(&ok);
        if (!ok || count < 0 || count > 131072) return false;
        pos = end + 1;
        for (int i=0; i<count; ++i) {
            end = line.indexOf(' ',pos);
            if (end < 0) return false;
            double value = line.mid(pos,end-pos).toDouble(&ok);
            if (!ok || !std::isfinite(value) || std::abs(value)>1e9) return false;
            list->append(value);
            pos = end+1;
        }
    }
    return pos == line.size() && xy.size()%2 == 0;
}

struct Session {
    QByteArray input, file;
    QString key;
    QVector<double> values;
    int ack = 0;
};
}

Device::Device(int index, const QString &directory)
    : ip("127.0.0."+QString::number(index)),
      serial(QString("SIM%1").arg(index,8,10,QChar('0'))),
      folder(QDir(directory).filePath(QString::number(index)))
{
    params = {
        {"currentX",{0,1,false}}, {"currentY",{0,1,false}},
        {"tempValue",{32.0+index/10.,1,false}}, {"humiValue",{48,1,false}},
        {"LightValue",{0,1,false}}, {"PhotoSModel",{0,1,false}},
        {"BJV",{0}}, {"C_voltage",{0}}, {"markSpeed",{5000,0.2}},
        {"jumpSpeed",{10000,0.2}}, {"jumpDelay",{200}}, {"laserOnDelay",{100}},
        {"laserOffDelay",{100}}, {"pointDelayParameter",{50}}, {"pathDelayParameter",{50}},
        {"angleThreshold",{45}}, {"searchRange",{2,327.675}},
        {"roughStep",{0.1,327.675}}, {"accurateStep",{0.01,327.675}},
        {"isLaserOn",{0,1,false}}, {"laserPower",{100,16}}, {"laserPowerProjecting",{110,16}},
        {"laserPowerSearching",{60,16}}, {"laserPowerFree",{70,16}}, {"laserUseTime",{0}},
        {"focalLengthMm",{7.5,100}}, {"focalLengthMmMin",{2,100}}, {"focalLengthMmMax",{13,100}},
        {"isOpenLoopFocus",{0}}, {"currentLaserPower",{0,1,false}}, {"FanModel",{0}},
        {"Fan_Param",{50}}, {"Tem_Hig",{50}}, {"Tim_Low",{30}}, {"cameralaser",{0}},
        {"exchangeXYAxes",{0}}, {"reverseXAxis",{0}}, {"reverseYAxis",{0}}
    };
    QFile file(folder+"/params.json");
    if (file.open(QIODevice::ReadOnly)) {
        auto saved=QJsonDocument::fromJson(file.readAll()).object();
        for (auto it=params.begin();it!=params.end();++it)
            if (it->writable) it->value=saved.value(it.key()).toDouble(it->value);
    }
    QString reason;
    if(QFile::exists(folder+"/targets.txt") && !importTargets(folder+"/targets.txt",reason))log(reason);
    connect(&projector,&QTcpServer::newConnection,this,[this]{accept(projector,false);});
    connect(&camera,&QTcpServer::newConnection,this,[this]{accept(camera,true);});
    auto timer=new QTimer(this);
    connect(timer,&QTimer::timeout,this,[this]{if (playing) tick();});
    timer->start(30);
}

void Device::save()
{
    QJsonObject obj;
    for(auto it=params.begin();it!=params.end();++it)
        if(it->writable) obj.insert(it.key(),it->value);
    QDir().mkpath(folder);
    QSaveFile f(folder+"/params.json");
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(obj).toJson())<0 || !f.commit())
        log("无法保存参数 "+f.errorString());
}

QString Device::calibrationPath() const
{
    const auto local=folder+"/calibration.yaml";
    return QFile::exists(local) ? local : QDir::cleanPath(folder+"/../calibration.yaml");
}

bool Device::importTargets(const QString &path,QString &reason)
{
    QFile input(path);
    if(!input.open(QIODevice::ReadOnly)){reason=input.errorString();return false;}
    if(input.size()>1024*1024){reason="标靶文件超过 1 MiB";return false;}
    auto text=input.readAll();
    if(input.error()!=QFile::NoError){reason=input.errorString();return false;}
    auto next=projectTargets(text,calibrationPath(),reason);
    if(next.isEmpty())return false;
    const QString saved=folder+"/targets.txt";
    if(path!=saved){
        QDir().mkpath(folder);
        QSaveFile out(saved);
        if(!out.open(QIODevice::WriteOnly) || out.write(text)!=text.size() || !out.commit()){
            reason=out.errorString();return false;
        }
    }
    targets=std::move(next);
    selected=-1;
    updateLight();
    log(QString("载入 %1 个标靶  %2").arg(targets.size()).arg(QFileInfo(path).fileName()));
    log("虚拟双目已更新，请在 RayQuick 重新下载并加载设备标定");
    return true;
}

void Device::removeTargets()
{
    QFile file(folder+"/targets.txt");
    if(file.exists() && !file.remove()){log(file.errorString());return;}
    targets.clear();
    selected=-1;
    params["LightValue"].value=0;
    log("已移除标靶；请在 RayQuick 重新下载并加载设备标定");
}

// RCI 2.4.10 ParameterTrans sets these signs when RayQuick reads its axis flags.
QPoint Device::wirePoint(QPointF digit) const
{
    bool swap=params["exchangeXYAxes"].value!=0;
    double sx=params[swap?"reverseXAxis":"reverseYAxis"].value ? 1 : -1;
    double sy=params[swap?"reverseYAxis":"reverseXAxis"].value ? 1 : -1;
    QPoint p(qRound((100+sx*digit.x())*327.675),qRound((100+sy*digit.y())*327.675));
    return swap ? p.transposed() : p;
}

void Device::updateLight()
{
    if(targets.isEmpty())return;
    params["LightValue"].value=0;
    if(!params["isLaserOn"].value)return;
    for(const auto &target:std::as_const(targets)){
        if(QLineF(cursor,wirePoint(target.digit)).length()<=0.35*327.675){
            params["LightValue"].value=3500;
            return;
        }
    }
}

QByteArray Device::findTargets(const QString &name,const QVector<double> &args)
{
    bool area=name=="AutoFindAllTargets";
    bool coded=name=="FindACodePoint";
    if(args.size()<(area?10:5) || targets.isEmpty())return reply(name,false);
    const QPointF center(args[0],args[1]);
    bool rectangle=area && args[2]==0;
    double halfWidth=(rectangle?args[7]:args[2])/2;
    double halfHeight=(rectangle?args[8]:args[2])/2;
    if(halfWidth<=0 || halfHeight<=0)return reply(name,false);
    QVector<int> hits;
    double best=std::numeric_limits<double>::infinity();
    for(int i=0;i<targets.size();++i){
        auto p=wirePoint(targets[i].digit);
        if(area && std::abs(p.x()-32767.5)<args[4] && std::abs(p.y()-32767.5)<args[4])continue;
        if(std::abs(p.x()-center.x())>halfWidth || std::abs(p.y()-center.y())>halfHeight)continue;
        if(area){
            hits.append(i);
            if(args[3]>0 && hits.size()>=args[3])break;
        }else{
            double dist=QLineF(p,center).length();
            if(dist<best){best=dist;hits={i};}
        }
    }
    QVector<int> xy,values;
    for(int i:hits){
        auto &target=targets[i];
        if(coded){
            static const QRegularExpression suffix("(\\d+)$");
            bool ok=false;
            int code=suffix.match(target.name).captured(1).toInt(&ok);
            if(!ok || code>255)return reply(name,false);
            values.append(code);
        }
        auto p=wirePoint(target.digit);
        xy<<p.x()<<p.y();
        target.found=true;
        if(!area)selected=i;
    }
    log(area ? QString("区域搜索命中 %1 个标靶").arg(hits.size()) :
        hits.isEmpty() ? "搜索范围内无标靶" : "找到标靶 "+targets[hits.first()].name);
    return reply(name,area || !hits.isEmpty(),values,xy);
}

QByteArray Device::calibration() const
{
    QFile f(calibrationPath());
    if(!f.open(QIODevice::ReadOnly) || f.size()>4*1024*1024) return {};
    QByteArray content;
    try { content=stereoCalibration(f.readAll(),calibrationPath(),targets); }
    catch(const std::exception &e){qWarning()<<"Virtual calibration:"<<e.what();return {};}
    return content.replace("SN: SIM00000001","SN: "+serial.toLatin1());
}

void Device::log(const QString &text)
{
    QString line=QTime::currentTime().toString("HH:mm:ss.zzz")+"  "+text;
    events.append(line);
    if(events.size()>300) events.removeFirst();
    ++eventId;
    qInfo().noquote()<<ip<<line;
}

bool Device::enableCamera()
{
    if(camera.isListening()) return true;
    if(!camera.listen(QHostAddress(ip),50500)) {
        error=ip+":50500 "+camera.errorString(); log(error); return false;
    }
    log("相机服务已启动"); return true;
}

bool Device::listen(bool withCamera)
{
    error.clear();
    if(!projector.isListening() && !projector.listen(QHostAddress(ip),50000)){
        error=ip+":50000 "+projector.errorString(); log(error); return false;
    }
#ifdef Q_OS_LINUX
    // Keep the negotiated MSS below RCI's 10 KiB receive buffer on loopback.
    int mss=4096;
    if(setsockopt(projector.socketDescriptor(),IPPROTO_TCP,TCP_MAXSEG,&mss,sizeof(mss))!=0)
        log("TCP_MAXSEG 设置失败，建议使用本地标定缓存");
#endif
    log("投影服务已启动");
    if(withCamera && !enableCamera()){closePort(projector);return false;}
    return true;
}

void Device::closePort(QTcpServer &server)
{
    server.close();
    for(auto socket:server.findChildren<QTcpSocket*>()) socket->abort();
}

void Device::stop()
{
    closePort(projector); closePort(camera); pause();
    log("模拟设备已离线");
}

void Device::accept(QTcpServer &server,bool isCamera)
{
    while(auto s=server.nextPendingConnection()){
        const QString channel=isCamera?"相机":"设备";
        s->setReadBufferSize(2*1024*1024);
        s->setSocketOption(QAbstractSocket::LowDelayOption,1);
        log(channel+"已连接");
        connect(s,&QTcpSocket::disconnected,this,[this,s,channel]{
            log(channel+"已断开"); s->deleteLater();
        });
        if(isCamera) QTimer::singleShot(200,s,[s]{
            if(s->state()==QTcpSocket::ConnectedState) s->write("^cmd,CAMERA_TYPE,1,2$");
        });
        connect(s,&QTcpSocket::readyRead,this,[this,s,isCamera,state=Session{}]() mutable {
            auto &buf=state.input;
            buf+=s->readAll();
            if(buf.size()>2*1024*1024 || s->bytesToWrite()>4*1024*1024){s->abort();return;}
            while(!buf.isEmpty()){
                if(isCamera){
                    auto end=buf.indexOf('$');
                    if(end<0) return;
                    auto start=buf.lastIndexOf('^',end);
                    if(start>=0) cameraCommand(s,buf.mid(start+1,end-start-1));
                    buf.remove(0,end+1);
                    continue;
                }
                if(state.ack){
                    const auto ack="pack:"+QByteArray::number(state.ack);
                    if(buf.size()<ack.size()) return;
                    if(!buf.startsWith(ack)){log("标定分包确认异常");s->abort();return;}
                    buf.remove(0,ack.size());
                    if(state.file.isEmpty()){state.ack=0;continue;}
                }else{
                    auto end=buf.indexOf('\n');
                    if(end<0) return;
                    auto line=buf.left(end);
                    if(line.endsWith('\r'))line.chop(1);
                    buf.remove(0,end+1);
                    if(line.isEmpty())continue;
                    QString name;
                    QVector<double> args,xy;
                    if(!decode(line,name,args,xy)){log("格式错误，断开当前会话");s->abort();return;}
                    if(params.contains(name)){
                        state.key=name;state.values=args;continue;
                    }
                    if(name=="ReadParam" || name=="WriteParam"){
                        auto key=std::exchange(state.key,QString());
                        auto it=params.find(key);
                        if(name=="ReadParam" && it!=params.end()){
                            auto value=QByteArray::number(it->value*it->scale,'f',6);
                            s->write(key.toLatin1()+":"+value+"\r\n");
                            log("读取  "+key+" = "+QString::number(it->value));
                        }else{
                            bool ok=it!=params.end() && it->writable && state.values.size()==1;
                            if(ok){
                                it->value=state.values.first()/it->scale;
                                save();log("写入  "+key+" = "+QString::number(it->value));
                            }
                            s->write(reply(name,ok));
                        }
                        continue;
                    }
                    if(name!="RecvYmalFile"){
                        log(name+"  坐标点 "+QString::number(xy.size()/2));
                        s->write(command(name,args,xy));continue;
                    }
                    auto yaml=calibration();
                    if(yaml.isEmpty()){log("缺少标定文件");s->write(reply(name,false));continue;}
                    state.file="RecvYmalFile,"+QByteArray::number(yaml.size())+","+yaml;
                }
                // RCI acknowledges each block and treats a short block as EOF.
                int size=4084;
#ifdef Q_OS_LINUX
                socklen_t len=sizeof(size);
                if(getsockopt(s->socketDescriptor(),IPPROTO_TCP,TCP_MAXSEG,&size,&len)!=0) size=4084;
#endif
                if(size>10000)size=state.file.size()+1;
                if(state.file.size()==size)state.file.append('\n');
                s->write(state.file.left(size));
                state.file.remove(0,size);
                ++state.ack;
            }
        });
    }
}

void Device::cameraCommand(QTcpSocket *socket,const QByteArray &frame)
{
    auto fields=frame.split(',');
    if(fields.size()<4 || fields[0]!="cmd")return;
    const auto op=fields[3];
    log("相机  "+QString::fromUtf8(op.left(60)));
    if(op!="takeShot")return;
    // Imported targets generate observations. Explicit replay remains available without targets.
    QFile file(folder+"/camera.json");
    QByteArray data;
    if(!targets.isEmpty()){
        QString reason;
        data=stereoObservations(targets,calibrationPath(),reason);
        log(reason);
    }
    else if(file.open(QIODevice::ReadOnly)){
        auto obj=QJsonDocument::fromJson(file.readAll()).object();
        auto left=obj["left"].toArray(),right=obj["right"].toArray();
        if(!left.isEmpty() && left.size()==right.size() && left.size()<=2000){
            for(auto key:{"left","right"}){
                data+=QByteArray(key=="left"?"LEFTPOS,":"RIGHTPOS,");
                for(auto v:obj[key].toArray()){
                    auto pt=v.toArray();
                    if(pt.size()!=2 || !pt[0].isDouble() || !pt[1].isDouble()){
                        log("回放坐标格式无效");return;
                    }
                    data+=QByteArray::number(pt[0].toDouble())+','+QByteArray::number(pt[1].toDouble())+',';
                }
            }
        }
    }
    if(data.isEmpty()){data="NOT_MOVE,";log("没有可用双目观测，返回 NOT_MOVE");}
    socket->write("^cmd,CAMERAPOS,"+fields[1]+","+fields[2]+","+data+"$");
}

void Device::pause()
{
    playing=false;
    fresh=true;
    params["isLaserOn"].value=0;
    updateLight();
    params["currentLaserPower"].value=0;
}

void Device::clear()
{
    pause();
    strokes.clear();pointCount=0;duration=0;++revision;
}

void Device::tick()
{
    if(!playing || !pointCount)return;
    qint64 elapsed=clock.elapsed();
    if(loops>0 && elapsed>=duration*loops){cursor=strokes.last().points.last();pause();return;}
    // Approximate preview only: distribute time evenly over point indices.
    int i=int(elapsed%duration*pointCount/duration);
    for(const auto &stroke:std::as_const(strokes)){
        if(i<stroke.points.size()){cursor=stroke.points[i];break;}
        i-=stroke.points.size();
    }
}

QByteArray Device::command(const QString &name,const QVector<double> &args,const QVector<double> &xy)
{
    if(name=="R_SN")return reply("R_SN-"+serial);
    if(name=="R_UID")return reply("R_UID-"+serial);
    if(name=="R_KEY")return reply("R_KEY-SIMULATION");
    if(name=="ReadVersion")return reply("Version-2.4.10");
    if(name=="InquiryLightValue"){
        updateLight();
        return reply(name,true,{int(params["LightValue"].value)});
    }
    if(name=="ReadBatterySoc")return reply(name,true,{9600});
    if(name=="GetCameraParams")return reply(name,true,cameraParams);
    if(name=="SetCameraParams" && args.size()>=5){
        for(int i=0;i<5;++i) cameraParams[i]=int(args[i]);
        return reply(name);
    }
    if(name=="AddToData" || name=="MatrixLaser"){
        if(rejectPaths || xy.isEmpty() || args.isEmpty())return reply(name,false);
        if(fresh || name=="MatrixLaser")clear();
        if(pointCount+xy.size()/2>500000 || strokes.size()>=10000)return reply(name,false);
        Stroke stroke{{},args[0],name=="MatrixLaser"};
        double length=0;
        for(int i=0;i<xy.size();i+=2){
            QPointF p(xy[i],xy[i+1]);
            if(!stroke.points.isEmpty())length+=QLineF(stroke.points.last(),p).length();
            stroke.points<<p;
        }
        // Estimated microseconds, not a measurement of the controller.
        int us=int(qBound(1000.,1000.*length/qMax(1.,stroke.speed)+stroke.points.size()*50.,1.e8));
        duration+=us/1000;
        pointCount+=stroke.points.size();strokes.append(std::move(stroke));
        fresh=false;++revision;
        if(name=="AddToData")return reply(name,true,{us});
    }
    if(name=="PolygonLaserOn" || name=="MatrixLaser"){
        if(!pointCount || rejectPaths)return reply(name,false);
        loops=name=="MatrixLaser"?0:qBound(0,int(args.value(0)),65535);
        playing=true;fresh=true;clock.start();
        params["isLaserOn"].value=1;
        params["currentLaserPower"].value=params["laserPowerProjecting"].value;
        return reply(name);
    }
    if(name=="PauseLaser" || name=="FinishLaser"){pause();return reply(name);}
    if(name=="OpenLaser"){params["isLaserOn"].value=1;return reply(name);}
    if((name=="MovePosition" || name=="MovePositionWithRange") && args.size()>=4){
        cursor={args[2],args[3]};
        params["currentX"].value=cursor.x()/327.675-100;
        params["currentY"].value=cursor.y()/327.675-100;
        params["isLaserOn"].value=args[1];
        updateLight();
        return reply(name);
    }
    if(name=="FindRangeRough" || name=="FindACodePoint" || name=="AutoFindAllTargets")
        return findTargets(name,args);
    if(name=="OpenLoopFocusAdd" || name=="OpenLoopFocusSub"){
        auto &focus=params["focalLengthMm"].value;
        focus+=name.endsWith("Add")?0.1:-0.1;
        focus=qMin(params["focalLengthMmMax"].value,qMax(focus,params["focalLengthMmMin"].value));
        save();return reply(name,true,{qRound(focus*100)});
    }
    if(name=="takePhotos" || name=="openFlashLed" || name=="UseTempParams" ||
       name=="Backups" || name=="ProjectLOGO" || name=="ProjectCrossImg")return reply(name);
    log("未支持，已拒绝  "+name);
    return reply(name,false);
}
