#include "window.h"
#include "device.h"
#include <QtWidgets>
#include <cmath>

namespace {
int clients(const QTcpServer &server)
{
    int count=0;
    for(auto s:server.findChildren<QTcpSocket*>())
        if(s->state()==QTcpSocket::ConnectedState)++count;
    return count;
}

class Preview : public QWidget {
public:
    Device *device=nullptr;
    bool fit=false;
    int clearedRevision=-1;
    double zoom=1.;
    QPointF offset;
    QPointF pressPosition, pressOffset;
    bool pressed=false, dragging=false;
    void resetZoom(){zoom=1.;offset={};update();}
    void zoomAt(double factor,QPointF position){
        const double next=qBound(0.1,zoom*factor,20.);
        const QPointF anchor=position-QPointF(width()/2.,height()/2.);
        offset=anchor+(offset-anchor)*(next/zoom);
        zoom=next;
        update();
    }
    QVector<QPointF> markers;
    std::function<void(int)> pick;
    explicit Preview(QWidget *parent=nullptr):QWidget(parent){setMinimumSize(320,240);setToolTip("左键拖动平移，单击选中标靶；滚轮缩放；复位恢复初始视图");}
protected:
    void wheelEvent(QWheelEvent *e) override
    {
        const int delta=e->angleDelta().y();
        if(!delta){e->ignore();return;}
        zoomAt(std::pow(1.2,delta/120.),e->position());
        e->accept();
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if(e->button()!=Qt::LeftButton){QWidget::mousePressEvent(e);return;}
        pressed=true;
        dragging=false;
        pressPosition=e->position();
        pressOffset=offset;
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if(!pressed || !(e->buttons() & Qt::LeftButton)){QWidget::mouseMoveEvent(e);return;}
        const QPointF delta=e->position()-pressPosition;
        if(!dragging && delta.manhattanLength()>=QApplication::startDragDistance()){
            dragging=true;
            setCursor(Qt::ClosedHandCursor);
        }
        if(dragging){offset=pressOffset+delta;update();}
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if(e->button()!=Qt::LeftButton || !pressed){QWidget::mouseReleaseEvent(e);return;}
        pressed=false;
        unsetCursor();
        if(dragging){
            offset=pressOffset+e->position()-pressPosition;
            dragging=false;
            update();
        }else{
            double closest=14;
            int selected=-1;
            for(int i=0;i<markers.size();++i){
                double d=QLineF(markers[i],e->position()).length();
                if(d<closest){closest=d;selected=i;}
            }
            if(selected>=0 && pick)pick(selected);
        }
        e->accept();
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(),QColor("#101e2a"));
        const bool showProjection=device && device->revision!=clearedRevision;
        QRectF box(0,0,65535,65535);
        if(fit && showProjection && device->pointCount){
            box=device->strokes.first().points.boundingRect();
            for(const auto &s:std::as_const(device->strokes)){
                auto b=s.points.boundingRect();
                box.setCoords(qMin(b.left(),box.left()),qMin(b.top(),box.top()),
                              qMax(b.right(),box.right()),qMax(b.bottom(),box.bottom()));
            }
            if(box.width()<2 && box.height()<2)box.adjust(-100,-100,100,100);
        }
        if(fit && device && !device->targets.isEmpty()){
            QPolygonF points;
            for(const auto &target:std::as_const(device->targets))points<<device->wirePoint(target.digit);
            auto bounds=points.boundingRect().adjusted(-600,-600,600,600);
            box=showProjection && device->pointCount?box.united(bounds):bounds;
        }
        const double scale=zoom*qMin((width()-64)/qMax(1.,box.width()),(height()-64)/qMax(1.,box.height()));
        QTransform tr;
        tr.translate(width()/2.+offset.x(),height()/2.+offset.y());
        if(device){
            // Undo the SDK axis mapping: positive X moves right, positive Y moves up.
            // Apply the same transform to targets, projection paths and cursor.
            const QPointF origin=device->wirePoint({0,0});
            const QPointF dx=device->wirePoint({10,0})-origin;
            const QPointF dy=device->wirePoint({0,10})-origin;
            auto sign=[](double v){return (v>0)-(v<0);};
            tr=QTransform(sign(dx.x())*scale,-sign(dy.x())*scale,
                          sign(dx.y())*scale,-sign(dy.y())*scale,tr.dx(),tr.dy());
        }else tr.scale(scale,-scale);
        tr.translate(-box.center().x(),-box.center().y());
        p.setPen(QColor("#203442"));
        for(int i=-10;i<=10;++i){
            p.drawLine(width()/2+i*36,0,width()/2+i*36,height());
            p.drawLine(0,height()/2+i*36,width(),height()/2+i*36);
        }
        p.setPen(QPen(QColor("#425b69"),1,Qt::DashLine));
        p.drawRect(tr.mapRect(QRectF(0,0,65535,65535)));
        p.drawLine(width()/2,0,width()/2,height());
        p.drawLine(0,height()/2,width(),height()/2);
        if(!device)return;
        p.setRenderHint(QPainter::Antialiasing);
        QPointF last;
        bool first=true;
        if(showProjection)for(const auto &s:std::as_const(device->strokes)){
            auto pts=tr.map(s.points);
            if(!first){
                p.setPen(QPen(QColor("#ec995a"),1,Qt::DashLine));
                p.drawLine(last,pts.first());
            }
            first=false;
            last=pts.last();
            if(s.dots || pts.size()==1){
                p.setPen(QPen(QColor("#45e4ba"),4,Qt::SolidLine,Qt::RoundCap));
                p.drawPoints(pts);
            }else{
                p.setPen(QPen(QColor("#45e4ba"),1.7));
                p.drawPolyline(pts);
            }
        }
        markers.clear();
        QVector<QRectF> labels;
        for(int i=0;i<device->targets.size();++i){
            const auto &target=device->targets.at(i);
            const auto pt=tr.map(QPointF(device->wirePoint(target.digit)));
            markers.append(pt);
            bool selected=i==device->selected;
            QColor color=selected?"#ffb862":target.found?"#41e5ac":"#c7eaff";
            p.setPen(QPen(color,selected?2:1.3));
            p.setBrush(QColor("#162a3b"));
            double radius=device->targets.size()>20?3.5:6.;
            p.drawEllipse(pt,radius,radius);
            if(selected)p.drawEllipse(pt,10,10);
            QRectF label(pt.x()+9,pt.y()-21,p.fontMetrics().horizontalAdvance(target.name)+6,19);
            if(label.right()>width())label.moveRight(pt.x()-9);
            bool overlap=false;
            for(const auto &other:labels)if(label.intersects(other)){overlap=true;break;}
            if(!overlap || selected){
                p.fillRect(label,QColor("#101e2a"));
                p.drawText(label,Qt::AlignCenter,target.name);
                labels.append(label);
            }
        }
        if((!showProjection || !device->pointCount) && device->targets.isEmpty()){
            p.setPen(QColor("#b8ccd7"));
            p.drawText(rect().translated(0,-45),Qt::AlignCenter,"等待 RayQuick 下发轨迹");
        }
        if(showProjection && (device->playing || device->params["isLaserOn"].value)){
            p.setPen(Qt::NoPen);
            p.setBrush(QColor("#fbe29b"));
            p.drawEllipse(tr.map(device->cursor),5,5);
        }
        p.setPen(QColor("#9db8c7"));
        p.drawText(14,21,QString("%1  ·  %2%").arg(fit?"局部视图":"数字量范围  0 – 65535").arg(qRound(zoom*100)));
        p.drawText(14,height()-12,device->targets.isEmpty()?"绿色  投影路径      橙色  图形间跳转示意      黄色  模拟位置":"浅蓝  标靶    绿色  已找到    橙色  选中    黄色  光点");
    }
};

class Window : public QWidget {
    QList<Device*> devices;
    Device *current=nullptr;
    QListWidget *list=new QListWidget;
    QLabel *title=new QLabel, *status=new QLabel,*summary=new QLabel,*calib=new QLabel;
    QCheckBox *online=new QCheckBox("投影设备"), *cam=new QCheckBox("相机"), *fault=new QCheckBox("模拟轨迹写入失败");
    Preview *preview=new Preview;
    QPlainTextEdit *log=new QPlainTextEdit;
    QTableWidget *table=new QTableWidget;
    QTabWidget *tabs=new QTabWidget;
    QTableWidget *points=new QTableWidget;
    QLabel *info=new QLabel;
    void showTargets()
    {
        QSignalBlocker block(points);
        points->setRowCount(current->targets.size());
        tabs->setTabText(0,QString("标靶  %1").arg(current->targets.size()));
        for(int i=0;i<current->targets.size();++i){
            const auto &pt=current->targets.at(i);
            QStringList cells{pt.name,QString::number(pt.digit.x(),'f',3),QString::number(pt.digit.y(),'f',3)};
            for(int j=0;j<3;++j)points->setItem(i,j,new QTableWidgetItem(cells[j]));
        }
        points->setCurrentCell(-1,-1);
        tabs->setCurrentIndex(current->targets.isEmpty()?1:0);
        lastLog=-1;
    }
    int lastLog=-1, lastRevision=-1;
    bool lastPlaying=false;

    void refresh()
    {
        for(int i=0;i<devices.size();++i){
            auto d=devices[i];
            QString state=!d->projector.isListening()?"已关闭":clients(d->projector)?"已连接":"等待连接";
            QString text=QString("%2   %1").arg(state,d->ip);
            if(list->item(i)->text()!=text)list->item(i)->setText(text);
        }
        if(!current)return;
        auto d=current;
        title->setText(d->serial+"     "+d->ip);
        status->setText(QString("设备连接  %1     相机连接  %2").arg(clients(d->projector)).arg(clients(d->camera)));
        online->setChecked(d->projector.isListening());
        cam->setChecked(d->camera.isListening());
        cam->setEnabled(online->isChecked());
        fault->setChecked(d->rejectPaths);
        if(lastRevision!=d->revision || d->playing || lastPlaying || lastLog!=d->eventId){
            summary->setText(QString("%1     %2 个图形    %3 个点    速度 %4")
                .arg(d->playing?"循环预览":d->pointCount?"已缓存":"空闲")
                .arg(d->strokes.size()).arg(d->pointCount)
                .arg(d->strokes.isEmpty()?0:d->strokes.last().speed));
            preview->update();
            lastRevision=d->revision;lastPlaying=d->playing;
        }
        if(lastLog==d->eventId)return;
        int found=0;
        for(int i=0;i<d->targets.size();++i){
            bool hit=d->targets[i].found;
            found+=hit;
            points->item(i,0)->setForeground(QColor(hit?"#078265":"#18364a"));
        }
        if(d->selected>=0 && points->currentRow()!=d->selected){QSignalBlocker block(points);points->selectRow(d->selected);}
        QString details=QString("已找到 %1 / %2    光强 %3").arg(found).arg(d->targets.size()).arg(d->params["LightValue"].value);
        if(d->selected>=0){
            const auto &pt=d->targets.at(d->selected);
            details+=QString("\n%1   XYZ (mm)\n%2, %3, %4").arg(pt.name).arg(pt.x).arg(pt.y).arg(pt.z);
        }
        info->setText(details);
        int delta=d->eventId-lastLog;
        if(lastLog<0 || delta>d->events.size())log->setPlainText(d->events.join('\n'));
        else log->appendPlainText(d->events.sliced(d->events.size()-delta).join('\n'));
        log->verticalScrollBar()->setValue(log->verticalScrollBar()->maximum());
        lastLog=d->eventId;
        for(int i=0;i<table->rowCount();++i){
            auto value=QString::number(d->params[table->item(i,0)->text()].value,'g',8);
            if(table->item(i,1)->text()!=value)table->item(i,1)->setText(value);
        }
    }

    void select(int i)
    {
        current=devices.at(i);
        preview->device=current;
        preview->clearedRevision=-1;
        preview->markers.clear();
        preview->resetZoom();
        showTargets();
        lastLog=-1;lastRevision=-1;
        calib->setText(current->calibration().isEmpty()?"缺少标定文件":"标定文件已就绪");
        refresh();
    }

    void exportCsv()
    {
        auto path=QFileDialog::getSaveFileName(this,"保存数字坐标",current->serial+".csv","CSV (*.csv)");
        if(path.isEmpty())return;
        QSaveFile file(path);
        if(!file.open(QIODevice::WriteOnly)){QMessageBox::warning(this,"保存失败",file.errorString());return;}
        QTextStream out(&file);
        out<<"figure,point,x,y,speed,dots\n";
        int f=0;
        for(const auto &s:std::as_const(current->strokes)){
            ++f;int i=0;
            for(auto pt:s.points)out<<f<<','<<++i<<','<<pt.x()<<','<<pt.y()<<','<<s.speed<<','<<int(s.dots)<<'\n';
        }
        out.flush();
        if(!file.commit())QMessageBox::warning(this,"保存失败",file.errorString());
    }
public:
    explicit Window(const QList<Device*> &all):devices(all)
    {
        setWindowTitle("RayDeviceSimulator · 投影设备模拟器");
        resize(1160,750);
        setStyleSheet(R"(
          QWidget {font-size:13px;color:#18364a;}
          Window,QWidget#panel { background:#f1f5f7; }
          QLabel#title {font-size:19px;font-weight:600;}
          QLabel#hint {color:#506b7e;}
          QListWidget,QPlainTextEdit,QTableWidget {background:white;border:1px solid #d3e1e8;border-radius:6px;}
          QListWidget::item {padding:9px 12px;border-radius:5px;}
          QListWidget::item:selected {background:#0b796a;color:white;}
          QPushButton {border:1px solid #bed0db;border-radius:5px;background:white;padding:7px 10px;}
          QPushButton:hover {border-color:#078672;color:#067062;}
          QPushButton#primary {background:#087869;color:white;border-color:#087869;}
          QHeaderView::section {background:#e5edf2;border:0;padding:5px;}
          QTabWidget::pane {border:0;}
          QTabBar::tab {padding:8px 12px;background:#dfe8ed;}
          QTabBar::tab:selected {background:white;color:#087869;}
        )");
        setObjectName("panel");title->setObjectName("title");calib->setObjectName("hint");
        auto layout=new QVBoxLayout(this);
        layout->setContentsMargins(18,16,18,16);layout->setSpacing(12);
        auto bar=new QHBoxLayout;
        auto brand=new QLabel("RayDevice   /   设备模拟器");
        brand->setObjectName("title");
        bar->addWidget(brand);bar->addStretch();
        bar->addWidget(new QLabel("仅本机通信     TCP 50000  投影     50500  相机     "));
        auto startAll=new QPushButton("全部启动");
        startAll->setObjectName("primary");
        auto stopAll=new QPushButton("全部关闭");
        bar->addWidget(startAll);bar->addWidget(stopAll);layout->addLayout(bar);
        auto body=new QHBoxLayout;layout->addLayout(body,1);
        list->setFixedWidth(198);body->addWidget(list);
        for(int i=0;i<8;++i)list->addItem(new QListWidgetItem);
        auto center=new QVBoxLayout;body->addLayout(center,1);
        auto nameBar=new QHBoxLayout;
        nameBar->addWidget(title);nameBar->addStretch();nameBar->addWidget(status);
        center->addLayout(nameBar);
        auto switches=new QHBoxLayout;
        for(auto box:{online,cam,fault})switches->addWidget(box);
        switches->addStretch();switches->addWidget(calib);
        center->addLayout(switches);
        fault->setToolTip("故障测试：拒绝接收轨迹及启动投影。正常联调请勿勾选。");
        center->addWidget(preview,1);
        auto viewTools=new QHBoxLayout;
        viewTools->addWidget(new QLabel("左键拖动平移 · 滚轮缩放"));
        viewTools->addStretch();
        auto zoomOut=new QPushButton("−");
        auto zoomIn=new QPushButton("+");
        auto zoomReset=new QPushButton("复位");
        zoomOut->setToolTip("缩小");zoomIn->setToolTip("放大");
        zoomReset->setToolTip("恢复初始缩放和视图中心");
        for(auto button:{zoomOut,zoomIn,zoomReset})viewTools->addWidget(button);
        connect(zoomOut,&QPushButton::clicked,this,[this]{preview->zoomAt(1./1.2,QPointF(preview->width()/2.,preview->height()/2.));});
        connect(zoomIn,&QPushButton::clicked,this,[this]{preview->zoomAt(1.2,QPointF(preview->width()/2.,preview->height()/2.));});
        connect(zoomReset,&QPushButton::clicked,this,[this]{preview->resetZoom();});
        center->addLayout(viewTools);
        auto tools=new QHBoxLayout;
        tools->addWidget(summary);tools->addStretch();
        auto fit=new QCheckBox("适配图形");preview->fit=!all.first()->targets.isEmpty();fit->setChecked(preview->fit);tools->addWidget(fit);
        auto csv=new QPushButton("导出 CSV");tools->addWidget(csv);
        auto reset=new QPushButton("清空预览");tools->addWidget(reset);
        center->addLayout(tools);
        log->setReadOnly(true);log->setMaximumBlockCount(300);
        log->setFixedHeight(145);center->addWidget(log);
        auto side=new QVBoxLayout;body->addLayout(side);
        auto files=new QHBoxLayout;
        auto load=new QPushButton("导入标靶 TXT");
        load->setObjectName("primary");
        auto remove=new QPushButton("移除标靶");
        files->addWidget(load);files->addWidget(remove);
        side->addLayout(files);
        tabs->setFixedWidth(310);
        tabs->addTab(points,"标靶");
        tabs->addTab(table,"模拟参数 · 双击调整");
        points->setColumnCount(3);
        points->setHorizontalHeaderLabels({"点名","振镜 X","振镜 Y"});
        points->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        points->verticalHeader()->hide();
        points->setEditTriggers(QAbstractItemView::NoEditTriggers);
        points->setSelectionBehavior(QAbstractItemView::SelectRows);
        points->setSelectionMode(QAbstractItemView::SingleSelection);
        points->setAlternatingRowColors(true);
        points->setShowGrid(false);
        table->setFixedWidth(300);table->setColumnCount(2);
        table->setHorizontalHeaderLabels({"SDK 参数","当前值"});
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
        table->setColumnWidth(1,86);
        table->setAlternatingRowColors(true);table->setShowGrid(false);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        for(const auto &key:devices.first()->params.keys()){
            int i=table->rowCount();table->insertRow(i);
            auto item=new QTableWidgetItem(key);item->setToolTip(key);
            table->setItem(i,0,item);table->setItem(i,1,new QTableWidgetItem);
        }
        side->addWidget(tabs);
        info->setMinimumHeight(64);info->setFixedWidth(300);info->setWordWrap(true);
        side->addWidget(info);
        connect(load,&QPushButton::clicked,this,[this,fit]{
            auto path=QFileDialog::getOpenFileName(this,"导入标靶坐标",QDir::homePath(),"TXT (*.txt *.TXT)");
            if(path.isEmpty())return;
            QString reason;
            if(!current->importTargets(path,reason)){
                QMessageBox::warning(this,"标靶导入失败",reason);
                return;
            }
            preview->fit=true;fit->setChecked(true);preview->resetZoom();
            showTargets();refresh();
        });
        connect(remove,&QPushButton::clicked,this,[this]{
            current->removeTargets();showTargets();refresh();
        });
        preview->pick=[this](int row){
            tabs->setCurrentIndex(0);
            points->selectRow(row);
        };
        connect(points,&QTableWidget::currentCellChanged,this,[this](int row,int,int,int){
            if(row<0 || row>=current->targets.size())return;
            current->selected=row;
            lastLog=-1;
            refresh();
        });
        auto hint=new QLabel("RayQuick 添加设备时，先填未使用的设备编号，再把设备 IP 和相机 IP 改为左侧同一地址。轨迹仅作示意。");
        hint->setWordWrap(true);hint->setObjectName("hint");hint->setFixedWidth(294);side->addWidget(hint);

        connect(list,&QListWidget::currentRowChanged,this,[this](int i){if(i>=0)select(i);});
        connect(startAll,&QPushButton::clicked,this,[this]{
            QStringList errors;
            for(auto d:devices)if(!d->listen(true))errors<<d->error;
            refresh();if(!errors.isEmpty())QMessageBox::warning(this,"部分地址不可用",errors.join('\n'));
        });
        connect(stopAll,&QPushButton::clicked,this,[this]{for(auto d:devices)d->stop();refresh();});
        connect(online,&QCheckBox::clicked,this,[this](bool checked){
            if(checked)current->listen(true);else current->stop();refresh();
        });
        connect(cam,&QCheckBox::clicked,this,[this](bool checked){
            if(checked)current->enableCamera();else current->closePort(current->camera);refresh();
        });
        connect(fault,&QCheckBox::clicked,this,[this](bool checked){current->rejectPaths=checked;});
        connect(fit,&QCheckBox::clicked,this,[this](bool checked){preview->fit=checked;preview->resetZoom();});
        connect(csv,&QPushButton::clicked,this,[this]{exportCsv();});
        reset->setToolTip("仅清空预览，保留设备轨迹缓存；再次投影或下发轨迹后恢复显示");
        connect(reset,&QPushButton::clicked,this,[this]{
            preview->clearedRevision=current->revision;preview->update();
        });
        connect(table,&QTableWidget::cellDoubleClicked,this,[this](int row,int){
            auto d=current;auto key=table->item(row,0)->text();
            bool ok=false;
            double value=QInputDialog::getDouble(this,"模拟参数",key,d->params[key].value,0,1000000,4,&ok);
            if(ok){
                d->params[key].value=value;
                if(d->params[key].writable)d->save();
                d->log("面板修改 "+key+" = "+QString::number(value));
            }
        });
        list->setCurrentRow(0);
        auto timer=new QTimer(this);
        connect(timer,&QTimer::timeout,this,[this]{refresh();});timer->start(75);
    }
};
}
QWidget *makeWindow(const QList<Device*> &devices){return new Window(devices);}
